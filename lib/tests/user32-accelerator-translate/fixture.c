#include <windows.h>

static HACCEL table, probe_table;
static HWND plain;
static DWORD forwarded;
static WORD command_seen;
static INT press;
static const WORD commands[]={101,0,102,0,103,0,104};
static const BYTE masks[]={0,FCONTROL,FCONTROL|FSHIFT,FSHIFT,FALT,FSHIFT|FALT,0};

static void require(BOOL ok,DWORD code) { if (!ok) ExitProcess(code); }
__declspec(dllimport) int __cdecl _cputs(const char *);
static LRESULT CALLBACK wndproc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message==WM_NCCREATE) return TRUE;
    if (message==WM_COMMAND) {
        require(hwnd==plain && HIWORD(wparam)==1 && !lparam && !command_seen,20);
        command_seen=LOWORD(wparam);
        ++forwarded;
        if (command_seen==104) {
            MSG message={.hwnd=hwnd,.message=WM_KEYDOWN,.wParam='K'};
            require(DestroyAcceleratorTable(table) &&
                    !TranslateAcceleratorW(hwnd,table,&message),21);
            require(DestroyWindow(hwnd),22);
        }
    }
    if (message==WM_DESTROY && hwnd==plain) {
        MSG message={.hwnd=hwnd,.message=WM_KEYDOWN,.wParam='K'};
        require(!TranslateAcceleratorW(hwnd,probe_table,&message),23);
    }
    /* Any sent menu initializer is unexpected on the non-menu profile. */
    require(message!=WM_INITMENU && message!=WM_INITMENUPOPUP && message!=WM_SYSCOMMAND,24);
    return 0;
}

static DWORD WINAPI foreign_thread(void *target)
{
    MSG message={.hwnd=target,.message=WM_KEYDOWN,.wParam='K'};
    return TranslateAcceleratorW(target,table,&message) ? 1 : 42;
}

static HWND window(const WCHAR *title,DWORD style,HMENU menu)
{
    return CreateWindowExW(0,L"Accelerator probe",title,style,16,18,200,130,
                           NULL,menu,GetModuleHandleW(NULL),NULL);
}

void WINAPI start(void)
{
    ACCEL entries[]={{FVIRTKEY,'K',101},{FVIRTKEY,'K',999},
                     {FVIRTKEY|FCONTROL|FSHIFT,'K',102},{FVIRTKEY|FALT,'K',103},
                     {FVIRTKEY,'U',104},{0,'K',105}};
    table=CreateAcceleratorTableW(entries,ARRAYSIZE(entries));
    probe_table=CreateAcceleratorTableW(entries,1);
    require(table && probe_table,1);
    MSG sample={.message=WM_KEYDOWN,.wParam='K'};
    require(!TranslateAcceleratorW(NULL,table,&sample) &&
            !TranslateAcceleratorW((HWND)(UINT_PTR)-17,table,&sample),2);
    const WCHAR *args=GetCommandLineW();
    if (*args=='@') {
        _cputs("child started\n");
        UINT_PTR target=0;
        for (int i=1;i<=8;++i) {
            const WCHAR digit=args[i];
            require((digit>='0' && digit<='9') || (digit>='a' && digit<='f'),15);
            target=target*16+(digit<='9' ? digit-'0' : digit-'a'+10);
        }
        sample.hwnd=(HWND)target;
        ExitProcess(TranslateAcceleratorW(sample.hwnd,table,&sample) ? 16 : 42);
    }
    if (*args!='!') ExitProcess(42);
    _cputs("setup started\n");

    const WNDCLASSW cls={.lpfnWndProc=wndproc,.hInstance=GetModuleHandleW(NULL),.lpszClassName=L"Accelerator probe"};
    require(RegisterClassW(&cls),3);
    const DWORD base=WS_POPUP | WS_CAPTION;
    plain=window(L"Accel plain",base|WS_VISIBLE,NULL);
    const HMENU menu=CreatePopupMenu();
    require(plain && menu && AppendMenuW(menu,MF_STRING|MF_DISABLED,101,L"Disabled target"),4);
    const HWND carry=window(L"Accel has menu",base|WS_VISIBLE,menu);
    const HWND system=window(L"Accel system menu",base|WS_VISIBLE|WS_SYSMENU,NULL);
    const HWND disabled=window(L"Accel disabled",base|WS_VISIBLE|WS_DISABLED,NULL);
    const HWND hidden=window(L"Accel hidden",base,NULL);
    const HWND stale=window(L"Accel disposable",base,NULL);
    require(carry && system && disabled && hidden && stale && DestroyWindow(stale),5);
    require(!TranslateAcceleratorW(carry,table,&sample) &&
            !TranslateAcceleratorW(system,table,&sample) &&
            !TranslateAcceleratorW(disabled,table,&sample) &&
            !TranslateAcceleratorW(hidden,table,&sample) &&
            !TranslateAcceleratorW(stale,table,&sample) && !forwarded,6);
    sample.message=WM_CHAR;
    require(!TranslateAcceleratorW(plain,table,&sample),7);
    sample.message=WM_KEYDOWN;
    sample.wParam=(1ull<<32)|'K';
    require(!TranslateAcceleratorW(plain,table,&sample) && !TranslateAcceleratorW(plain,table,NULL),8);

    _cputs("setup windows complete\n");
    HANDLE peer=CreateThread(NULL,0,foreign_thread,plain,0,NULL);
    DWORD code;
    require(peer && WaitForSingleObject(peer,INFINITE)==WAIT_OBJECT_0 &&
            GetExitCodeThread(peer,&code) && code==42 && CloseHandle(peer),9);

    _cputs("setup thread complete\n");
    WCHAR child_args[10]={L'@'};
    for (int i=8;i>=1;--i) child_args[i]=L"0123456789abcdef"[((UINT_PTR)plain>>(8-i)*4)&15];
    STARTUPINFOW si={sizeof(si)};
    PROCESS_INFORMATION pi;
    require(CreateProcessW(L"C:\\user32-accelerator-translate.exe",child_args,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi),17);
    require(WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0 &&
            GetExitCodeProcess(pi.hProcess,&code) && code==42 &&
            CloseHandle(pi.hProcess) && CloseHandle(pi.hThread),18);

    _cputs("accelerator ready\n");
    MSG message;
    while (GetMessageW(&message,NULL,0,0)>0) {
        if (message.wParam!='K' && message.wParam!='U') continue;
        if (message.message==WM_KEYUP || message.message==WM_SYSKEYUP) {
            require(!TranslateAcceleratorW(plain,table,&message),10);
            continue;
        }
        if (message.message!=WM_KEYDOWN && message.message!=WM_SYSKEYDOWN) continue;
        require(message.hwnd==plain && press<ARRAYSIZE(commands) &&
                message.wParam==(press==ARRAYSIZE(commands)-1 ? 'U' : 'K'),11);
        BYTE modifiers=0;
        if (GetKeyState(VK_CONTROL)&0x8000) modifiers|=FCONTROL;
        if (GetKeyState(VK_SHIFT)&0x8000) modifiers|=FSHIFT;
        if (GetKeyState(VK_MENU)&0x8000) modifiers|=FALT;
        require(modifiers==masks[press] && message.message==((modifiers&FALT) ? WM_SYSKEYDOWN : WM_KEYDOWN),
                30+press);
        /* This actual queued hardware message must not bypass a disabled
         * menu item even while another valid target can accept the shortcut. */
        require(!TranslateAcceleratorW(carry,table,&message),12);
        const INT result=TranslateAcceleratorW(plain,table,&message);
        require(result==(commands[press]!=0) && command_seen==commands[press],40+press);
        command_seen=0;
        if (++press==ARRAYSIZE(commands)) {
            sample.wParam='K';
            require(forwarded==4 && !TranslateAcceleratorW(plain,probe_table,&sample) &&
                    DestroyAcceleratorTable(probe_table),13);
            _cputs("accelerator complete\n");
            ExitProcess(42);
        }
    }
    ExitProcess(14);
}
