/* ---------------------------------------------------------------- exception objects and the EH runtime (eh_runtime.h)
 * [sdk __cxa_throw 0x4c9ea0, __cxa_begin_catch 0x4c9fb8] the header in front of a thrown object is libc++abi's
 * __cxa_exception, 0x80 bytes; the fields the SDK code touches are at the same offsets here. The two handler
 * pointers libc++abi keeps there are not used by anything, so their slots hold our magic and the object size. */
/* ExcHeader / EXC_MAGIC / UW_CLASS live in cxxrt_internal.h (shared POD). */
/* Split out of the old nncxxrt.c; see docs/cxxrt-modules.md. */
#include "cxxrt_internal.h"

ExcHeader *exc_header(uint64_t obj) {
    if (!obj) return NULL;
    ExcHeader *h = (ExcHeader *)(uintptr_t)(obj - sizeof(ExcHeader));
    return cxxrt_readable(P64(h), sizeof *h) && h->magic == EXC_MAGIC ? h : NULL;
}
uint64_t exc_object(uint64_t obj) { ExcHeader *h = exc_header(obj); return h && h->primary ? h->primary : obj; }   /* the C++ object */
uint64_t cxxrt_allocate_exception(size_t size) {
    ExcHeader *h = _aligned_malloc(sizeof *h + (size ? size : 1), 16);
    if (!h) { printf("\nC++ RUNTIME: out of memory allocating an exception of %llu bytes\n", (unsigned long long)size); report_and_exit(3); }
    memset(h, 0, sizeof *h + size);
    h->magic = EXC_MAGIC;
    h->size = size;
    h->uw_class = UW_CLASS;
    return P64(h + 1);
}
uint64_t eh_allocate(size_t size) { return cxxrt_allocate_exception(size); }
void exc_free(uint64_t obj) {
    ExcHeader *h = exc_header(obj);
    if (h) { h->magic = 0; _aligned_free(h); }
}
void cxxrt_exception_release(Ctx *c, uint64_t obj) {
    ExcHeader *h = exc_header(obj);
    if (!h || InterlockedDecrement64(&h->refs) != 0) return;
    if (h->dtor) { uint64_t x0 = c->x[0]; cxxrt_call(c, h->dtor, obj, 0, 0); c->x[0] = x0; }
    exc_free(obj);
}
/* Makes a thrown-object record ready to be held by an exception_ptr (reference count 1). */
void cxxrt_exception_init(uint64_t obj, uint64_t type, uint64_t dtor) {
    ExcHeader *h = exc_header(obj);
    h->type = type; h->dtor = dtor; h->refs = 1;
}
const char *eh_type_name(uint64_t exception) { ExcHeader *h = exc_header(exception); return h ? cxxrt_type_name(h->type) : "?"; }
