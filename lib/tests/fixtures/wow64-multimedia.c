#include <windows.h>
#include <mmsystem.h>

static HANDLE arrived;
static DWORD main_tid;
static LONG calls;
static void CALLBACK tick(UINT id,UINT msg,DWORD_PTR user,DWORD_PTR a,DWORD_PTR b)
{
    if (!id || msg || a || b || user!=0xfedc9876 || GetCurrentThreadId()==main_tid)
        ExitProcess(1);
    if (InterlockedIncrement(&calls)==2) SetEvent(arrived);
}
static void timers(void)
{
    main_tid=GetCurrentThreadId();
    arrived=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!arrived || timeSetEvent(0,0,tick,0,TIME_PERIODIC)) ExitProcess(2);
    UINT later=timeSetEvent(60000,0,(LPTIMECALLBACK)arrived,0,TIME_CALLBACK_EVENT_SET);
    if (!later) ExitProcess(3);
    Sleep(30);
    UINT timer=timeSetEvent(12,1,tick,0xfedc9876,TIME_PERIODIC|TIME_KILL_SYNCHRONOUS);
    if (!timer || timer==later || WaitForSingleObject(arrived,5000)!=WAIT_OBJECT_0 ||
        timeKillEvent(timer)!=TIMERR_NOERROR || timeKillEvent(timer)!=TIMERR_NOCANDO) ExitProcess(4);
    LONG before=InterlockedCompareExchange(&calls,0,0);
    if (before<2 || timeKillEvent(later)!=TIMERR_NOERROR) ExitProcess(5);
    Sleep(40);
    if (InterlockedCompareExchange(&calls,0,0)!=before) ExitProcess(6);
    for (int n=0;n<3;n++) {
        if (!timeSetEvent(18,0,(LPTIMECALLBACK)arrived,0,TIME_CALLBACK_EVENT_SET) ||
            WaitForSingleObject(arrived,5000)!=WAIT_OBJECT_0) ExitProcess(7);
    }
    CloseHandle(arrived);
}
static HWAVEOUT wave;
static WAVEHDR headers[2];
static BYTE pcm_data[32000];
static LONG finished;
static BOOL opened,closed;
static void CALLBACK wave_callback(HWAVEOUT dev,UINT msg,DWORD_PTR user,DWORD_PTR ptr,DWORD_PTR extra)
{
    if (dev!=wave || user!=0xabcd1234 || extra) ExitProcess(11);
    if (msg==WOM_OPEN && !ptr && !opened) opened=TRUE;
    else if (msg==WOM_CLOSE && !ptr && !closed) closed=TRUE;
    else if (msg==WOM_DONE) {
        WAVEHDR *h=(WAVEHDR *)ptr;
        if (!opened || closed || h!=headers+(finished%2) || h->dwFlags!=(WHDR_DONE|WHDR_PREPARED) ||
            h->dwUser!=0x3456+finished%2) ExitProcess(12);
        if (InterlockedIncrement(&finished)==2) SetEvent(arrived);
    } else ExitProcess(13);
}
static void waveform(void)
{
    WAVEFORMATEX f={WAVE_FORMAT_PCM,2,8000,32000,4,16,0};
    if (!waveOutGetNumDevs() || waveInGetNumDevs() ||
        waveInOpen(NULL,WAVE_MAPPER,&f,0,0,WAVE_FORMAT_QUERY)!=MMSYSERR_BADDEVICEID ||
        waveOutOpen(NULL,WAVE_MAPPER,&f,0,0,WAVE_FORMAT_QUERY) ||
        waveOutOpen(NULL,9,&f,0,0,WAVE_FORMAT_QUERY)!=MMSYSERR_BADDEVICEID) ExitProcess(14);
    f.nChannels=3;
    if (waveOutOpen(NULL,0,&f,0,0,WAVE_FORMAT_QUERY)!=WAVERR_BADFORMAT) ExitProcess(15);
    f.nChannels=2;
    arrived=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!arrived || waveOutOpen(&wave,WAVE_MAPPER,&f,(DWORD_PTR)wave_callback,0xabcd1234,CALLBACK_FUNCTION) ||
        !wave || !opened || closed) ExitProcess(16);
    if (waveOutPause(wave)) ExitProcess(25);
    pcm_data[1]=64;
    pcm_data[3]=128;
    for (unsigned n=0;n<2;n++) {
        WAVEHDR *h=&headers[n];
        h->lpData=(char *)pcm_data;
        h->dwBufferLength=3200;
        h->dwUser=0x3456+n;
        if (waveOutWrite(wave,h,sizeof(*h))!=WAVERR_UNPREPARED ||
            waveOutPrepareHeader(wave,h,sizeof(*h)) || h->dwFlags!=WHDR_PREPARED ||
            waveOutWrite(wave,h,sizeof(*h)) || !(h->dwFlags&WHDR_INQUEUE) ||
            waveOutWrite(wave,h,sizeof(*h))!=WAVERR_STILLPLAYING ||
            waveOutUnprepareHeader(wave,h,sizeof(*h))!=WAVERR_STILLPLAYING) ExitProcess(17);
    }
    /* The timer worker must service guest timers while the device has
     * headers queued and while it is parked between submissions. */
    HANDLE wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    MMTIME position={TIME_SAMPLES};
    if (waveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample) ExitProcess(26);
    if (!wake || !timeSetEvent(15,0,(LPTIMECALLBACK)wake,0,TIME_CALLBACK_EVENT_SET) ||
        waveOutClose(wave)!=WAVERR_STILLPLAYING ||
        WaitForSingleObject(wake,5000)!=WAIT_OBJECT_0 || finished || waveOutRestart(wave) ||
        WaitForSingleObject(arrived,5000)!=WAIT_OBJECT_0 || finished!=2) ExitProcess(18);
    if (!timeSetEvent(15,0,(LPTIMECALLBACK)wake,0,TIME_CALLBACK_EVENT_SET) ||
        WaitForSingleObject(wake,5000)!=WAIT_OBJECT_0) ExitProcess(24);
    CloseHandle(wake);
    if (waveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample!=1600) ExitProcess(27);
    position.wType=TIME_BYTES;
    if (waveOutGetPosition(wave,&position,sizeof(position)) || position.u.cb!=6400) ExitProcess(28);
    for (unsigned n=0;n<2;n++) {
        WAVEHDR *h=&headers[n];
        h->dwBufferLength=sizeof(pcm_data);
        if (waveOutWrite(wave,h,sizeof(*h)) || h->dwFlags!=(WHDR_INQUEUE|WHDR_PREPARED)) ExitProcess(19);
    }
    if (waveOutReset(wave) || finished!=4 || waveOutReset(wave) || finished!=4) ExitProcess(20);
    if (waveOutGetPosition(wave,&position,sizeof(position)) || position.u.cb) ExitProcess(29);
    for (unsigned n=0;n<2;n++)
        if (waveOutUnprepareHeader(wave,&headers[n],sizeof(WAVEHDR)) || headers[n].dwFlags!=WHDR_DONE)
            ExitProcess(21);
    if (waveOutClose(wave) || !closed || waveOutClose(wave)!=MMSYSERR_INVALHANDLE ||
        waveOutReset(wave)!=MMSYSERR_INVALHANDLE) ExitProcess(22);
    if (waveOutOpen(&wave,0,&f,(DWORD_PTR)arrived,0,CALLBACK_EVENT) ||
        WaitForSingleObject(arrived,0)!=WAIT_OBJECT_0 || waveOutClose(wave) ||
        WaitForSingleObject(arrived,0)!=WAIT_OBJECT_0) ExitProcess(23);
    CloseHandle(arrived);
}

/* Read from the other thread's current position before seeking and
 * taking a new read window for this worker. */
static DWORD WINAPI share_file(void *file)
{
    BYTE value;
    DWORD n;
    if (!ReadFile(file,&value,1,&n,NULL) || n!=1 || value!=4096%251) return 1;
    if (SetFilePointer(file,120,NULL,FILE_BEGIN)!=120) return 2;
    for (unsigned i=0;i<10;i++)
        if (!ReadFile(file,&value,1,&n,NULL) || n!=1 || value!=120+i) return 3;
    return 0;
}

/* Exercise both small reads from a shared snapshot and a short read at
 * EOF. The synchronous gate must still consult the provider on writes. */
static void file_io(void)
{
    static BYTE data[8192] __attribute__((aligned(4096)));
    HANDLE file=CreateFileA("sound.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    DWORD n=0;
    if (file==INVALID_HANDLE_VALUE) ExitProcess(39);
    for (unsigned i=0;i<1024;i++) {
        if (!ReadFile(file,data+4095,4,&n,NULL) || n!=4 ||
            data[4095]!=i*4%251 || data[4098]!=(i*4+3)%251) ExitProcess(40);
    }
    HANDLE thread=CreateThread(NULL,0,share_file,file,0,NULL);
    DWORD code;
    if (!thread || WaitForSingleObject(thread,20000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || code || !CloseHandle(thread)) ExitProcess(45);
    if (SetFilePointer(file,0,NULL,FILE_CURRENT)!=130 ||
        !ReadFile(file,data,1,&n,NULL) || n!=1 || data[0]!=130) ExitProcess(46);
    struct { OVERLAPPED io; DWORD guard; } request={{.Offset=4097},0x12345678};
    if (!ReadFile(file,data,3,&n,&request.io) || n!=3 || data[0]!=4097%251 || data[2]!=4099%251 ||
        request.io.Internal || request.io.InternalHigh!=3 || request.io.Offset!=4097 ||
        request.io.OffsetHigh || request.io.hEvent || request.guard!=0x12345678) ExitProcess(48);
    if (SetFilePointer(file,24999,NULL,FILE_BEGIN)!=24999 ||
        !ReadFile(file,data,4,&n,NULL) || n!=1 || data[0]!=24999%251 ||
        !ReadFile(file,data,4,&n,NULL) || n) ExitProcess(41);
    n=123;
    if (WriteFile(file,data,1,&n,NULL) || GetLastError()!=ERROR_ACCESS_DENIED || n) ExitProcess(43);
    /* Close with unread data in this thread's read window. */
    if (SetFilePointer(file,0,NULL,FILE_BEGIN) ||
        !ReadFile(file,data,1,&n,NULL) || n!=1 || data[0]) ExitProcess(47);
    if (!CloseHandle(file) || ReadFile(file,data,1,&n,NULL) ||
        GetLastError()!=ERROR_INVALID_HANDLE || n) ExitProcess(44);
}

/* The handle allows other writers. Only a WinMM buffer can serve the next
 * short read locally. Keep the kernel file pointer and MMIO position distinct. */
static void disk_mmio(void)
{
    HANDLE file=CreateFileA("sound.bin",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                            NULL,OPEN_EXISTING,0,NULL);
    MMIOINFO info={.fccIOProc=FOURCC_DOS,.adwInfo={(DWORD)file}};
    static BYTE data[20000];
    if (file==INVALID_HANDLE_VALUE || SetFilePointer(file,7,NULL,FILE_BEGIN)!=7) ExitProcess(30);
    HMMIO mm=mmioOpenA(NULL,&info,MMIO_READ|MMIO_ALLOCBUF);
    if (!mm || mmioSeek(mm,0,FILE_CURRENT)!=7 || mmioRead(mm,(char *)data,256)!=256 ||
        data[0]!=7 || data[255]!=262%251 ||
        SetFilePointer(file,0,NULL,FILE_CURRENT)!=7+MMIO_DEFAULTBUFFER ||
        mmioSeek(mm,-12,FILE_CURRENT)!=251 || mmioRead(mm,(char *)data,256)!=256 ||
        data[0] || data[255]!=4 || mmioSeek(mm,0,FILE_CURRENT)!=507) ExitProcess(31);
    if (mmioRead(mm,(char *)data,sizeof(data))!=sizeof(data) ||
        SetFilePointer(file,0,NULL,FILE_CURRENT)!=507+sizeof(data)) ExitProcess(32);
    for (unsigned i=0;i<sizeof(data);++i)
        if (data[i]!=(i+507)%251) ExitProcess(33);
    if (mmioSeek(mm,10,FILE_END)!=24990 || mmioRead(mm,(char *)data,256)!=10 ||
        data[9]!=24999%251 || mmioRead(mm,(char *)data,1)!=0 || mmioSeek(mm,0,FILE_CURRENT)!=25000 ||
        mmioSeek(mm,0,FILE_BEGIN)!=0 || mmioRead(mm,(char *)data,4)!=4 ||
        data[2]!=2 || mmioClose(mm,MMIO_FHOPEN)) ExitProcess(34);
    char buffer[32];
    info.pchBuffer=buffer;
    info.cchBuffer=sizeof(buffer);
    if (SetFilePointer(file,0,NULL,FILE_BEGIN)!=0) ExitProcess(35);
    mm=mmioOpenW(NULL,&info,MMIO_READ);
    if (!mm || mmioRead(mm,(char *)data,31)!=31 || buffer[31]!=31 ||
        mmioRead(mm,(char *)data,4)!=4 || data[0]!=31 || data[3]!=34 || buffer[0]!=32 ||
        mmioSeek(mm,0,FILE_CURRENT)!=35 || mmioClose(mm,MMIO_FHOPEN)) ExitProcess(36);
    info.pchBuffer=NULL;
    info.cchBuffer=0;
    if (SetFilePointer(file,0,NULL,FILE_BEGIN)!=0) ExitProcess(37);
    mm=mmioOpenA(NULL,&info,MMIO_READ);
    if (!mm || mmioRead(mm,(char *)data,3)!=3 || SetFilePointer(file,0,NULL,FILE_CURRENT)!=3 ||
        mmioClose(mm,0)) ExitProcess(38);
}
void start(void)
{
    file_io();
    disk_mmio();
    timers();
    waveform();
    ExitProcess(42);
}
