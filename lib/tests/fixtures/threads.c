#include <windows.h>
__declspec(dllimport) unsigned thread_notifications(unsigned attach);
__declspec(dllimport) int _cputs(const char *);

struct shared {
    HANDLE producer;
    LONG phase, value;
    DWORD producer_id, waiter_id;
    void *producer_stack, *waiter_stack;
    void *process_heap;
};
static struct shared *shared;
static LONG observed;
static RTL_CRITICAL_SECTION lock = {.LockCount = -1};
static LONG entered;

__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);

__declspec(dllimport) LONG NTAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
static char search_text[32768];
static LONG ready, go, increments, searching;
static LONG critical_count;
static DWORD WINAPI count(void *arg)
{
    InterlockedIncrement(&ready);
    while (!InterlockedCompareExchange(&go,0,0)) {}
    for (int i=0;i<100000;++i) InterlockedIncrement(&increments);
    InterlockedIncrement(&searching);
    for (int i=0;i<64;++i) {
        if (strchr(search_text,'!') != search_text+sizeof(search_text)-2) return 1;
        char *buf = HeapAlloc(shared->process_heap,0,96);
        if (!buf) return 2;
        buf[95] = (char)i;
        RtlEnterCriticalSection(&lock);
        critical_count += buf[95];
        RtlLeaveCriticalSection(&lock);
        if (!HeapFree(shared->process_heap,0,buf)) return 3;
    }
    return 0;
}

static DWORD WINAPI scan_revoked_page(void *arg)
{
    while (strchr(search_text,'!') == search_text+sizeof(search_text)-2)
        InterlockedIncrement(&searching);
    return 1;
}

static DWORD WINAPI contend(void *arg)
{
    InterlockedExchange(&entered,1);
    RtlEnterCriticalSection(&lock);
    InterlockedIncrement(&observed);
    RtlLeaveCriticalSection(&lock);
    return 31;
}

static DWORD WINAPI produce(void *param)
{
    int local;
    struct shared *s = param;
    if (s != shared || s->phase != 1 || GetProcessHeap() != s->process_heap) return 1;
    s->producer_stack = &local;
    s->producer_id = GetCurrentThreadId();
    s->value = 40;
    InterlockedIncrement(&observed);
    _cputs("producer wrote 40\n");
    return 17;
}
static DWORD WINAPI consume(void *param)
{
    int local;
    struct shared *s = param;
    s->waiter_stack = &local;
    s->waiter_id = GetCurrentThreadId();
    InterlockedExchange(&s->phase,1);
    if (WaitForSingleObject(s->producer,INFINITE) != WAIT_OBJECT_0) return 2;
    if (s->value != 40 || observed != 1) return 3;
    s->value += 2;
    _cputs("waiter read 40 and wrote 42\n");
    ExitThread(23);
}
static DWORD WINAPI echo_argument(void *arg)
{
    return (DWORD)(ULONG_PTR)arg;
}

static void check_many_threads(void)
{
    HANDLE workers[36];
    for (DWORD i=0; i<36; ++i) {
        workers[i] = CreateThread(NULL,0,echo_argument,(void *)(ULONG_PTR)i,CREATE_SUSPENDED,NULL);
        if (!workers[i]) ExitProcess(34);
    }
    for (DWORD i=0; i<36; ++i) {
        DWORD code;
        if (ResumeThread(workers[i]) != 1 || WaitForSingleObject(workers[i],INFINITE) ||
            !GetExitCodeThread(workers[i],&code) || code != i || !CloseHandle(workers[i])) ExitProcess(35);
    }
}
// All workers execute the same guest PCs with distinct register values.
// Rewrite the same code address between two synchronized calls on every CPU.
__declspec(dllimport) LONG NTAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
static unsigned char *code_page = (void *)0x25000000000ull;
static LONG arrived, phase, checked;
static unsigned char *vector_block(unsigned index)
{
    return code_page + 8192 - 36 - index * 64;
}
static DWORD WINAPI shared_code(void *arg)
{
    DWORD seed = (DWORD)(ULONG_PTR)arg;
    DWORD (*volatile same_page)(void) = (void *)code_page;
    DWORD (*volatile word_change)(void) = (void *)(code_page + 67);
    DWORD (*volatile tail_change)(void) = (void *)(code_page + 99);
    DWORD (*volatile branch)(ULONGLONG) = (void *)(code_page + 256);
    DWORD (*cross_page)(void) = (void *)(code_page + 4094);
    DWORD (*volatile direct)(ULONGLONG) = (void *)(code_page + 8704);
    DWORD (*volatile indirect)(ULONGLONG, void *) = (void *)(code_page + 8736);
    InterlockedIncrement(&arrived);
    while (!InterlockedCompareExchange(&phase,0,0)) {}
    for (unsigned i=0; i<100000; ++i) {
        ULONGLONG value = ((ULONGLONG)i << 32) | seed;
        if (same_page() != 17 || branch(value) != i + 1 || direct(value) != i + 1 ||
            indirect(value, code_page + 12800) != i + 1) ExitProcess(39);
    }
    if (word_change() != 18 || tail_change() != 18) ExitProcess(39);
    for (unsigned i=0; i<3; ++i) {
        DWORD (*volatile call)(void) = (void *)vector_block(i);
        for (unsigned n=0; n<2048; ++n) if (call() != 7) ExitProcess(39);
    }
    if (cross_page() != 33) ExitProcess(39);
    volatile DWORD sum = seed;
    for (DWORD i=0; i<250000; ++i) sum += i;
    InterlockedIncrement(&checked);
    while (InterlockedCompareExchange(&phase,0,0) == 1) {}
    for (unsigned i=0; i<100000; ++i) {
        ULONGLONG value = ((ULONGLONG)i << 32) | seed;
        if (same_page() != 29 || branch(value) != i + 9 || direct(value) != i + 7 ||
            indirect(value, code_page + 12800) != i + 7 ||
            indirect(value, code_page + 288) != i + 9) return 2;
    }
    if (word_change() != 30 || tail_change() != 0x10012) return 2;
    for (unsigned i=0; i<3; ++i) {
        DWORD (*volatile call)(void) = (void *)vector_block(i);
        if (call() != (i ? i+7 : 0x1000007)) return 2;
    }
    if (cross_page() != 289) return 2;
    return sum;
}

static void check_shared_code(void)
{
    HANDLE workers[8];
    SIZE_T size = 16384;
    if (NtAllocateVirtualMemory((HANDLE)(LONG_PTR)-1,(void **)&code_page,0,&size,
                                MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE)) ExitProcess(36);
    // Two unaligned 11-byte blocks. Change just one byte in the first
    // eight bytes of one block and just one byte in the tail of the other.
    for (unsigned off = 67; off <= 99; off += 32) {
        code_page[off] = 0xb8; // mov eax,17
        code_page[off + 1] = 17;
        code_page[off + 5] = 0x05; // add eax,1
        code_page[off + 6] = 1;
        code_page[off + 10] = 0xc3;
    }
    // Keep a hot 64-bit jump intact. Only its same-page destination
    // changes between phases, after all workers have run the first one.
    static const unsigned char jump[] = {0x48,0x89,0xc8, 0xeb,27}; // mov rax,rcx; jmp +27
    static const unsigned char dest[] = {0x48,0xc1,0xe8,32, 0x83,0xc0,1, 0xc3}; // shr rax,32; add eax,1; ret
    for (unsigned i=0; i<sizeof(jump); ++i) code_page[256+i]=jump[i];
    for (unsigned i=0; i<sizeof(dest); ++i) code_page[288+i]=dest[i];
    // Page three stays unchanged. Warm two paths into page four, then
    // modify only their target and also give JMP RDX an unexpected target.
    static const unsigned char direct[] = {0x48,0x89,0xc8, 0xe9,0xf8,0x0f,0,0}; // mov rax,rcx; jmp +4088
    static const unsigned char indirect[] = {0x48,0x89,0xc8, 0xff,0xe2}; // mov rax,rcx; jmp rdx
    for (unsigned i=0; i<sizeof(direct); ++i) code_page[8704+i]=direct[i];
    for (unsigned i=0; i<sizeof(indirect); ++i) code_page[8736+i]=indirect[i];
    for (unsigned i=0; i<sizeof(dest); ++i) code_page[12800+i]=dest[i];
    code_page[0] = code_page[4094] = 0xb8; // mov eax,imm32; ret
    code_page[1] = 17;
    code_page[4095] = 33;
    code_page[5] = code_page[4099] = 0xc3;
    // Unaligned 36-byte blocks. The first RET ends exactly at a page
    // boundary. Change one immediate per block in a different span.
    for (unsigned i=0; i<3; ++i) {
        unsigned char *block=vector_block(i);
        for (unsigned j=0; j<7; ++j) {
            block[5*j]=j ? 0x05 : 0xb8; // mov eax,1 then six add eax,1
            block[5*j+1]=1;
        }
        block[35]=0xc3;
    }
    for (DWORD i=0; i<8; ++i) {
        workers[i] = CreateThread(NULL,0,shared_code,(void *)(ULONG_PTR)i,0,NULL);
        if (!workers[i]) ExitProcess(37);
    }
    while (InterlockedCompareExchange(&arrived,0,0) != 8) {}
    InterlockedExchange(&phase,1);
    while (InterlockedCompareExchange(&checked,0,0) != 8) {}
    code_page[1] = 29;
    code_page[67 + 1] = 29;
    code_page[99 + 8] = 1;
    code_page[288 + 6] = 9;
    code_page[12800 + 6] = 7;
    code_page[4096] = 1; // change only the second page of the crossing instruction
    vector_block(0)[34]=1; // tail after the second 16-byte chunk
    vector_block(1)[16]=2;
    vector_block(2)[1]=3;
    InterlockedExchange(&phase,2);
    for (DWORD i=0; i<8; ++i) {
        DWORD result;
        if (WaitForSingleObject(workers[i],INFINITE) || !GetExitCodeThread(workers[i],&result) ||
            result != (DWORD)(249999ull*250000/2+i) || !CloseHandle(workers[i])) ExitProcess(38);
    }
    ExitProcess(42);
}
static DWORD WINAPI end_process(void *arg)
{
    ExitProcess(37);
}
static DWORD WINAPI finish_last(void *arg)
{
    // The main thread has no work left after starting this thread.
    if (WaitForSingleObject((HANDLE)(LONG_PTR)-2,30) != WAIT_TIMEOUT) return 1;
    return 43;
}
void start(void)
{
    WCHAR mode = GetCommandLineW()[0];
    for (unsigned i=0;i<sizeof(search_text)-2;++i) search_text[i] = 'x';
    search_text[sizeof(search_text)-2] = '!';
    if (mode == L'&') check_shared_code();
    if (mode == L'%') {
        HANDLE reader = CreateThread(NULL,0,scan_revoked_page,NULL,0,NULL);
        if (!reader) ExitProcess(30);
        while (!InterlockedCompareExchange(&searching,0,0)) {}
        void *page = &search_text[4096];
        SIZE_T size = 1;
        ULONG old;
        if (NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&page,&size,PAGE_NOACCESS,&old)) ExitProcess(31);
        WaitForSingleObject(reader,5000);
        ExitProcess(32);
    }
    if (mode == L'#' || mode == L'$') {
        HANDLE t = CreateThread(NULL,0,mode == L'#' ? end_process : finish_last,NULL,0,NULL);
        if (!t) ExitProcess(22);
        if (mode == L'$') ExitThread(41);
        WaitForSingleObject(t,INFINITE);
        ExitProcess(23);
    }
    DWORD a, b, code;
    shared = HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*shared));
    if (!shared) ExitProcess(10);
    shared->process_heap = GetProcessHeap();
    shared->producer = CreateThread(NULL,0,produce,shared,CREATE_SUSPENDED,&a);
    if (!shared->producer) ExitProcess(11);
    HANDLE waiter = CreateThread(NULL,0,consume,shared,0,&b);
    if (!waiter) ExitProcess(12);
    while (!InterlockedCompareExchange(&shared->phase,0,0)) {}
    if (WaitForSingleObject(waiter,15) != WAIT_TIMEOUT ||
        !GetExitCodeThread(waiter,&code) || code != STILL_ACTIVE) ExitProcess(13);
    _cputs("main resumed producer while waiter blocked\n");
    if (ResumeThread(shared->producer) != 1 || WaitForSingleObject(waiter,INFINITE)) ExitProcess(14);
    if (!GetExitCodeThread(shared->producer,&code) || code != 17 ||
        !GetExitCodeThread(waiter,&code) || code != 23) ExitProcess(15);
    if (a == b || a == GetCurrentThreadId() || b == GetCurrentThreadId() ||
        a != shared->producer_id || b != shared->waiter_id ||
        shared->producer_stack == shared->waiter_stack) ExitProcess(16);
    code = shared->value;
    CloseHandle(waiter);
    CloseHandle(shared->producer);
    RtlEnterCriticalSection(&lock);
    HANDLE contender = CreateThread(NULL,0,contend,NULL,0,NULL);
    if (!contender) ExitProcess(17);
    while (!InterlockedCompareExchange(&entered,0,0)) {}
    if (WaitForSingleObject(contender,10) != WAIT_TIMEOUT || lock.LockCount < 1 || observed != 1) ExitProcess(18);
    RtlLeaveCriticalSection(&lock);
    if (WaitForSingleObject(contender,INFINITE) || observed != 2 ||
        !GetExitCodeThread(contender,&a) || a != 31) ExitProcess(19);
    CloseHandle(contender);
    // Exercise thread state and stack reuse.
    for (int i=0; i<24; ++i) {
        contender = CreateThread(NULL,16384,contend,NULL,0,NULL);
        if (!contender || WaitForSingleObject(contender,INFINITE) || !CloseHandle(contender)) ExitProcess(20);
    }
    if (thread_notifications(1) != 27 || thread_notifications(0) != 27) ExitProcess(21);
    check_many_threads();
    HANDLE counters[2];
    for (int i=0;i<2;++i) {
        counters[i] = CreateThread(NULL,0,count,NULL,0,NULL);
        if (!counters[i]) ExitProcess(26);
    }
    while (InterlockedCompareExchange(&ready,0,0) != 2) {}
    InterlockedExchange(&go,1);
    while (InterlockedCompareExchange(&searching,0,0) != 2) {}
    // Change protection on an interior page while other threads search the string.
    for (int i=0;i<64;++i) {
        void *page = &search_text[4096];
        SIZE_T size = 1;
        ULONG old;
        if (NtProtectVirtualMemory((HANDLE)(LONG_PTR)-1,&page,&size,
                                   i%2 ? PAGE_READWRITE : PAGE_READONLY,&old)) ExitProcess(29);
    }
    for (int i=0;i<2;++i) {
        if (WaitForSingleObject(counters[i],INFINITE) || !GetExitCodeThread(counters[i],&a) ||
            a || !CloseHandle(counters[i])) ExitProcess(27);
    }
    if (increments != 200000 || critical_count != 2*2016) ExitProcess(28);
    HeapFree(GetProcessHeap(),0,shared);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    DWORD child_code;
    if (!CreateProcessW(L"threads.exe",L"#",0,0,FALSE,0,0,0,&si,&pi) ||
        WaitForSingleObject(pi.hProcess,INFINITE) || !GetExitCodeProcess(pi.hProcess,&child_code) ||
        child_code != 37) ExitProcess(24);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!CreateProcessW(L"threads.exe",L"$",0,0,FALSE,0,0,0,&si,&pi) ||
        WaitForSingleObject(pi.hProcess,INFINITE) || !GetExitCodeThread(pi.hThread,&child_code) ||
        child_code != 41 || !GetExitCodeProcess(pi.hProcess,&child_code) || child_code != 43) ExitProcess(25);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!CreateProcessW(L"threads.exe",L"%",0,0,FALSE,0,0,0,&si,&pi) ||
        WaitForSingleObject(pi.hProcess,INFINITE) || !GetExitCodeProcess(pi.hProcess,&child_code) ||
        child_code != 0xc0000005u) ExitProcess(33);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    ExitProcess(code);
}
