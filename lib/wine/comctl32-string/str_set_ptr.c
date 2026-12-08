/* COMCTL32 #236, adapted from Wine dlls/comctl32/string.c.
 * Wine licenses this code under LGPL-2.1-or-later. */
#include <windows.h>

BOOL WINAPI execute_Str_SetPtrW(WCHAR **slot,const WCHAR *src)
{
    if (!slot) return FALSE;
    WCHAR *old=*slot;

    /* The API expects a fixed, caller-owned pointer (or NULL), not an
     * opaque movable handle or borrowed literal. Validate against the
     * guest heap before letting LocalFree update its ownership registry. */
    if (old && !HeapValidate(GetProcessHeap(),0,old)) return FALSE;
    if (!src) {
        if (old && LocalFree(old)) return FALSE;
        *slot=NULL;
        return TRUE;
    }

    SIZE_T chars=0;
    const SIZE_T max_chars=MAXDWORD/sizeof(WCHAR);
    while (chars<max_chars && src[chars]) ++chars;
    if (chars==max_chars) return FALSE;
    ++chars;
#ifdef EXECUTE_STR_SET_PTR_TEST_FAIL_ALLOCATION
    /* Compiled only into the fault-injection DLL. */
    if (chars>16) return FALSE;
#endif
    /* LocalReAlloc is not in the compact guest. Use the registered fixed
     * LocalAlloc/LocalFree pair, not HeapReAlloc on a registered block.
     * Read before dropping old, because src can refer to old or its suffix. */
    WCHAR *copy=LocalAlloc(LMEM_ZEROINIT,chars*sizeof(*copy));
    if (!copy) return FALSE;
    for (SIZE_T i=0;i<chars;++i) copy[i]=src[i];
    if (old && LocalFree(old)) {
        LocalFree(copy);
        return FALSE;
    }
    *slot=copy;
    return TRUE;
}
