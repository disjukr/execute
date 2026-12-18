/* The bundled decoder only reads memory. Keep the result independent of
 * the guest CRT's stdio, floating-point and nonlocal jump implementations. */
#include <stdlib.h>
#include <setjmp.h>
/* Included by pngpriv.h after pnglibconf.h. */
#undef PNG_STDIO_SUPPORTED
#undef PNG_WRITE_SUPPORTED
#undef PNG_SIMPLIFIED_WRITE_SUPPORTED
#undef PNG_SIMPLIFIED_WRITE_STDIO_SUPPORTED
#undef PNG_SAVE_INT_32_SUPPORTED
#undef PNG_FLOATING_ARITHMETIC_SUPPORTED
#undef PNG_FLOATING_POINT_SUPPORTED
#undef PNG_PROGRESSIVE_READ_SUPPORTED
#undef PNG_CONVERT_tIME_SUPPORTED
#undef PNG_TIME_RFC1123_SUPPORTED
/* Match the PE calling convention, including nonvolatile SIMD registers. */
_Static_assert(sizeof(jmp_buf)>=(sizeof(void *)==8 ? 256 : 24),"Wine jump buffer");
int __attribute__((returns_twice)) __cdecl __wine_setjmpex(jmp_buf,void *);
void __attribute__((noreturn)) __cdecl __wine_longjmp(jmp_buf,int);
#undef setjmp
#define setjmp(env) __wine_setjmpex((env),NULL)
#define longjmp __wine_longjmp
#define abs __builtin_abs
/* libpng only aborts when there is no caller error context to restore. */
#define abort() __builtin_trap()
#define PNG_ABORT() __builtin_trap()
void *gdip_alloc(size_t);
void gdip_free(void *);
#define malloc gdip_alloc
#define free gdip_free
