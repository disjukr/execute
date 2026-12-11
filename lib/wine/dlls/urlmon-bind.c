/* Guest bindings for pinned Wine URLMON callback registration.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#define CONST_VTABLE
#include <initguid.h>
#include <windows.h>
#include <urlmon.h>
#include <servprov.h>
#include <stdlib.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)

/* Same private query identifier as Wine's URLMON callback holder. */
IID IID_IBindStatusCallbackHolder =
    {0x79eac9cc, 0xbaf9, 0x11ce, {0x8c, 0x82, 0, 0xaa, 0, 0x4b, 0xa9, 0x0b}};

#include "wine-urlmon-bind.inc"
