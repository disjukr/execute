#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>

__declspec(dllimport) void WINAPI TestSetCommonDialogError(DWORD error);
#ifdef COMDLG_THREADS
__declspec(dllimport) int __cdecl _cputs(const char *);
#endif

static int equals(const WCHAR *left, const WCHAR *right)
{
    while (*left && *left == *right) { ++left; ++right; }
    return *left == *right;
}

#ifdef COMDLG_THREADS
static DWORD WINAPI worker(void *unused)
{
    if (CommDlgExtendedError()) return 1;
    TestSetCommonDialogError(PDERR_NODEFAULTPRN);
    return CommDlgExtendedError() == PDERR_NODEFAULTPRN ? 42 : 2;
}
#endif

void start(void)
{
    WCHAR output[32] = L"untouched";
    WCHAR in_place[] = L"C:\\folder\\notes.txt";
    const WCHAR unicode[] = L"\\\\guest\\share\\\xd55c\uae00-\xd83d\xdd39.txt";
    if (CommDlgExtendedError() ||
        GetFileTitleW(L"X:\\project\\report.txt", NULL, 0) != 11 ||
        GetFileTitleW(L"X:\\project\\report.txt", output, 10) != 11 ||
        !equals(output, L"untouched") ||
        GetFileTitleW(L"X:\\project\\report.txt", output, 11) ||
        !equals(output, L"report.txt")) ExitProcess(1);
    if (GetFileTitleW(unicode, NULL, 0) != 10 ||
        GetFileTitleW(unicode, output, ARRAYSIZE(output)) ||
        !equals(output, L"\xd55c\uae00-\xd83d\xdd39.txt") ||
        GetFileTitleW(in_place, in_place, ARRAYSIZE(in_place)) ||
        !equals(in_place, L"notes.txt")) ExitProcess(2);
    if (GetFileTitleW(NULL, output, ARRAYSIZE(output)) != -1 ||
        GetFileTitleW(L"", output, ARRAYSIZE(output)) != -1 ||
        GetFileTitleW(L"X:\\folder\\", output, ARRAYSIZE(output)) != -1 ||
        GetFileTitleW(L"X:\\folder\\*.txt", output, ARRAYSIZE(output)) != -1 ||
        GetFileTitleW(L"report.txt", NULL, 1) != -1 ||
        !equals(output, L"\xd55c\uae00-\xd83d\xdd39.txt")) ExitProcess(3);
    TestSetCommonDialogError(CDERR_STRUCTSIZE);
    if (CommDlgExtendedError() != CDERR_STRUCTSIZE ||
        GetFileTitleW(L"invalid*", output, ARRAYSIZE(output)) != -1 ||
        CommDlgExtendedError() != CDERR_STRUCTSIZE) ExitProcess(4);
#ifdef COMDLG_THREADS
    DWORD result;
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!thread || WaitForSingleObject(thread, 5000) ||
        !GetExitCodeThread(thread, &result) || result != 42 ||
        !CloseHandle(thread) || CommDlgExtendedError() != CDERR_STRUCTSIZE) ExitProcess(5);
#endif
    TestSetCommonDialogError(0);
    if (CommDlgExtendedError()) ExitProcess(6);
#ifdef COMDLG_THREADS
    _cputs("Common-dialog titles and thread-local errors verified\n");
#endif
    ExitProcess(42);
}
