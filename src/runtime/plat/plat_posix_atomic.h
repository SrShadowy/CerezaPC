/* Host platform layer, POSIX: Interlocked*, barriers and the CPU pause hint over the compiler's __atomic builtins.
 * Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_ATOMIC_H
#define RECOMP_PLAT_POSIX_ATOMIC_H

#define MemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)

/* Interlocked*: full barriers, return values as on Windows (the new value, or the old one for Exchange/CompareExchange) */
#define InterlockedIncrement(p)              __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedIncrement64(p)            __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedDecrement(p)              __atomic_sub_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedDecrement64(p)            __atomic_sub_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedAdd(p, v)                 __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedAdd64(p, v)               __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedExchangeAdd(p, v)         __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedExchangeAdd64(p, v)       __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedExchange(p, v)            __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedExchange64(p, v)          __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedExchangePointer(p, v)     __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedOr8(p, v)                 __atomic_fetch_or((p), (v), __ATOMIC_SEQ_CST)
#define plat_cas_(p, x, c) __extension__({ __typeof__(*(p) + 0) e_ = (c);   /* +0 drops volatile */ __atomic_compare_exchange_n((p), &e_, (x), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); e_; })
#define InterlockedCompareExchange(p, x, c)        plat_cas_((p), (x), (c))
#define InterlockedCompareExchange64(p, x, c)      plat_cas_((p), (x), (c))
#define InterlockedCompareExchangePointer(p, x, c) plat_cas_((p), (x), (c))
#if defined(__aarch64__)
#define YieldProcessor() __asm__ volatile("yield")
#else
#define YieldProcessor() __builtin_ia32_pause()
#endif

#endif
