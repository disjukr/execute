#include <windows.h>
#include <oleauto.h>

#define LOAD(fn) \
    __typeof__(&fn) p##fn = (__typeof__(&fn))GetProcAddress(ole, #fn); \
    if (!p##fn) ExitProcess(__LINE__)

void start(void)
{
    HMODULE ole = LoadLibraryW(L"oleaut32.dll");
    if (!ole) ExitProcess(1);
    LOAD(SysAllocStringLen);
    LOAD(SysFreeString);
    LOAD(SysStringByteLen);
    LOAD(SafeArrayCreateVector);
    LOAD(SafeArrayPutElement);
    LOAD(SafeArrayAccessData);
    LOAD(SafeArrayUnaccessData);
    LOAD(VariantCopy);
    LOAD(VariantClear);
    if ((FARPROC)pSysAllocStringLen != GetProcAddress(ole, MAKEINTRESOURCEA(4))) ExitProcess(2);

    _Static_assert(sizeof(VARIANT) == 16 && sizeof(SAFEARRAY) == 24, "PE32 Automation layouts");
    BSTR text = pSysAllocStringLen(L"a\0b", 3);
    if (!text || pSysStringByteLen(text) != 6) ExitProcess(3);
    VARIANT src = {0}, copy = {0};
    V_VT(&src) = VT_ARRAY | VT_BSTR;
    V_ARRAY(&src) = pSafeArrayCreateVector(VT_BSTR, -3, 2);
    LONG index = -2;
    if (!V_ARRAY(&src) || V_ARRAY(&src)->cbElements != 4 ||
        pSafeArrayPutElement(V_ARRAY(&src), &index, text) != S_OK) ExitProcess(4);
    pSysFreeString(text);
    if (pVariantCopy(&copy, &src) != S_OK || V_ARRAY(&copy) == V_ARRAY(&src) ||
        pVariantClear(&src) != S_OK) ExitProcess(5);
    BSTR *items;
    if (pSafeArrayAccessData(V_ARRAY(&copy), (void **)&items) != S_OK ||
        items[0] || !items[1] || pSysStringByteLen(items[1]) != 6 ||
        items[1][0] != 'a' || items[1][1] || items[1][2] != 'b' || items[1][3]) ExitProcess(6);
    if (pSafeArrayUnaccessData(V_ARRAY(&copy)) != S_OK ||
        pVariantClear(&copy) != S_OK || V_VT(&copy) != VT_EMPTY) ExitProcess(7);
    ExitProcess(42);
}
