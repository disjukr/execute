#include <winsock2.h>
#include <windows.h>
#include "winsock-offline.h"

void start(void)
{
    check_winsock();
    ExitProcess(42);
}
