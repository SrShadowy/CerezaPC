/* Small SDK services: C-linkage nnos* wrappers, setjmp/longjmp, abort helpers, nn::prepo,
 * nn::util::GenerateUuid, nn::account offline fallbacks, and socket endian helpers.
 * nn::oe, nn::settings, and nn::err live in nnoe.c. */
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <setjmp.h>
#include <windows.h>
#include <wincrypt.h>
#include "runtime.h"
#include "hostrt.h"

#pragma comment(lib, "advapi32.lib")

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))

void os_init_event(uint64_t key, int autoclear);
void os_signal_event(uint64_t key);
void register_oe_imports(void);

static void keep(Ctx *c) { (void)c; }
static void ret0(Ctx *c) { RET(0); }
static void acc_nsa_unavailable(Ctx *c) { RET(0x1907cull); }

static void fatal(Ctx *c, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    printf("\n%s (guest caller 0x%llx)\n", msg, (unsigned long long)c->x[30] - 4);
    trace_printf("%s (guest caller 0x%llx)\n", msg, (unsigned long long)c->x[30] - 4);
    report_and_exit(3);
}

static const char *safe_str(uint64_t p) { return p > 0x10000 ? (const char *)(uintptr_t)p : "(null)"; }

/* ---------------------------------------------------------------- C-linkage nn::os wrappers */
static ImportFn forward_target(Ctx *c, const char *name) {
    ImportFn f = import_lookup(name);
    if (!f) fatal(c, "nnmisc: no handler for %s, needed by a C wrapper", name);
    return f;
}
#define FWD(fn, target) static void fn(Ctx *c) { static ImportFn f; if (!f) f = forward_target(c, target); f(c); }
#define OS(n) "_ZN2nn2os" n
FWD(nnos_GetSystemTick, OS("13GetSystemTickEv"))
FWD(nnos_GetSystemTickFrequency, OS("22GetSystemTickFrequencyEv"))
FWD(nnos_ConvertTickToNanoSeconds, OS("17ConvertToTimeSpanENS0_4TickE"))

/* ---------------------------------------------------------------- setjmp / longjmp */
#define JMP_MAGIC 0x4a4d5052454330ull
typedef struct {
    jmp_buf host;
    uint64_t x[13];
    uint64_t d[8];
    const char *in_import;
    uint64_t import_from;
} JmpRec;

static void c_setjmp(Ctx *c) {
    Ctx *volatile cc = c;
    volatile uint64_t buf = A0;
    uint64_t site = c->x[30];
    if (rd32(site) != 0x35000080u || rd32(site + 4) != 0xaa1303e0u || rd32(site + 8) != 0xaa1503e1u ||
        rd32(site + 12) != 0xd63f0280u)
        fatal(c, "setjmp: call site is not the `cbnz w0; mov x0,x19; mov x1,x21; blr x20` pattern this port can run");
    JmpRec r;
    for (int i = 0; i < 12; i++) r.x[i] = c->x[19 + i];
    r.x[12] = c->x[31];
    for (int i = 0; i < 8; i++) r.d[i] = c->v[8 + i].d[0];
    r.in_import = c->in_import;
    r.import_from = c->import_from;
    wr64(buf, JMP_MAGIC);
    wr64(buf + 8, (uint64_t)(uintptr_t)&r);
    if (setjmp(r.host) == 0) {
        c->x[0] = c->x[19];
        c->x[1] = c->x[21];
        c->x[30] = site + 16;
        c->in_import = NULL;
        call_indirect(c, c->x[20]);
    } else {
        Ctx *g = cc;
        for (int i = 0; i < 12; i++) g->x[19 + i] = r.x[i];
        g->x[31] = r.x[12];
        for (int i = 0; i < 8; i++) { g->v[8 + i].d[0] = r.d[i]; g->v[8 + i].d[1] = 0; }
    }
    cc->in_import = r.in_import;
    cc->import_from = r.import_from;
    wr64(buf, 0);
    cc->x[0] = 1;
}

static void c_longjmp(Ctx *c) {
    if (!A0 || rd64(A0) != JMP_MAGIC)
        fatal(c, "longjmp: jmp_buf %llx was not filled by a setjmp that is still active", (unsigned long long)A0);
    JmpRec *r = (JmpRec *)(uintptr_t)rd64(A0 + 8);
    longjmp(r->host, 1);
}

/* ---------------------------------------------------------------- abort helpers */
static void diag_AbortImpl(Ctx *c) {
    printf("\nnn::diag abort: %s  in %s  (%s:%d)\n", safe_str(A0), safe_str(A1), safe_str(A2), (int)A3);
    trace_printf("nn::diag abort: %s  in %s  (%s:%d)\n", safe_str(A0), safe_str(A1), safe_str(A2), (int)A3);
    guest_trap("guest called nn::diag::detail::AbortImpl", c->x[30] - 4);
}
static void diag_UnexpectedDefault(Ctx *c) {
    printf("\nnn unexpected default: %s  (%s:%d)\n", safe_str(A0), safe_str(A1), (int)A2);
    trace_printf("nn unexpected default: %s  (%s:%d)\n", safe_str(A0), safe_str(A1), (int)A2);
    guest_trap("guest called nn::detail::UnexpectedDefaultImpl", c->x[30] - 4);
}
static void c_assert_fail(Ctx *c) {
    printf("\nassertion failed: %s  (%s:%d, %s)\n", safe_str(A0), safe_str(A1), (int)A2, safe_str(A3));
    trace_printf("assertion failed: %s  (%s:%d, %s)\n", safe_str(A0), safe_str(A1), (int)A2, safe_str(A3));
    guest_trap("guest called __assert_fail", c->x[30] - 4);
}

/* ---------------------------------------------------------------- nn::prepo, uuid, async, sockets */
static void prepo_PlayReport_ctor(Ctx *c) {
    wr8(A0, 0);
    wr64(A0 + 0x20, 0);
    wr64(A0 + 0x28, 0);
    wr64(A0 + 0x30, 0);
}

static HCRYPTPROV crypt_provider(void) {
    static HCRYPTPROV prov;
    static volatile LONG lock;
    while (InterlockedExchange(&lock, 1)) SwitchToThread();
    if (!prov && !CryptAcquireContextA(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) prov = 0;
    InterlockedExchange(&lock, 0);
    return prov;
}

int host_fixed_random(void *buffer, uint64_t size, const char *who, uint64_t lr);
static void random_bytes(void *p, size_t n) {
    if (host_fixed_random(p, n, "nn::crypto / uuid random bytes", 0)) return;
    HCRYPTPROV prov = crypt_provider();
    if (!prov || !CryptGenRandom(prov, (DWORD)n, p))
        for (size_t i = 0; i < n; i++) ((uint8_t *)p)[i] = (uint8_t)rand();
}

static void util_GenerateUuid(Ctx *c) {
    uint8_t b[16];
    random_bytes(b, sizeof b);
    b[6] = (uint8_t)((b[6] & 0x0f) | 0x40);
    b[8] = (uint8_t)((b[8] & 0x3f) | 0x80);
    memcpy(&c->x[0], b, 8);
    memcpy(&c->x[1], b + 8, 8);
}

static void async_GetSystemEvent(Ctx *c) {
    os_init_event(A1, 0);
    os_signal_event(A1);
    RET(0);
}

static void socket_swap16(Ctx *c) { RET((uint16_t)(((A0 & 0xff) << 8) | ((A0 >> 8) & 0xff))); }
static void socket_swap32(Ctx *c) { RET(bswap32((uint32_t)A0)); }

#define PR(n) "_ZN2nn5prepo10PlayReport" n
#define AC(n) "_ZN2nn7account" n
#define SO(n) "_ZN2nn6socket" n

static const ImportDef fill_imports[] = {
    {"nnosGetSystemTick", nnos_GetSystemTick},
    {"nnosGetSystemTickFrequency", nnos_GetSystemTickFrequency},
    {"nnosConvertTickToNanoSeconds", nnos_ConvertTickToNanoSeconds},
    {"setjmp", c_setjmp},
    {"longjmp", c_longjmp},
    {"_ZN2nn4diag6detail9AbortImplEPKcS3_S3_i", diag_AbortImpl},
    {"_ZN2nn6detail21UnexpectedDefaultImplEPKcS2_i", diag_UnexpectedDefault},
    {"__assert_fail", c_assert_fail},
    {"_ZN2nn5prepo10InitializeEv", ret0},
    {PR("C1Ev"), prepo_PlayReport_ctor},
    {PR("10SetEventIdEPKc"), ret0},
    {PR("9SetBufferEPvm"), keep},
    {PR("3AddEPKcRKNS0_10Any64BitIdE"), ret0},
    {PR("3AddEPKcl"), ret0},
    {PR("3AddEPKcS3_"), ret0},
    {PR("4SaveERKNS_7account3UidE"), ret0},
    {"_ZN2nn4util12GenerateUuidEv", util_GenerateUuid},
    {AC("44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE"), acc_nsa_unavailable},
    {AC("12AsyncContext14GetSystemEventEPNS_2os11SystemEventE"), async_GetSystemEvent},
    {AC("37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE"), acc_nsa_unavailable},
    {AC("26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE"), acc_nsa_unavailable},
    {SO("9InetHtonsEt"), socket_swap16},
    {SO("9InetNtohsEt"), socket_swap16},
    {SO("9InetHtonlEj"), socket_swap32},
};

static void dump_unregistered(void) {
    const char *path = getenv("WT_DUMP_UNREG");
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < dyn_sym_count; i++)
        if (!dyn_syms[i].defined && dyn_syms[i].name[0] && !import_lookup(dyn_syms[i].name))
            fprintf(f, "%s\n", dyn_syms[i].name);
    fclose(f);
}

void register_misc_imports(void) {
    register_oe_imports();
    int n = (int)(sizeof fill_imports / sizeof fill_imports[0]), added = 0;
    for (int i = 0; i < n; i++) {
        if (!import_data(fill_imports[i].name)) {
            printf("nnmisc: \"%s\" is not an import of the game (typo?)\n", fill_imports[i].name);
            continue;
        }
        if (!import_lookup(fill_imports[i].name)) {
            register_imports(&fill_imports[i], 1);
            added++;
        }
    }
    trace_printf("nnmisc: %d of %d functions installed (the rest are provided elsewhere or not imported)\n", added, n);
    dump_unregistered();
}
