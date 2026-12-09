#ifndef EXECUTE_OLEAUT32_PORT_H
#define EXECUTE_OLEAUT32_PORT_H

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define _OLEAUT32_
/* Wine's source declarations add const to these input parameters. */
#define VariantCopy mingw_VariantCopy
#define VariantCopyInd mingw_VariantCopyInd
#include <windows.h>
#include <oleauto.h>
#undef VariantCopy
#undef VariantCopyInd
HRESULT WINAPI VariantCopy(VARIANTARG *, const VARIANTARG *);
HRESULT WINAPI VariantCopyInd(VARIANT *, const VARIANTARG *);

#include <stdint.h>
#include <string.h>
#include <wchar.h>

#define DECLSPEC_EXPORT __declspec(dllexport)
#define WINE_NO_DEBUG_MSGS
#define WINE_NO_TRACE_MSGS
#define __WINESRC__
#include "wine/debug.h"
#undef __WINE_GET_DEBUGGING_ERR
#define __WINE_GET_DEBUGGING_ERR(channel) 0

/* Private flags from Wine's oaidl.idl. */
#define FADF_DATADELETED 0x1000
#define FADF_CREATEVECTOR 0x2000
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

#ifndef DECLSPEC_HOTPATCH
#define DECLSPEC_HOTPATCH
#endif

#endif
