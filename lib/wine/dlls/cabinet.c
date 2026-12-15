/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Use Wine's complete FDI reader with the guest SDK and CRT. */
#include <windows.h>
#define WINE_DEFAULT_DEBUG_CHANNEL(...)
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-fdi.inc"
