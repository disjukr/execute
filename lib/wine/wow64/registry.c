/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _ADVAPI32_
#include <windows.h>
#define TRACE(...) ((void)0)
/* Keep recursion within the guest so each key open uses its registry view. */
#include "wine-delete-tree32.inc"
