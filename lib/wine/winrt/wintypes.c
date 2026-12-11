/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <winstring.h>

#ifndef RO_E_METADATA_INVALID_TYPE_FORMAT
#define RO_E_METADATA_INVALID_TYPE_FORMAT ((HRESULT)0x80000011L)
#endif
#define TRACE(...) ((void)0)
#include "wine-ro-parse-type-name.inc"
#undef TRACE
