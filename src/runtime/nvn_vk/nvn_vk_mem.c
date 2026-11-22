/*
 * CerezaPC Vulkan Engine — Block Memory Allocator (64 MB Blocks)
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

typedef struct {
    int block;
    uint64_t off, size;
    void *map;
    VkDeviceMemory mem;
} VMem;

typedef struct {
    VkDeviceMemory mem;
    uint64_t size;
    void *map;
    uint32_t type;
    int cls, nfree, used, sys;
    struct {
        uint64_t off, size;
    } fr[512];
} VBlock;

static VBlock *g_blk[2048];
static int g_nblk;
static LONG64 g_mem_total, g_mem_leak, g_mem_sys, g_mem_used;
static uint32_t g_vram_full;

static int vmem_over_budget(uint32_t type, uint64_t size) {
    static LONG64 test = -1;
    if (test < 0) {
        const char *e = getenv("WT_VK_BUDGET");
        test = e ? (LONG64)atoi(e) << 20 : 1;
    }
    if (!test || !D.has_budget) return 0;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT bu = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 m2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &bu};
    vkGetPhysicalDeviceMemoryProperties2(V.gpu, &m2);
    uint32_t h = D.mp.memoryTypes[type].heapIndex;
    uint64_t budget = test > 1 ? (uint64_t)test : bu.heapBudget[h];
    return budget && (bu.heapUsage[h] + size > budget);
}

static VMem vmem_alloc(VkMemoryRequirements rq, VkFlags want, int cls) {
    VMem m = {-1, 0, 0, NULL, NULL};
    uint32_t type = 32, t0, alt = 32;
    for (uint32_t i = 0; i < D.mp.memoryTypeCount && type == 32; i++) {
        if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & want) == want) {
            type = i;
        }
    }
    if (type == 32) {
        vkd_fail("no memory type for flags 0x%x (bits 0x%x)", (unsigned)want, (unsigned)rq.memoryTypeBits);
    }

    for (uint32_t i = 0; i < D.mp.memoryTypeCount && alt == 32 && (D.mp.memoryHeaps[D.mp.memoryTypes[type].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT); i++) {
        if ((rq.memoryTypeBits >> i & 1) &&
            !(D.mp.memoryHeaps[D.mp.memoryTypes[type].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
            (D.mp.memoryTypes[i].propertyFlags & want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == (want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            alt = i;
        }
    }
    t0 = type;
    uint64_t al = rq.alignment < 256 ? 256 : rq.alignment;

    for (int pass = 0; pass < 2; pass++) {
        for (int b = 0; b < g_nblk; b++) {
            VBlock *k = g_blk[b];
            if (!k || (k->type != t0 && !(g_vram_full >> t0 & 1 && k->type == alt)) || k->cls != cls) continue;
            for (int i = 0; i < k->nfree; i++) {
                uint64_t start = (k->fr[i].off + al - 1) / al * al;
                uint64_t end = k->fr[i].off + k->fr[i].size;
                if (start + rq.size > end) continue;
                uint64_t head = start - k->fr[i].off;
                uint64_t tail = end - (start + rq.size);
                if (head && tail) {
                    if (k->nfree == 512) continue;
                    memmove(&k->fr[i + 2], &k->fr[i + 1], sizeof(k->fr[0]) * (size_t)(k->nfree - i - 1));
                    k->nfree++;
                    k->fr[i].size = head;
                    k->fr[i + 1].off = start + rq.size;
                    k->fr[i + 1].size = tail;
                } else if (head) {
                    k->fr[i].size = head;
                } else if (tail) {
                    k->fr[i].off = start + rq.size;
                    k->fr[i].size = tail;
                } else {
                    memmove(&k->fr[i], &k->fr[i + 1], sizeof(k->fr[0]) * (size_t)(k->nfree - i - 1));
                    k->nfree--;
                }
                m.block = b;
                m.off = start;
                m.size = rq.size;
                m.mem = k->mem;
                m.map = k->map ? (uint8_t *)k->map + start : NULL;
                k->used++;
                g_mem_used += (LONG64)rq.size;
                return m;
            }
        }
        if (pass) break;
        int b = 0;
        while (b < g_nblk && g_blk[b]) b++;
        if (b == 2048) vkd_fail("out of memory blocks");
        VBlock *k = calloc(1, sizeof(*k));
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        k->size = rq.size > (16u << 20) ? rq.size : (64u << 20);
        k->type = type;
        k->cls = rq.size > (16u << 20) ? 100 + b : cls;
        ai.allocationSize = k->size;
        ai.memoryTypeIndex = type;

        static LONG64 cap = -1;
        if (cap < 0) {
            const char *e = getenv("WT_VK_VRAM_MB");
            cap = e ? (LONG64)atoi(e) << 20 : 0;
        }
        int over = alt != 32 && !(g_vram_full >> type & 1) && vmem_over_budget(type, k->size);
        VkResult r = alt != 32 && (over || (g_vram_full >> type & 1) || (cap && g_mem_total - g_mem_sys + (LONG64)k->size > cap))
                         ? VK_ERROR_OUT_OF_DEVICE_MEMORY
                         : vkAllocateMemory(V.device, &ai, NULL, &k->mem);
        if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY && alt != 32) {
            static int said;
            if (!(g_vram_full >> type & 1) && said++ < 20) {
                printf("nvn_vk: video memory full (a %llu MB block of memory type %u %s; %lld MB allocated, %lld MB of it in system memory): new blocks go to memory type %u in system memory until a block is freed\n",
                       (unsigned long long)(k->size >> 20), type,
                       over ? "would pass the driver's budget (WT_VK_BUDGET=0: not looked at)" : "failed",
                       (long long)(g_mem_total >> 20), (long long)(g_mem_sys >> 20), alt);
            }
            g_vram_full |= 1u << type;
            type = k->type = ai.memoryTypeIndex = alt;
            r = vkAllocateMemory(V.device, &ai, NULL, &k->mem);
            if (r == VK_SUCCESS) {
                k->sys = 1;
                g_mem_sys += (LONG64)k->size;
            }
        }
        if (r != VK_SUCCESS) {
            vkd_fail("vkAllocateMemory of %llu MB (type %u): %s; %lld MB allocated so far",
                     (unsigned long long)(k->size >> 20), type, vk_result_name(r), (long long)(g_mem_total >> 20));
        }
        if (D.mp.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
            VKC(vkMapMemory(V.device, k->mem, 0, VK_WHOLE_SIZE, 0, &k->map));
        }
        k->nfree = 1;
        k->fr[0].off = 0;
        k->fr[0].size = k->size;
        g_blk[b] = k;
        if (b == g_nblk) g_nblk++;
        g_mem_total += (LONG64)k->size;
        cls = k->cls;
    }
    vkd_fail("allocation of %llu bytes failed in a fresh block", (unsigned long long)rq.size);
    return m;
}

static void vmem_free(VMem m) {
    if (m.block < 0) return;
    VBlock *k = g_blk[m.block];
    g_mem_used -= (LONG64)m.size;
    if (--k->used == 0 && k->cls >= 100) {
        vkFreeMemory(V.device, k->mem, NULL);
        g_mem_total -= (LONG64)k->size;
        g_vram_full = 0;
        if (k->sys) g_mem_sys -= (LONG64)k->size;
        free(k);
        g_blk[m.block] = NULL;
        return;
    }
    int i = 0;
    while (i < k->nfree && k->fr[i].off < m.off) i++;
    if (i > 0 && k->fr[i - 1].off + k->fr[i - 1].size == m.off) {
        k->fr[i - 1].size += m.size;
        if (i < k->nfree && k->fr[i].off == m.off + m.size) {
            k->fr[i - 1].size += k->fr[i].size;
            memmove(&k->fr[i], &k->fr[i + 1], sizeof(k->fr[0]) * (size_t)(k->nfree - i - 1));
            k->nfree--;
        }
        return;
    }
    if (i < k->nfree && k->fr[i].off == m.off + m.size) {
        k->fr[i].off = m.off;
        k->fr[i].size += m.size;
        return;
    }
    if (k->nfree == 512) {
        g_mem_leak += (LONG64)m.size;
        return;
    }
    memmove(&k->fr[i + 1], &k->fr[i], sizeof(k->fr[0]) * (size_t)(k->nfree - i));
    k->nfree++;
    k->fr[i].off = m.off;
    k->fr[i].size = m.size;
}

static void vmem_report(long long frame) {
    static const char *nm[6] = {"images", "buffers", "staging", "copies", "kept vertex", "own"};
    LONG64 tot[6] = {0}, fre[6] = {0};
    int n[6] = {0}, empty[6] = {0};
    for (int b = 0; b < g_nblk; b++) {
        VBlock *k = g_blk[b];
        if (!k) continue;
        int c = k->cls >= 100 ? 5 : k->cls > 4 ? 4 : k->cls;
        n[c]++;
        tot[c] += (LONG64)k->size;
        empty[c] += !k->used;
        for (int i = 0; i < k->nfree; i++) fre[c] += (LONG64)k->fr[i].size;
    }
    printf("nvn_vk_mem: frame %lld: %lld MB in blocks, %lld MB handed out, %lld KB lost to full free lists |",
           frame, (long long)(g_mem_total >> 20), (long long)(g_mem_used >> 20), (long long)(g_mem_leak >> 10));
    for (int c = 0; c < 6; c++) {
        if (n[c]) {
            printf(" %s: %d blocks %lld MB (%lld MB free, %d empty)",
                   nm[c], n[c], (long long)(tot[c] >> 20), (long long)(fre[c] >> 20), empty[c]);
        }
    }
    if (D.has_budget) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT bu = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 m2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &bu};
        vkGetPhysicalDeviceMemoryProperties2(V.gpu, &m2);
        for (uint32_t i = 0; i < m2.memoryProperties.memoryHeapCount; i++) {
            printf(" | heap %u (%s, %llu MB): this process %llu MB of a budget of %llu MB",
                   (unsigned)i,
                   m2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT ? "video" : "system",
                   (unsigned long long)(m2.memoryProperties.memoryHeaps[i].size >> 20),
                   (unsigned long long)(bu.heapUsage[i] >> 20),
                   (unsigned long long)(bu.heapBudget[i] >> 20));
        }
    } else {
        printf(" | the driver has no VK_EXT_memory_budget");
    }
    printf("\n");
}

static VkBuffer vbuf_new(uint64_t size, VkFlags usage, VMem *mem) {
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkBuffer b;
    VkMemoryRequirements rq;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKC(vkCreateBuffer(V.device, &bi, NULL, &b));
    vkGetBufferMemoryRequirements(V.device, b, &rq);
    VkFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    {
        static int mode = -1;
        if (mode < 0) {
            const char *e = getenv("WT_VK_BUFMEM");
            mode = e ? atoi(e) : 1;
        }
        if (mode == 1 && (usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) {
            VkFlags dl = want | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++) {
                if ((rq.memoryTypeBits >> i & 1) &&
                    (D.mp.memoryTypes[i].propertyFlags & dl) == dl &&
                    D.mp.memoryHeaps[D.mp.memoryTypes[i].heapIndex].size >= (2ull << 30)) {
                    want = dl;
                    printf("nvn_vk: WT_VK_BUFMEM=1: a %llu MB buffer (usage 0x%x) in memory type %u (device local + host visible, heap %llu MB)\n",
                           (unsigned long long)(size >> 20), (unsigned)usage, i,
                           (unsigned long long)(D.mp.memoryHeaps[D.mp.memoryTypes[i].heapIndex].size >> 20));
                    break;
                }
            }
            if (want != dl) {
                printf("nvn_vk: WT_VK_BUFMEM=1: no device-local host-visible memory type with a heap of 2 GB: a %llu MB buffer stays in system memory\n",
                       (unsigned long long)(size >> 20));
            }
        }
    }
    if (usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT) {
        VkFlags hc = want | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++) {
            if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & hc) == hc) {
                want = hc;
                break;
            }
        }
    }
    *mem = vmem_alloc(rq, want, 1);
    VKC(vkBindBufferMemory(V.device, b, mem->mem, mem->off));
    return b;
}
