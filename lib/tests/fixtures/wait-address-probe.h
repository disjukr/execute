/* SPDX-License-Identifier: GPL-2.0-or-later */

typedef BOOL (WINAPI *address_wait_fn)(volatile void *,void *,SIZE_T,DWORD);
typedef void (WINAPI *address_wake_fn)(void *);

struct address_wait_context
{
    address_wait_fn wait;
    LONG *address;
    HANDLE ready, completed;
    LONG result;
};

static DWORD WINAPI wait_address_thread(void *argument)
{
    struct address_wait_context *context = argument;
    LONG expected = 0;
    SetEvent(context->ready);
    context->result = context->wait(context->address,&expected,sizeof(expected),5000) ? 1 : -1;
    SetEvent(context->completed);
    return 0;
}

static void check_wait_address(void)
{
    HMODULE base = LoadLibraryW(L"kernelbase.dll");
    address_wait_fn wait = (void *)required(base,"WaitOnAddress");
    address_wake_fn wake_one = (void *)required(base,"WakeByAddressSingle");
    address_wake_fn wake_all = (void *)required(base,"WakeByAddressAll");
    ULONGLONG value = 1, zero = 0;
    LONG address = 0, other = 0;
    HANDLE completed = CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE threads[2];
    struct address_wait_context contexts[2];

    for (SIZE_T size = 1; size <= sizeof(value); size *= 2)
        if (!wait(&value,&zero,size,0)) ExitProcess(501);
    if (wait(&value,&value,sizeof(value),10) || GetLastError() != ERROR_TIMEOUT)
        ExitProcess(502);
    if (wait(&value,&zero,3,0) || GetLastError() != ERROR_INVALID_PARAMETER)
        ExitProcess(503);
    SetLastError(12345);
    wake_one(NULL);
    wake_all(NULL);
    if (GetLastError() != 12345 || !completed) ExitProcess(504);

    for (unsigned int i = 0; i < ARRAYSIZE(threads); ++i)
    {
        contexts[i] = (struct address_wait_context){wait,&address,CreateEventW(NULL,FALSE,FALSE,NULL),completed,0};
        threads[i] = CreateThread(NULL,0,wait_address_thread,&contexts[i],0,NULL);
        if (!threads[i] || !contexts[i].ready || WaitForSingleObject(contexts[i].ready,5000) != WAIT_OBJECT_0)
            ExitProcess(505);
    }
    wake_all(&other);
    if (WaitForSingleObject(completed,100) != WAIT_TIMEOUT) ExitProcess(506);
    wake_one(&address);
    if (WaitForSingleObject(completed,1000) != WAIT_OBJECT_0 ||
        WaitForSingleObject(completed,50) != WAIT_TIMEOUT) ExitProcess(507);
    wake_all(&address);
    if (WaitForSingleObject(completed,1000) != WAIT_OBJECT_0) ExitProcess(508);
    for (unsigned int i = 0; i < ARRAYSIZE(threads); ++i)
    {
        if (WaitForSingleObject(threads[i],1000) != WAIT_OBJECT_0 || contexts[i].result != 1)
            ExitProcess(509);
        CloseHandle(contexts[i].ready);
        CloseHandle(threads[i]);
    }
    CloseHandle(completed);
    FreeLibrary(base);
}
