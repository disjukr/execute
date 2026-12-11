/* Legacy AMD64 MSVCRT objects and image-relative RTTI from pinned Wine.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "wine/asm.h"

#define TRACE(...) ((void)0)
#define ARRAY_SIZE(value) (sizeof(value) / sizeof((value)[0]))
#define operator_delete free
#include "wine-ucrt-legacy-cxx.inc"
