#include <windows.h>
#include <limits.h>

static ACCEL limits[32767];
static void require(BOOL ok,DWORD exit) { if (!ok) ExitProcess(exit); }

static HACCEL test_table(void)
{
    ACCEL input[]={{FVIRTKEY | FCONTROL | 0x80,0x4b,725},
                   {FVIRTKEY | FCONTROL,0x4b,726},
                   {0,0x6f22,0xffff}};
    const HACCEL table=CreateAcceleratorTableW(input,3);
    require(table!=NULL,3);
    input[0].key=0x4a;
    input[1].cmd=999;
    ACCEL copy[]={{0xff,1,2},{0xff,3,4},{0xff,5,6},{0xff,7,8}};
    ((BYTE *)copy)[1]=0x5e; /* ABI padding is not an output field. */
    require(CopyAcceleratorTableW(table,NULL,0)==3 &&
            CopyAcceleratorTableW(table,NULL,-1)==3,4);
    require(!CopyAcceleratorTableW(table,copy,-1) &&
            !CopyAcceleratorTableW(table,copy,0) && copy[0].fVirt==0xff,5);
    require(CopyAcceleratorTableW(table,copy,1)==1 && copy[0].fVirt==(FVIRTKEY | FCONTROL) &&
            copy[0].key==0x4b && copy[0].cmd==725 && ((BYTE *)copy)[1]==0x5e &&
            copy[1].fVirt==0xff && copy[1].key==3 && copy[1].cmd==4,6);
    require(CopyAcceleratorTableW(table,copy,INT_MAX)==3 && copy[1].key==0x4b &&
            copy[1].cmd==726 && copy[2].fVirt==0 && copy[2].key==0x6f22 &&
            copy[2].cmd==0xffff && copy[3].cmd==8,7);
    return table;
}

static DWORD WINAPI peer(void *param)
{
    HACCEL table=param;
    for (int i=0;i<64;++i) {
        ACCEL out;
        if (CopyAcceleratorTableW(table,&out,1)!=1 || out.cmd!=725) return 81;
        const HACCEL temporary=test_table();
        if (temporary==table || !DestroyAcceleratorTable(temporary)) return 82;
    }
    return 42;
}

static const WCHAR hex_digits[]=L"0123456789abcdef";
static UINT_PTR parse_handle(const WCHAR *text)
{
    UINT_PTR handle=0;
    for (int i=0;i<16;++i) {
        int digit=0;
        while (digit<16 && text[i]!=hex_digits[digit]) ++digit;
        require(digit<16,20);
        handle=handle*16+digit;
    }
    return handle;
}

void WINAPI start(void)
{
    const WCHAR *command=GetCommandLineW();
    if (*command=='@') {
        /* Same serial sequence in a distinct live process, populated before
         * looking up the parent's cookie. Neither read nor destroy may alias. */
        HACCEL owned=test_table(), foreign=(HACCEL)parse_handle(command+1);
        ACCEL copy={0xff,0x10,0x20};
        require(owned!=foreign && !CopyAcceleratorTableW(foreign,&copy,1) &&
                copy.fVirt==0xff && !DestroyAcceleratorTable(foreign) &&
                CopyAcceleratorTableW(owned,NULL,0)==3 && DestroyAcceleratorTable(owned),21);
        ExitProcess(42);
    }

    ACCEL input={FVIRTKEY,0x4b,19};
    SetLastError(0x1200);
    require(!CreateAcceleratorTableW(&input,0) && GetLastError()==ERROR_INVALID_PARAMETER &&
            !CreateAcceleratorTableW(&input,-1) && !CreateAcceleratorTableW(&input,32768) &&
            !CreateAcceleratorTableW(NULL,1),1);

    const HACCEL root=test_table();
    const HMENU menu=CreatePopupMenu();
    require(menu && !CopyAcceleratorTableW((HACCEL)menu,NULL,0) && !DestroyAcceleratorTable((HACCEL)menu) &&
            !CopyAcceleratorTableW(NULL,NULL,0) && !DestroyAcceleratorTable(NULL) && DestroyMenu(menu),8);

    if (*command=='!') {
        const HWND desktop=GetDesktopWindow();
        require(desktop && !CopyAcceleratorTableW((HACCEL)desktop,NULL,0) &&
                !DestroyAcceleratorTable((HACCEL)desktop),9);
        STARTUPINFOW si={sizeof(si)};
        PROCESS_INFORMATION pi;
        WCHAR arguments[18]={L'@'};
        UINT_PTR value=(UINT_PTR)root;
        for (int i=16;i>=1;--i,value>>=4) arguments[i]=hex_digits[value&15];
        require(CreateProcessW(L"C:\\user32-accelerators.exe",arguments,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi),10);
        const HANDLE thread=CreateThread(NULL,0,peer,root,0,NULL);
        require(thread!=NULL,11);
        for (int i=0;i<64;++i) {
            HACCEL current=test_table();
            require(current!=root && DestroyAcceleratorTable(current),12);
        }
        DWORD exit;
        require(WaitForSingleObject(thread,INFINITE)==WAIT_OBJECT_0 &&
                GetExitCodeThread(thread,&exit) && exit==42 && CloseHandle(thread),13);
        require(WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0 &&
                GetExitCodeProcess(pi.hProcess,&exit) && exit==42 &&
                CloseHandle(pi.hProcess) && CloseHandle(pi.hThread),14);
    }

    require(DestroyAcceleratorTable(root),15);
    const HACCEL replacement=test_table();
    require(replacement!=root && !DestroyAcceleratorTable(root) && !CopyAcceleratorTableW(root,NULL,0) &&
            DestroyAcceleratorTable(replacement),16);
    limits[32766]=input;
    HACCEL biggest=CreateAcceleratorTableW(limits,32767);
    require(biggest && CopyAcceleratorTableW(biggest,NULL,0)==32767,17);
    limits[32766].cmd=0;
    require(CopyAcceleratorTableW(biggest,limits,32767)==32767 && limits[32766].cmd==19 &&
            DestroyAcceleratorTable(biggest),18);
    ExitProcess(42);
}
