/* No include guard: assert.h may be included again with NDEBUG changed */
#include <features.h>

#undef assert
#ifdef NDEBUG
#define assert(e) ((void) 0)
#else
#define assert(e) ((e) ? (void) 0 : __assert_fail(#e, __FILE__, __LINE__, __func__))
#endif

#ifndef _ASSERT_H_DECL
#define _ASSERT_H_DECL
__BEGIN_DECLS
__b_noreturn void __assert_fail(const char *, const char *, int, const char *);
__END_DECLS
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__cplusplus)
#undef static_assert
#define static_assert _Static_assert
#endif
