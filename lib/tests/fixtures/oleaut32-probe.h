#include <oleauto.h>

/* The packaged AMD64 Notepad modules import Automation by ordinal. */
static void check_oleaut32(void)
{
    HMODULE oleaut = LoadLibraryW(L"oleaut32.dll");
    if (!oleaut) ExitProcess(70);
    BSTR (WINAPI *alloc)(LPCOLESTR) = (void *)required(oleaut, MAKEINTRESOURCEA(2));
    void (WINAPI *init)(VARIANTARG *) = (void *)required(oleaut, MAKEINTRESOURCEA(8));
    HRESULT (WINAPI *destroy)(SAFEARRAY *) = (void *)required(oleaut, MAKEINTRESOURCEA(16));
    HRESULT (WINAPI *put)(SAFEARRAY *, LONG *, void *) = (void *)required(oleaut, MAKEINTRESOURCEA(26));
    SAFEARRAY *(WINAPI *vector)(VARTYPE, LONG, ULONG) = (void *)required(oleaut, MAKEINTRESOURCEA(411));
    HRESULT (WINAPI *get)(SAFEARRAY *, LONG *, void *) = (void *)required(oleaut, "SafeArrayGetElement");
    HRESULT (WINAPI *clear)(VARIANTARG *) = (void *)required(oleaut, "VariantClear");
    UINT (WINAPI *length)(BSTR) = (void *)required(oleaut, "SysStringLen");

    VARIANT value, copy;
    V_VT(&value) = VT_I8;
    V_I8(&value) = 1234;
    init(&value);
    if (V_VT(&value) != VT_EMPTY || V_I8(&value)) ExitProcess(71);
    init(&copy);
    V_VT(&value) = VT_BSTR;
    V_BSTR(&value) = alloc(L"test");
    if (!V_BSTR(&value) || length(V_BSTR(&value)) != 4) ExitProcess(72);
    SAFEARRAY *array = vector(VT_VARIANT, -1, 1);
    LONG index = -1;
    if (!array || put(array, &index, &value) != S_OK || clear(&value) != S_OK)
        ExitProcess(73);
    if (get(array, &index, &copy) != S_OK || destroy(array) != S_OK)
        ExitProcess(74);
    if (V_VT(&copy) != VT_BSTR || length(V_BSTR(&copy)) != 4 ||
        V_BSTR(&copy)[0] != L't' || V_BSTR(&copy)[4] || clear(&copy) != S_OK)
        ExitProcess(75);
}
