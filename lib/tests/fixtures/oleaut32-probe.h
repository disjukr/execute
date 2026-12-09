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

static DWORD WINAPI check_error_slot_isolation(void *arg)
{
    HRESULT (WINAPI *get_error)(ULONG, IErrorInfo **) = arg;
    IErrorInfo *info;
    return get_error(0, &info) == S_FALSE && !info ? 0 : 1;
}

static void check_com_error_info(void)
{
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    HRESULT (WINAPI *get_error)(ULONG, IErrorInfo **) = (void *)required(oleaut, MAKEINTRESOURCEA(200));
    HRESULT (WINAPI *set_error)(ULONG, IErrorInfo *) = (void *)required(oleaut, MAKEINTRESOURCEA(201));
    HRESULT (WINAPI *create_error)(ICreateErrorInfo **) = (void *)required(oleaut, MAKEINTRESOURCEA(202));
    void (WINAPI *free_string)(BSTR) = (void *)required(oleaut, "SysFreeString");
    const IID iid_error_info = {0x1cf2b120, 0x547d, 0x101b, {0x8e, 0x65, 0x08, 0x00, 0x2b, 0x2b, 0xd1, 0x19}};

    IErrorInfo *info;
    if (get_error(0, &info) != S_FALSE || info) ExitProcess(76);
    ICreateErrorInfo *creation;
    if (create_error(&creation) != S_OK ||
        ICreateErrorInfo_SetDescription(creation, L"sample error") != S_OK ||
        ICreateErrorInfo_QueryInterface(creation, &iid_error_info, (void **)&info) != S_OK)
        ExitProcess(77);
    ICreateErrorInfo_Release(creation);
    if (set_error(0, info) != S_OK) ExitProcess(78);
    IErrorInfo_Release(info);

    DWORD status;
    HANDLE thread = CreateThread(NULL, 0, check_error_slot_isolation, get_error, 0, NULL);
    if (!thread || WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &status) || status)
        ExitProcess(79);
    CloseHandle(thread);

    BSTR description;
    if (get_error(0, &info) != S_OK ||
        IErrorInfo_GetDescription(info, &description) != S_OK ||
        !description || description[0] != L's' || description[12])
        ExitProcess(80);
    free_string(description);
    IErrorInfo_Release(info);
    if (get_error(0, &info) != S_FALSE || info) ExitProcess(81);
}
