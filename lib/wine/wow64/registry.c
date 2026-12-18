/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _ADVAPI32_
#include <windows.h>
#define TRACE(...) ((void)0)
/* Keep Wine's wrapper calls within the guest so every open, enumeration,
 * value change and recursive deletion uses the same registry view. */
#include "wine-registry32.inc"
