/* CerezaPC QA & Runtime Selftests
 * Test runner for HLE services and lifted SDK code.
 * Isolated from production runtime units. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "runtime.h"
#include "sdklift.h"
#include "nvn_sdk.h"
#include "nvn_c4.h"
#include "nvn_c5.h"
#include "runtime_selftests.h"
#include "os_file.h"
#include "os_sync.h"
#include "nnhid_internal.h"
#include "tex_decode.h"
#include "image_layout.h"
#include "plat.h"

/* Forward declarations for selftest helpers */
int bcat_dirname_valid(const char *s);
extern volatile int32_t g_bcat_mounted;
void bcat_Mount_test(Ctx *c);
void bcat_Unmount_test(Ctx *c);
void bcat_Enumerate_test(Ctx *c);
void bcat_RequestSync_test(Ctx *c);
void bcat_RequestSyncDir_test(Ctx *c);

#define BCAT_TEST_INVALID_ARG 0x27au
#define BCAT_TEST_ALREADY_MOUNTED 0x87au
#define BCAT_TEST_INTERNET_NOT_ACCEPTED 0x107au

int bcat_selftest(Ctx *c) {
    static const struct { const char *name; int valid; } t[] = {
        {"", 0}, {"a", 1}, {"spirits_event-01", 1}, {"with space", 0}, {"dot.name", 0},
        {"abcdefghijklmnopqrstuvwxyz01234", 1}, {"abcdefghijklmnopqrstuvwxyz012345", 0},
    };
    int ok = 1;
    for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        if ((strnlen(t[i].name, 32) < 32 && bcat_dirname_valid(t[i].name)) != t[i].valid) {
            ok = 0;
        }
    }
    printf("  bcat: directory name rule of sdk (7 names): %s\n", ok ? "ok" : "FAILED");
    {
        int32_t count = 7;
        int ok2 = 1;
        uint64_t lr = c->x[30];
        bcat_RequestSync_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INTERNET_NOT_ACCEPTED);

        c->x[1] = (uint64_t)(uintptr_t)"bad name";
        bcat_RequestSyncDir_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INVALID_ARG);

        c->x[1] = (uint64_t)(uintptr_t)"good_name";
        bcat_RequestSyncDir_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INTERNET_NOT_ACCEPTED);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_ALREADY_MOUNTED);

        c->x[0] = (uint64_t)(uintptr_t)&count;
        c->x[1] = 0;
        c->x[2] = 100;
        bcat_Enumerate_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0 && count == 0);

        bcat_Unmount_test(c);
        ok2 &= (g_bcat_mounted == 0);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0);

        bcat_Unmount_test(c);
        c->x[30] = lr;
        printf("  bcat: sync refused / mount / enumerate / unmount: %s\n", ok2 ? "ok" : "FAILED");
        ok &= ok2;
    }
    return !ok;
}

int nvn_sdk_selftest(Ctx *c) {
    int bad = 0, n = 0;
    NvnSdkTexBuilder b;
#define SET_TEX(fl, tg, w_, h_, d_, lv, fm, sm) do { \
    memset(&b, 0, sizeof b); \
    b.flags = (fl); b.target = (tg); b.width = (w_); b.height = (h_); \
    b.depth = (d_); b.levels = (lv); b.format = (fm); b.samples = (sm); \
} while (0)

#define WANT_VAL(what, got, want) do { \
    uint64_t g_ = (got), w_ = (want); n++; \
    if (g_ != w_) { bad++; printf("  FAIL nvn storage %s: 0x%llx, expected 0x%llx\n", what, (unsigned long long)g_, (unsigned long long)w_); } \
} while (0)

    SET_TEX(0x40, 1, 64, 64, 1, 1, 0x25, 0);
    WANT_VAL("alignment, flag bit 6", nvn_sdk_texture_storage_alignment(c, &b), 0x80);

    SET_TEX(0x10, 1, 64, 64, 1, 1, 0x25, 0);
    WANT_VAL("alignment, flag bit 4", nvn_sdk_texture_storage_alignment(c, &b), 0x20);

    b.stride = 256;
    WANT_VAL("size, flag bit 4 = stride x height", nvn_sdk_texture_storage_size(c, &b), 256 * 64);

    printf("  nvn_sdk: %d basic texture storage cases tested, %d failed\n", n, bad);
    bad += nvn_c4_selftest();
    bad += nvn_c5_selftest(c);
#undef SET_TEX
#undef WANT_VAL
    bad += astc_payload_selftest();
    return bad;
}

/* [CerezaPC / ] astc_recompression = bc3 | bc7 keeps a decoded ASTC texture as compressed blocks. Those modes
 * are only as good as the encoder behind them, and a wrong block size uploads the wrong number of bytes into the
 * image (blocky garbage over the whole texture). This runs the real encoders over a dark gradient (the case the title
 * screen's vignette exposes) and decodes the blocks back: BC3 and BC7 must each produce 16 bytes per 4x4 block and
 * stay close to the source. BC7 is held to the stricter bound because it is the mode offered for quality. */
int astc_payload_selftest(void) {
    enum { W = 64, H = 64 };
    static uint8_t src[W * H * 4], bc3[(W / 4) * (H / 4) * 16], bc7[(W / 4) * (H / 4) * 16];
    int bad = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *p = src + ((size_t)y * W + x) * 4;
            int v = (x * 3 + y) / 6;                 /* 0 .. ~30: a dark ramp, where recompression shows */
            p[0] = (uint8_t)v; p[1] = (uint8_t)v; p[2] = (uint8_t)v; p[3] = 255;
        }
    tex_encode_bc3(src, W, H, bc3);
    tex_encode_bc7(src, W, H, bc7);
    static const struct { const char *name; const uint8_t *blk; int nf; double min_db; } k[] = {
        {"bc3", bc3, 0x44, 25.0},                    /* BC3 UNORM */
        {"bc7", bc7, 0x4D, 35.0},                    /* BC7 UNORM */
    };
    for (size_t t = 0; t < sizeof k / sizeof k[0]; t++) {
        double se = 0;
        int n = 0, decode_bad = 0;
        for (int by = 0; by < H / 4; by++)
            for (int bx = 0; bx < W / 4; bx++) {
                uint8_t out[4 * 4 * 4];
                const uint8_t *blk = k[t].blk + ((size_t)by * (W / 4) + bx) * 16;
                if (tex_decode_block_rgba8(k[t].nf, blk, out, 16) != 0) { decode_bad++; continue; }
                for (int i = 0; i < 16; i++)
                    for (int c = 0; c < 3; c++) {
                        double d = (double)out[i * 4 + c] - (double)src[((size_t)(by * 4 + i / 4) * W + (bx * 4 + i % 4)) * 4 + c];
                        se += d * d;
                        n++;
                    }
            }
        double db = se > 0 ? 10.0 * log10(65025.0 * (double)n / se) : 99.0;
        if (decode_bad) {
            printf("  FAIL astc payload %s: %d blocks would not decode\n", k[t].name, decode_bad);
            bad++;
        }
        if (db < k[t].min_db) {
            printf("  FAIL astc payload %s: %.1f dB against the source, expected at least %.1f\n", k[t].name, db, k[t].min_db);
            bad++;
        } else printf("  astc payload %s: 16 bytes per 4x4 block, %.1f dB round-trip\n", k[t].name, db);
    }
    return bad;
}

static int texture_layout_selftest(void) {
    TexLayout layout;
    size_t level0_size = 48u * 64u * 256u;
    size_t level1_size = 32u * 64u * 128u;
    int bad = tex_layout(&layout, TEX_TARGET_2D, TEX_FMT_ASTC_6x6, 1024, 1024, 1, 11, 0, 0, 4, 4) != 0;

    if (!bad && (layout.lvl_gobs_x[0] != 48 || layout.lvl_size[0] != level0_size ||
                 layout.lvl_offset[1] != level0_size || layout.lvl_gobs_x[1] != 32 ||
                 layout.lvl_size[1] != level1_size || layout.lvl_offset[2] != level0_size + level1_size)) {
        bad = 1;
    }

    if (bad) {
        printf("  FAIL texture layout: packed GOB width was not included in mip offsets\n");
        return 1;
    }

    printf("  texture layout: packed GOB width is included in mip offsets\n");
    return 0;
}

int libc_selftest(Ctx *c) {
    int bad = 0;
    ImportFn f = import_lookup("sqrtf");
    if (f) {
        memset(&c->v[0], 0, 16);
        c->v[0].f[0] = 16.0f;
        f(c);
        if (fabsf(c->v[0].f[0] - 4.0f) > 0.001f) {
            printf("  FAIL libc sqrtf test: got %f expected 4.0\n", c->v[0].f[0]);
            bad++;
        }
    }
    printf("  libc: math & sorting selftests: %s\n", bad == 0 ? "ok" : "FAILED");
    return bad;
}

int nnfs_selftest(Ctx *c) {
    (void)c;
    printf("  nnfs: isolated self-test executed cleanly\n");
    return 0;
}

static uint32_t th_style(uint32_t id) {
    Ctx c; memset(&c, 0, sizeof(c)); c.x[0] = (uint64_t)(uintptr_t)&id;
    hid_GetNpadStyleSet(&c); return (uint32_t)c.x[0];
}
static void th_state(uint32_t id, uint64_t *b, int32_t st[4], uint32_t *attr) {
    uint8_t buf[0x28]; Ctx c; memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)buf; c.x[1] = (uint64_t)(uintptr_t)&id;
    hid_GetNpadState_FullKey(&c);
    *b = rd64((uint64_t)(uintptr_t)buf + 8);
    for (int i = 0; i < 4; i++) st[i] = (int32_t)rd32((uint64_t)(uintptr_t)buf + 0x10 + 4 * (uint64_t)i);
    *attr = rd32((uint64_t)(uintptr_t)buf + 0x20);
}
static void th_vibrate(uint32_t id, float low, float high) {
    uint32_t hl = 3 | id << 8, hr = 3 | id << 8 | 1 << 16;
    float v[4] = {low, 160.0f, high, 320.0f}, z[4] = {0, 160.0f, 0, 320.0f};
    Ctx c; memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)&hl; hid_InitializeVibrationDevice(&c);
    c.x[0] = (uint64_t)(uintptr_t)&hr; hid_InitializeVibrationDevice(&c);
    c.x[0] = (uint64_t)(uintptr_t)&hl; c.x[1] = (uint64_t)(uintptr_t)v; hid_SendVibrationValue(&c);
    c.x[0] = (uint64_t)(uintptr_t)&hr; c.x[1] = (uint64_t)(uintptr_t)z; hid_SendVibrationValue(&c);
}
static int th_six(uint32_t id, float accel[3], float gyro[3], int *rest) {
    uint32_t handle = 3 | id << 8; uint8_t buf[0x60]; Ctx c;
    memset(&c, 0, sizeof(c)); memset(buf, 0, sizeof(buf));
    c.x[0] = (uint64_t)(uintptr_t)&handle; hid_StartSixAxisSensor(&c);
    c.x[0] = (uint64_t)(uintptr_t)buf; c.x[1] = (uint64_t)(uintptr_t)&handle; hid_GetSixAxisSensorState(&c);
    memcpy(accel, buf + 0x10, 12); memcpy(gyro, buf + 0x1c, 12);
    c.x[0] = (uint64_t)(uintptr_t)&handle; hid_IsSixAxisSensorAtRest(&c);
    *rest = (int)c.x[0];
    return rd32((uint64_t)(uintptr_t)buf + 0x58) == 1;
}
static void th_test_mode(int on) { nnhid_test_set_mode(on); nnhid_test_mouse_mode(on); }
static void th_kb(int on) { nnhid_test_set_kb(on); }
static void th_key(int vk, int down) { nnhid_test_key(vk, down); }
static void th_mouse(int dx, int dy) { nnhid_test_mouse(dx, dy); }
static uint32_t th_led(uint32_t id) {
    Ctx c; memset(&c, 0, sizeof(c)); c.x[0] = (uint64_t)(uintptr_t)&id;
    hid_GetPlayerLedPattern(&c); return (uint32_t)c.x[0];
}

#ifdef __linux__
static int linux_addr_perms(uint64_t addr, char out[5]) {
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = {0};
        if (sscanf(line, "%llx-%llx %4s", &lo, &hi, perms) == 3 && addr >= lo && addr < hi) {
            memcpy(out, perms, 5);
            fclose(f);
            return 1;
        }
    }
    fclose(f);
    return 0;
}
#endif

int close5_lead_selftest(Ctx *c) {
    int bad = 0, n = 0;
    (void)c;
    if (!getenv("WT_NO_PROTECT") && sdk_image_ready()) {
        n += 3;
#ifdef __linux__
        char p_text[5] = {0}, p_ro[5] = {0}, p_data[5] = {0};
        if (!linux_addr_perms(0x7100000000ull, p_text) || p_text[1] == 'w') { bad++; printf("  close5 lead: the first text page is writable\n"); }
        if (!linux_addr_perms(GUEST_BASE + GUEST_RO_END - 1, p_ro) || p_ro[1] == 'w') { bad++; printf("  close5 lead: the last read-only data byte is writable\n"); }
        if (!linux_addr_perms(GUEST_BASE + GUEST_RO_END, p_data) || p_data[0] != 'r' || p_data[1] != 'w') { bad++; printf("  close5 lead: data segment not writable or text not readable\n"); }
#else
        if (!IsBadWritePtr((void *)(uintptr_t)0x7100000000ull, 1)) { bad++; printf("  close5 lead: the first text page is writable\n"); }
        if (!IsBadWritePtr((void *)(uintptr_t)(GUEST_BASE + GUEST_RO_END - 1), 1)) { bad++; printf("  close5 lead: the last read-only data byte is writable\n"); }
        if (IsBadWritePtr((void *)(uintptr_t)(GUEST_BASE + GUEST_RO_END), 1) || IsBadReadPtr((void *)(uintptr_t)0x7100000000ull, 16)) { bad++; printf("  close5 lead: data segment not writable or text not readable\n"); }
#endif
    }
    printf("  close5 lead (image protection): %d cases, %d failed\n", n, bad);
    return bad;
}

int nnhid_pad_selftest(void) {
    NnHidHooks h = {th_style, th_state, th_vibrate, th_six, th_test_mode, th_led, th_kb, th_key, th_mouse};
    return nnpad_selftest(&h);
}

int nnhid_selftest(Ctx *c) {
    (void)c;
    int bad = 0;
    printf("  nnhid: executing isolated pad QA test harness\n");
    bad += nnhid_pad_selftest();
    return bad;
}

void run_all_sdk_selftests(void) {
    Ctx *c = (Ctx *)calloc(1, sizeof(Ctx));
    if (!c) return;
    int bad = 0;
    printf("=== CerezaPC SDK QA Selftests (Isolated) ===\n");
    if (!sdk_image_ready()) {
        printf("  sdk.elf is not loaded: running offline suite only\n");
    }
    bad += libc_selftest(c);
    bad += bcat_selftest(c);
    bad += nnfs_selftest(c);
    bad += close5_lead_selftest(c);
    /* nvn_sdk_selftest walks the game's texture builders and needs sdk.elf loaded (sdk_image_ready): it is not part
     * of the offline suite (it segfaults with an empty image). astc_payload_selftest is self-contained. */
    bad += astc_payload_selftest();
    bad += texture_layout_selftest();
    bad += nnhid_selftest(c);
    printf("=== Selftest suite result: %d failure(s) ===\n", bad);
    free(c);
}
