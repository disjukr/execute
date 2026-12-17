/* Shared Wine HSTRING, GUID and PROPVARIANT implementation for PE32. */
#define COBJMACROS
#define CONST_VTABLE
#define _OLE32_
#include <stddef.h>
#include <windows.h>
/* MinGW omits WINAPI on these three declarations. Use Wine's stdcall
 * declarations for PE32, as required by the WinRT string contract. */
#define WindowsPreallocateStringBuffer mingw_WindowsPreallocateStringBuffer
#define WindowsDeleteStringBuffer mingw_WindowsDeleteStringBuffer
#define WindowsPromoteStringBuffer mingw_WindowsPromoteStringBuffer
#include <winstring.h>
#undef WindowsPreallocateStringBuffer
#undef WindowsDeleteStringBuffer
#undef WindowsPromoteStringBuffer
#include <propidl.h>
#include <stdint.h>
#include <limits.h>
#include "../winrt/com-data.h"
