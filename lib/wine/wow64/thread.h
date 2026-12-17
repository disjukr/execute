/* User routines and DLL callbacks must run on the x86 side of the CPU
 * transition, including the implicit ExitThread on normal return. */
HANDLE WINAPI GuestCreateThread(SECURITY_ATTRIBUTES *,SIZE_T,LPTHREAD_START_ROUTINE,
                                void *,DWORD,DWORD *,DWORD);
void WINAPI GuestExitThread(DWORD) __attribute__((noreturn));
static void release_thread_fls(void);
static void notify_thread(DWORD reason)
{
    DWORD base=0;
    while ((base=GuestModule(WOW_MODULE_NOTIFY,base,reason,0))) {
        dll_entry entry=(dll_entry)GuestModule(WOW_MODULE_ENTRY,base,0,0);
        tls_callbacks(base,reason,NULL);
        if (entry && (HMODULE)base!=main_image()) entry((HMODULE)base,reason,NULL);
    }
}
__attribute__((noreturn)) void WINAPI PortExitThread(DWORD code)
{
    release_thread_fls();
    notify_thread(DLL_THREAD_DETACH);
    tls_thread_exit();
    GuestExitThread(code);
}
__attribute__((noreturn)) void WINAPI PortFreeLibraryAndExitThread(HMODULE module,DWORD code)
{
    PortFreeLibrary(module);
    PortExitThread(code);
}
static void WINAPI enter_thread(LPTHREAD_START_ROUTINE proc,void *arg)
{
    if (!tls_thread_init()) GuestExitThread(ERROR_NOT_ENOUGH_MEMORY);
    notify_thread(DLL_THREAD_ATTACH);
    PortExitThread(proc(arg));
}
HANDLE WINAPI PortCreateThread(SECURITY_ATTRIBUTES *sa,SIZE_T stack,LPTHREAD_START_ROUTINE proc,
                               void *arg,DWORD flags,DWORD *id)
{
    return GuestCreateThread(sa,stack,proc,arg,flags,id,(DWORD)enter_thread);
}
