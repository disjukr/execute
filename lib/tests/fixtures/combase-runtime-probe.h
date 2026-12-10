#include <propidl.h>

static void check_combase_runtime(void)
{
    HMODULE com = LoadLibraryW(L"combase.dll");
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    HMODULE automation = LoadLibraryW(L"oleaut32.dll");
    HRESULT (WINAPI *initialize)(void *, DWORD) = (void *)required(com, "CoInitializeEx");
    void (WINAPI *uninitialize)(void) = (void *)required(ole, "CoUninitialize");
    HRESULT (WINAPI *ro_initialize)(DWORD) = (void *)required(com, "RoInitialize");
    HRESULT (WINAPI *guid_create)(GUID *) = (void *)required(ole, "CoCreateGuid");
    HRESULT (WINAPI *wait)(DWORD,DWORD,ULONG,HANDLE *,DWORD *) =
        (void *)required(com, "CoWaitForMultipleHandles");
    HRESULT (WINAPI *clear)(PROPVARIANT *) = (void *)required(com, "PropVariantClear");
    void *(WINAPI *allocate)(SIZE_T) = (void *)required(com, "CoTaskMemAlloc");
    SAFEARRAY *(WINAPI *array_create)(VARTYPE,LONG,ULONG) =
        (void *)required(automation, "SafeArrayCreateVector");
    BSTR (WINAPI *string_create)(const WCHAR *) = (void *)required(automation, "SysAllocString");
    if (initialize(NULL, COINIT_APARTMENTTHREADED) != S_OK ||
        initialize(NULL, COINIT_MULTITHREADED) != RPC_E_CHANGED_MODE || ro_initialize(0) != S_FALSE)
        ExitProcess(181);
    uninitialize();
    if (initialize(NULL, COINIT_MULTITHREADED) != RPC_E_CHANGED_MODE) ExitProcess(182);
    uninitialize();
    if (initialize(NULL, COINIT_MULTITHREADED) != S_OK) ExitProcess(183);
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *event_create)(void *,BOOL,BOOL,LPCWSTR) =
        (void *)required(kernel, "CreateEventW");
    BOOL (WINAPI *event_close)(HANDLE) = (void *)required(kernel, "CloseHandle");
    HANDLE event = event_create(NULL, FALSE, TRUE, NULL);
    DWORD index = 7;
    if (!event || wait(COWAIT_WAITALL, 0, 1, &event, &index) != S_OK || index != 0 ||
        wait(0, 0, 1, &event, &index) != RPC_S_CALLPENDING ||
        wait(0, 0, 0, &event, &index) != RPC_E_NO_SYNC || !event_close(event))
        ExitProcess(189);
    uninitialize();

    GUID first, second;
    if (guid_create(NULL) != E_INVALIDARG || guid_create(&first) != S_OK ||
        guid_create(&second) != S_OK || (first.Data3 >> 12) != 4 ||
        (first.Data4[0] >> 6) != 2 || (second.Data3 >> 12) != 4 || (second.Data4[0] >> 6) != 2)
        ExitProcess(184);
    BOOL identical = TRUE;
    for (unsigned i = 0; i < sizeof(first); i++)
        if (((BYTE *)&first)[i] != ((BYTE *)&second)[i]) identical = FALSE;
    if (identical) ExitProcess(185);

    PROPVARIANT variant = {0};
    variant.vt = VT_ARRAY | VT_I4;
    variant.parray = array_create(VT_I4, -1, 2);
    if (!variant.parray || clear(&variant) != S_OK || variant.vt != VT_EMPTY || variant.parray)
        ExitProcess(186);
    variant.vt = VT_VECTOR | VT_BSTR;
    variant.cabstr.cElems = 1;
    variant.cabstr.pElems = allocate(sizeof(BSTR));
    if (!variant.cabstr.pElems || !(variant.cabstr.pElems[0] = string_create(L"owned")) ||
        clear(&variant) != S_OK || variant.vt != VT_EMPTY || variant.cabstr.pElems)
        ExitProcess(187);
    variant.vt = 0x7fff;
    if (clear(NULL) != S_OK || clear(&variant) != STG_E_INVALIDPARAMETER || variant.vt != VT_EMPTY)
        ExitProcess(188);
}
