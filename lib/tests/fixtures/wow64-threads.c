#include <windows.h>
#include <intrin.h>

struct context {
    DWORD parent,index,teb,child;
    HANDLE event;
    CRITICAL_SECTION lock;
    LONG stage;
};
static DWORD WINAPI worker(void *param)
{
    struct context *ctx=param;
    DWORD id=GetCurrentThreadId();
    if (id==ctx->parent || id!=ctx->child || __readfsdword(0x18)==ctx->teb ||
        __readfsdword(0x24)!=id || !GetModuleHandleW(NULL)) return 10;
    HMODULE lib=GetModuleHandleW(L"kernel32");
    if (!lib || !GetProcAddress(lib,"CreateThread")) return 11;
    if (TlsGetValue(ctx->index) || !TlsSetValue(ctx->index,ctx)) return 12;
    InterlockedIncrement(&ctx->stage);
    if (!SetEvent(ctx->event)) return 13;
    EnterCriticalSection(&ctx->lock);
    if (ctx->stage!=2 || TlsGetValue(ctx->index)!=ctx) return 14;
    LeaveCriticalSection(&ctx->lock);
    return 42;
}
static DWORD WINAPI quit(void *arg)
{
    ExitThread((DWORD)arg);
}
void start(void)
{
    struct context ctx;
    ctx.parent=GetCurrentThreadId();
    ctx.teb=__readfsdword(0x18);
    ctx.index=TlsAlloc();
    ctx.event=CreateEventW(NULL,FALSE,FALSE,NULL);
    ctx.stage=0;
    if (!ctx.event || ctx.index==TLS_OUT_OF_INDEXES || !TlsSetValue(ctx.index,(void *)1))
        ExitProcess(1);
    InitializeCriticalSection(&ctx.lock);
    EnterCriticalSection(&ctx.lock);
    HANDLE t=CreateThread(NULL,65536,worker,&ctx,CREATE_SUSPENDED,&ctx.child);
    if (!t || !ctx.child || ctx.child==ctx.parent) ExitProcess(2);
    DWORD code;
    if (GetThreadId(t)!=ctx.child || !GetExitCodeThread(t,&code) || code!=STILL_ACTIVE ||
        WaitForSingleObject(t,0)!=WAIT_TIMEOUT || ctx.stage || ResumeThread(t)!=1) ExitProcess(3);
    if (WaitForSingleObject(ctx.event,5000)!=WAIT_OBJECT_0) {
        ExitProcess(GetExitCodeThread(t,&code) && code!=STILL_ACTIVE ? code : 4);
    }
    if (InterlockedIncrement(&ctx.stage)!=2) ExitProcess(5);
    LeaveCriticalSection(&ctx.lock);
    if (WaitForSingleObject(t,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(t,&code) || code!=42)
        ExitProcess(6);
    if (TlsGetValue(ctx.index)!=(void *)1 || !TlsFree(ctx.index)) ExitProcess(7);
    DeleteCriticalSection(&ctx.lock);
    CloseHandle(t);
    CloseHandle(ctx.event);
    t=CreateThread(NULL,0,quit,(void *)43,0,NULL);
    if (!t || WaitForSingleObject(t,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(t,&code) ||
        code!=43 || !CloseHandle(t)) ExitProcess(8);
    ExitProcess(42);
}
