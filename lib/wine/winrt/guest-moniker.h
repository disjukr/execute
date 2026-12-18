/* Guest heap and COM bindings for Wine monikers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "compound-storage.h"
#ifdef ROT_DEFINE_GUIDS
#include <initguid.h>
#endif
#include "wine-moniker.h"

void *WINAPI storage_task_alloc(SIZE_T);
void WINAPI storage_task_free(void *);
void *WINAPI storage_task_realloc(void *, SIZE_T);
#define CoTaskMemAlloc storage_task_alloc
#define CoTaskMemFree storage_task_free
#define CoTaskMemRealloc storage_task_realloc
#define malloc storage_task_alloc
#define free storage_task_free
#define realloc storage_task_realloc
static inline void *moniker_calloc(SIZE_T n, SIZE_T size)
{
    if (size && n > SIZE_MAX / size) return NULL;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n * size);
}
#define calloc moniker_calloc
static inline int moniker_compare(const WCHAR *a, const WCHAR *b)
{
    int diff;
    while (!(diff = towupper(*a) - towupper(*b)) && *a) { a++; b++; }
    return diff;
}
#undef wcsicmp
#define wcsicmp moniker_compare
#define lstrcatW(dst,src) wcscpy((dst) + wcslen(dst), src)
HRESULT enumerate_monikers(IMoniker **names, unsigned int count, IEnumMoniker **out);
