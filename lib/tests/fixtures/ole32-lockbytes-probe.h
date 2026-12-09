#include <ole2.h>

static void check_ole32_lockbytes(void)
{
    HMODULE ole32 = LoadLibraryW(L"ole32.dll");
    if (!ole32) ExitProcess(122);
    HRESULT (WINAPI *create)(HGLOBAL, BOOL, ILockBytes **) =
        (void *)required(ole32, "CreateILockBytesOnHGlobal");
    HRESULT (WINAPI *get_handle)(ILockBytes *, HGLOBAL *) =
        (void *)required(ole32, "GetHGlobalFromILockBytes");
    ILockBytes *bytes;
    if (create(NULL, TRUE, &bytes) != S_OK || !bytes) ExitProcess(123);
    HGLOBAL handle, grown;
    if (get_handle(bytes, &handle) != S_OK || !handle ||
        ILockBytes_WriteAt(bytes, (ULARGE_INTEGER){.QuadPart=0}, "wine", 4, NULL) != S_OK ||
        ILockBytes_WriteAt(bytes, (ULARGE_INTEGER){.QuadPart=4}, "123", 3, NULL) != S_OK ||
        get_handle(bytes, &grown) != S_OK || handle != grown)
        ExitProcess(124);
    STATSTG stat;
    ULONG count = 0;
    char copy[7];
    if (ILockBytes_Stat(bytes, &stat, STATFLAG_NONAME) != S_OK ||
        stat.type != STGTY_LOCKBYTES || stat.cbSize.QuadPart != 7 ||
        ILockBytes_ReadAt(bytes, (ULARGE_INTEGER){.QuadPart=0}, copy, 7, &count) != S_OK ||
        count != 7 || copy[0] != 'w' || copy[3] != 'e' || copy[6] != '3')
        ExitProcess(125);
    if (ILockBytes_SetSize(bytes, (ULARGE_INTEGER){.QuadPart=3}) != S_OK ||
        ILockBytes_ReadAt(bytes, (ULARGE_INTEGER){.QuadPart=0}, copy, 7, &count) != STG_E_READFAULT ||
        count != 3 || ILockBytes_Release(bytes) != 0)
        ExitProcess(126);
    SetLastError(0);
    if (GlobalSize(handle) || GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(127);
}
