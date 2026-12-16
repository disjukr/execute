/* A launcher with an unrelated file name and no package identity. */
#include <windows.h>
#include <shellapi.h>

void start(void)
{
    SHELLEXECUTEINFOW request = {0};
    request.cbSize = sizeof(request);
    request.lpFile = TEST_PROTOCOL;
    request.nShow = SW_SHOWDEFAULT;
    ExitProcess(ShellExecuteExW(&request) ? 0 : 1);
}
