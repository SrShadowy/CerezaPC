/*
 * CerezaPC cvk — per-slot descriptor set cache within a submit (cvk_bind.c).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <string.h>

#include "cvk_internal.h"

#define CVK_SETCACHE 512
#define CVK_SET_MAX_INFO 24

_Static_assert(sizeof(VkDescriptorBufferInfo) == 24 && sizeof(VkDescriptorImageInfo) == 24, "descriptor info size");

typedef struct {
    VkDescriptorSetLayout dsl;
    VkDescriptorSet ds;
    uint64_t valid_mask;
    uint32_t gen;
    uint16_t nw;
    uint8_t data[CVK_SET_MAX_INFO * 24];
} SetCacheEntry;

static SetCacheEntry g_sc[CVK_EXEC_SLOTS][CVK_SETCACHE];
static uint32_t g_sc_gen[CVK_EXEC_SLOTS] = {1, 1};
static long g_hits, g_miss;

static inline uint64_t hash_desc(const void *p, size_t n, VkDescriptorSetLayout dsl, uint64_t valid_mask) {
    const uint8_t *b = p;
    uint64_t h = (uint64_t)(uintptr_t)dsl ^ (valid_mask * 0x9e3779b97f4a7c15ull);
    for (size_t i = 0; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, b + i, 8);
        h = (h ^ w) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    return h;
}

VkDescriptorSet cvk_setcache_find(int slot, VkDescriptorSetLayout dsl, uint64_t mask, const void *data, uint32_t nw,
                                  uint64_t *out_key) {
    if (nw > CVK_SET_MAX_INFO || slot < 0 || slot >= CVK_EXEC_SLOTS) {
        *out_key = UINT64_MAX;
        g_miss++;
        return VK_NULL_HANDLE;
    }
    size_t bytes = (size_t)nw * 24u;
    uint64_t idx = hash_desc(data, bytes, dsl, mask) & (CVK_SETCACHE - 1);
    *out_key = idx;
    const SetCacheEntry *ce = &g_sc[slot][idx];
    if (ce->gen == g_sc_gen[slot] && ce->dsl == dsl && ce->nw == (uint16_t)nw && ce->valid_mask == mask &&
        memcmp(ce->data, data, bytes) == 0) {
        g_hits++;
        return ce->ds;
    }
    g_miss++;
    return VK_NULL_HANDLE;
}

void cvk_setcache_put(int slot, uint64_t key, VkDescriptorSetLayout dsl, VkDescriptorSet ds, uint64_t mask,
                      const void *data, uint32_t nw) {
    if (key >= CVK_SETCACHE || nw > CVK_SET_MAX_INFO || slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    SetCacheEntry *ce = &g_sc[slot][key];
    ce->dsl = dsl;
    ce->ds = ds;
    ce->valid_mask = mask;
    ce->gen = g_sc_gen[slot];
    ce->nw = (uint16_t)nw;
    if (nw) memcpy(ce->data, data, (size_t)nw * 24u);
}

void cvk_setcache_reset(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    g_sc_gen[slot]++;
    if (!g_sc_gen[slot]) g_sc_gen[slot] = 1;
}

void cvk_setcache_report(long *hits, long *miss) {
    *hits = g_hits;
    *miss = g_miss;
}
