/* Guest bindings for pinned Wine ole32/bindctx.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "compound-storage.h"

static const IID bind_context_iid = {0x0000000e, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
#define IID_IBindCtx bind_context_iid

#define calloc(count, size) HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (count) * (size))
#define free(pointer) HeapFree(GetProcessHeap(), 0, (pointer))
#define GetThreadLocale GetUserDefaultLCID
#include "wine-bind-context.inc"
