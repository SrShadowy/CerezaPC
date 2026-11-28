/*
 * CerezaPC cvk — Vulkan 1.3 instance, device, queue and the command buffers of the engine itself.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"
#include "gfx_options.h"

CvkDevice g_cvk;

uint32_t cvk_memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < g_cvk.memp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (g_cvk.memp.memoryTypes[i].propertyFlags & want) == want) return i;
    }
    return UINT32_MAX;
}

static int create_instance(void) {
    Uint32 next = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&next);
    if (!exts) {
        LOG_E("CVK", "SDL gives no Vulkan instance extensions: %s", SDL_GetError());
        return 0;
    }
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "CerezaPC",
        .pEngineName = "cvk",
        .apiVersion = VK_API_VERSION_1_3,
    };
    VkInstanceCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = next,
        .ppEnabledExtensionNames = exts,
    };
    if (vkCreateInstance(&ci, NULL, &g_cvk.inst) != VK_SUCCESS) {
        LOG_E("CVK", "vkCreateInstance (Vulkan 1.3) failed");
        return 0;
    }
    return 1;
}

/* graphics.ini `gpu = <part of the name>` wins; otherwise the first discrete GPU with Vulkan 1.3. */
static int pick_gpu(void) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(g_cvk.inst, &n, NULL);
    if (n == 0) {
        LOG_E("CVK", "no Vulkan device");
        return 0;
    }
    VkPhysicalDevice *list = calloc(n, sizeof *list);
    vkEnumeratePhysicalDevices(g_cvk.inst, &n, list);
    const char *want = gfx_options()->gpu;
    int best = -1, best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(list[i], &p);
        if (p.apiVersion < VK_API_VERSION_1_3) continue;
        int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 100 : 10;
        if (want[0] && strstr(p.deviceName, want)) score += 1000;
        if (score > best_score) {
            best_score = score;
            best = (int)i;
        }
    }
    if (best >= 0) g_cvk.gpu = list[best];
    free(list);
    if (best < 0) {
        LOG_E("CVK", "no Vulkan 1.3 device");
        return 0;
    }
    vkGetPhysicalDeviceProperties(g_cvk.gpu, &g_cvk.props);
    vkGetPhysicalDeviceMemoryProperties(g_cvk.gpu, &g_cvk.memp);
    LOG_I("CVK", "GPU: %s (Vulkan %u.%u.%u, driver %u)", g_cvk.props.deviceName, VK_VERSION_MAJOR(g_cvk.props.apiVersion),
          VK_VERSION_MINOR(g_cvk.props.apiVersion), VK_VERSION_PATCH(g_cvk.props.apiVersion), g_cvk.props.driverVersion);
    return 1;
}

static int pick_queue_family(void) {
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_cvk.gpu, &n, NULL);
    VkQueueFamilyProperties *q = calloc(n, sizeof *q);
    vkGetPhysicalDeviceQueueFamilyProperties(g_cvk.gpu, &n, q);
    g_cvk.qfamily = UINT32_MAX;
    for (uint32_t i = 0; i < n && g_cvk.qfamily == UINT32_MAX; i++) {
        VkFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((q[i].queueFlags & need) == need) g_cvk.qfamily = i;
    }
    free(q);
    if (g_cvk.qfamily == UINT32_MAX) {
        LOG_E("CVK", "no queue family with graphics and compute");
        return 0;
    }
    return 1;
}

static int has_extension(const char *name) {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(g_cvk.gpu, NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n ? n : 1, sizeof *e);
    if (!e) return 0;
    vkEnumerateDeviceExtensionProperties(g_cvk.gpu, NULL, &n, e);
    int found = 0;
    for (uint32_t i = 0; i < n && !found; i++) found = strcmp(e[i].extensionName, name) == 0;
    free(e);
    return found;
}

/* the optional sampler features (cvk_smp.c): mirror-clamp wrap, min / max reduction, custom border colours */
static void query_sampler_features(VkPhysicalDeviceVulkan12Features *f12,
                                   VkPhysicalDeviceCustomBorderColorFeaturesEXT *border) {
    VkPhysicalDeviceVulkan12Features q12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceCustomBorderColorFeaturesEXT qb = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    int border_ext = has_extension(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
    if (border_ext) q12.pNext = &qb;
    VkPhysicalDeviceFeatures2 q = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &q12};
    vkGetPhysicalDeviceFeatures2(g_cvk.gpu, &q);
    f12->samplerMirrorClampToEdge = q12.samplerMirrorClampToEdge;
    f12->samplerFilterMinmax = q12.samplerFilterMinmax;
    border->customBorderColors = border_ext && qb.customBorderColors;
    border->customBorderColorWithoutFormat = border_ext && qb.customBorderColorWithoutFormat;
    g_cvk.has_mirror_clamp = q12.samplerMirrorClampToEdge != 0;
    g_cvk.has_minmax = q12.samplerFilterMinmax != 0;
    g_cvk.has_border = border->customBorderColors && border->customBorderColorWithoutFormat;
}

/* VK_EXT_graphics_pipeline_library with fast linking (cvk_gpl.c); off with CVK_GPL=0 */
static int query_gpl(void) {
    const char *off = getenv("CVK_GPL");
    if ((off && off[0] == '0') || !has_extension(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME) ||
        !has_extension(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME)) {
        return 0;
    }
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT};
    VkPhysicalDeviceFeatures2 q = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &feat};
    vkGetPhysicalDeviceFeatures2(g_cvk.gpu, &q);
    VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT prop = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &prop};
    vkGetPhysicalDeviceProperties2(g_cvk.gpu, &p);
    return feat.graphicsPipelineLibrary && prop.graphicsPipelineLibraryFastLinking;   /* no fast link: no gain */
}

static int create_device(void) {
    VkPhysicalDeviceFeatures have;
    vkGetPhysicalDeviceFeatures(g_cvk.gpu, &have);
    VkPhysicalDeviceCustomBorderColorFeaturesEXT border = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT,
    };
    VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    query_sampler_features(&f12, &border);
    VkPhysicalDeviceDepthClipControlFeaturesEXT clip = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT,
        .depthClipControl = VK_TRUE,
    };
    g_cvk.has_clip_control = (uint8_t)has_extension(VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);   /* NVN's -1..1 depth */
    if (g_cvk.has_border) f12.pNext = &border;
    if (g_cvk.has_clip_control) {
        clip.pNext = f12.pNext;
        f12.pNext = &clip;
    }
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT, .graphicsPipelineLibrary = VK_TRUE};
    g_cvk.has_gpl = (uint8_t)query_gpl();
    if (g_cvk.has_gpl) {
        gpl.pNext = f12.pNext;
        f12.pNext = &gpl;
    }
    /* depth clamp as dynamic state: one pre-rasterization library per vertex stage instead of two (cvk_gpl.c) */
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT,
        .extendedDynamicState3DepthClampEnable = VK_TRUE};               /* only this one is enabled */
    if (have.depthClamp && has_extension(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME)) {
        VkPhysicalDeviceExtendedDynamicState3FeaturesEXT q3 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT};
        VkPhysicalDeviceFeatures2 q = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &q3};
        vkGetPhysicalDeviceFeatures2(g_cvk.gpu, &q);
        g_cvk.has_dyn_clamp = q3.extendedDynamicState3DepthClampEnable != 0;
    }
    if (g_cvk.has_dyn_clamp) {
        eds3.pNext = f12.pNext;
        f12.pNext = &eds3;
    }
    VkPhysicalDeviceVulkan13Features f13 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &f12,
        .dynamicRendering = VK_TRUE,
        .synchronization2 = VK_TRUE,
    };
    VkPhysicalDeviceFeatures2 f = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &f13,
    };
    /* only what the device has: each one is used by the game's state (blend per target, depth clamp, lines ...) */
    /* a draw whose indices go past its vertex buffer (some effect strips) reads zero there, as Maxwell does, instead of
     * whatever follows the copy in the staging buffer (vertices stretched across the screen); cvk_draw.c binds sizes */
    f.features.robustBufferAccess = have.robustBufferAccess;
    f.features.samplerAnisotropy = have.samplerAnisotropy;
    f.features.textureCompressionBC = have.textureCompressionBC;
    f.features.independentBlend = have.independentBlend;
    f.features.depthClamp = have.depthClamp;
    f.features.depthBiasClamp = have.depthBiasClamp;
    f.features.depthBounds = have.depthBounds;
    f.features.fillModeNonSolid = have.fillModeNonSolid;
    f.features.wideLines = have.wideLines;
    f.features.dualSrcBlend = have.dualSrcBlend;
    f.features.logicOp = have.logicOp;
    f.features.shaderStorageImageWriteWithoutFormat = have.shaderStorageImageWriteWithoutFormat;
    f.features.fragmentStoresAndAtomics = have.fragmentStoresAndAtomics;
    f.features.vertexPipelineStoresAndAtomics = have.vertexPipelineStoresAndAtomics;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = g_cvk.qfamily,
        .queueCount = 1,
        .pQueuePriorities = &prio,
    };
    const char *exts[6] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    uint32_t next = 1;
    if (g_cvk.has_border) exts[next++] = VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME;
    if (g_cvk.has_clip_control) exts[next++] = VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME;
    if (g_cvk.has_gpl) {
        exts[next++] = VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME;
        exts[next++] = VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME;
    }
    if (g_cvk.has_dyn_clamp) exts[next++] = VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME;
    LOG_I("CVK", "graphics pipeline library: %s; depth clamp as dynamic state: %s", g_cvk.has_gpl ? "on (fast linking)" : "off",
          g_cvk.has_dyn_clamp ? "yes" : "no");
    g_cvk.has_depth_bounds = have.depthBounds != 0;
    g_cvk.has_wide_lines = have.wideLines != 0;
    g_cvk.has_depth_clamp = have.depthClamp != 0;
    g_cvk.has_logic_op = have.logicOp != 0;
    VkDeviceCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &f,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qi,
        .enabledExtensionCount = next,
        .ppEnabledExtensionNames = exts,
    };
    if (vkCreateDevice(g_cvk.gpu, &ci, NULL, &g_cvk.dev) != VK_SUCCESS) {
        LOG_E("CVK", "vkCreateDevice failed");
        return 0;
    }
    vkGetDeviceQueue(g_cvk.dev, g_cvk.qfamily, 0, &g_cvk.queue);
    return 1;
}

static int create_engine_commands(void) {
    VkCommandPoolCreateInfo pi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = g_cvk.qfamily,
    };
    if (vkCreateCommandPool(g_cvk.dev, &pi, NULL, &g_cvk.pool) != VK_SUCCESS) return 0;
    VkCommandBuffer cmds[CVK_EXEC_SLOTS + 1];
    VkCommandBufferAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = g_cvk.pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = CVK_EXEC_SLOTS + 1,
    };
    if (vkAllocateCommandBuffers(g_cvk.dev, &ai, cmds) != VK_SUCCESS) return 0;
    for (int i = 0; i < CVK_EXEC_SLOTS; i++) g_cvk.xcmd[i] = cmds[i];
    g_cvk.present_cmd = cmds[CVK_EXEC_SLOTS];
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    for (int i = 0; i < CVK_EXEC_SLOTS; i++) {
        if (vkCreateFence(g_cvk.dev, &fi, NULL, &g_cvk.xfence[i]) != VK_SUCCESS) return 0;
    }
    pthread_mutex_init(&g_cvk.lock, NULL);
    return 1;
}

int cvk_device_init(SDL_Window *window) {
    memset(&g_cvk, 0, sizeof g_cvk);
    g_cvk.window = window;
    if (!create_instance() || !pick_gpu() || !pick_queue_family() || !create_device()) return 0;
    if (!create_engine_commands()) {
        LOG_E("CVK", "command pool / buffers / fence could not be made");
        return 0;
    }
    if (!cvk_swap_init()) return 0;
    LOG_I("CVK", "device ready: queue family %u, swapchain %ux%u (%u images); samplers: mirror-clamp %d, min/max %d, "
          "custom border %d", g_cvk.qfamily, g_cvk.sc_extent.width, g_cvk.sc_extent.height, g_cvk.sc_count,
          g_cvk.has_mirror_clamp, g_cvk.has_minmax, g_cvk.has_border);
    return 1;
}
