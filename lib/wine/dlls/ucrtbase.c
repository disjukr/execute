/* Wine UCRT guest routines from its msvcrt parent and bundled musl.
 * SPDX-License-Identifier: LGPL-2.1-or-later AND MIT */
#include <stddef.h>
#include <stdint.h>
#define TRACE(...) ((void)0)
#define CDECL __cdecl
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef void (CDECL *_INITTERMFUN)(void);
typedef int (CDECL *_INITTERM_E_FN)(void);
/* Windows CRT classification values from Wine include/msvcrt/math.h. */
enum { FP_SUBNORMAL = -2, FP_NORMAL, FP_ZERO, FP_INFINITE, FP_NAN };
#include "wine-functions.inc"
