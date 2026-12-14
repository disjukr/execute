#define WIDL_C_INLINE_WRAPPERS
#define CONST_VTABLE
#define COBJMACROS
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <windows.h>

#define ARRAY_SIZE ARRAYSIZE
#define wcsicmp _wcsicmp
#define wcsnicmp _wcsnicmp
#define wcsdup _wcsdup
#define wcslwr _wcslwr
#define debugstr_fourcc(x) ""
#define GetSystemDefaultLocaleName GetUserDefaultLocaleName
#define RegOpenKeyA(h,k,p) RegOpenKeyExA(h,k,0,KEY_READ,p)
#define lstrcpynW dwcopy
#define swprintf dwformat
WCHAR *dwcopy(WCHAR*,const WCHAR*,int);
int dwformat(WCHAR*,size_t,const WCHAR*,unsigned);

USHORT WINAPI RtlUshortByteSwap(USHORT);
ULONG WINAPI RtlUlongByteSwap(ULONG);
