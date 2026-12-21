#include <windows.h>

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

static HANDLE request,reply;
static BYTE state[256];

static void create_queue(void)
{
    MSG message;
    PeekMessageW(&message,NULL,0,0,PM_NOREMOVE);
}

static DWORD WINAPI reader(void *arg)
{
    CHECK(WaitForSingleObject(request,10000)==WAIT_OBJECT_0,11);
    create_queue();
    CHECK(SetEvent(reply),12);
    for (int i=0;i<3;i++) {
        BYTE keys[256];
        CHECK(WaitForSingleObject(request,10000)==WAIT_OBJECT_0,13);
        CHECK(GetKeyboardState(keys),14);
        CHECK(keys[VK_F20]==(i==1 ? 128 : 0),15+i);
        CHECK(SetEvent(reply),18);
    }
    CHECK(WaitForSingleObject(request,10000)==WAIT_OBJECT_0,19);
    return 42;
}

static void next_step(void)
{
    CHECK(SetEvent(request) && WaitForSingleObject(reply,10000)==WAIT_OBJECT_0,20);
}

void start(void)
{
    CHECK(WaitForInputIdle(GetCurrentProcess(),0)==WAIT_FAILED && GetLastError()==ERROR_NOT_GUI_PROCESS,10);
    DWORD self=GetCurrentThreadId(),other,code;
    request=CreateEventW(NULL,FALSE,FALSE,NULL);
    reply=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE worker=CreateThread(NULL,0,reader,NULL,0,&other);
    CHECK(request && reply && worker,21);
    create_queue();
    CHECK(!AttachThreadInput(self,self,TRUE) && GetLastError()==ERROR_INVALID_PARAMETER,22);
    CHECK(!AttachThreadInput(self,0,TRUE) && GetLastError()==ERROR_INVALID_PARAMETER,23);
    CHECK(!AttachThreadInput(self,other,TRUE) && GetLastError()==ERROR_INVALID_PARAMETER,24);
    next_step();
    CHECK(!AttachThreadInput(self,other,FALSE) && GetLastError()==ERROR_INVALID_PARAMETER,25);
    state[VK_F20]=128;
    CHECK(SetKeyboardState(state),26);
    next_step();
    SetLastError(0xabcd);
    CHECK(AttachThreadInput(self,other,TRUE) && GetLastError()==0xabcd,27);
    BYTE keys[256];
    CHECK(GetKeyboardState(keys) && !keys[VK_F20],28);
    CHECK(SetKeyboardState(state) && AttachThreadInput(self,other,TRUE) &&
          AttachThreadInput(other,self,FALSE),29);
    next_step();
    CHECK(AttachThreadInput(other,self,FALSE) && GetKeyboardState(keys) && !keys[VK_F20],30);
    next_step();
    CHECK(AttachThreadInput(self,other,TRUE) && SetEvent(request),31);
    CHECK(WaitForSingleObject(worker,10000)==WAIT_OBJECT_0 &&
          GetExitCodeThread(worker,&code) && code==42,32);
    CHECK(!AttachThreadInput(self,other,FALSE) && GetLastError()==ERROR_INVALID_PARAMETER,33);
    CHECK(CloseHandle(worker) && CloseHandle(request) && CloseHandle(reply),34);
    ExitProcess(42);
}
