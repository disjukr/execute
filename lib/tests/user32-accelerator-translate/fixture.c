#include <windows.h>

static HACCEL table, probe_table;
static HWND plain,carry,system_frame;
static HMENU menu,popup;
static DWORD init_menu,init_popup,menu_commands;
static DWORD init_system,system_commands;
static WORD extra_command;
static BOOL allow_command;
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
    if (hwnd==system_frame && message==WM_INITMENU) {
        require(wparam && !lparam,57);
        ++init_system;
        return 0;
    }
    if (hwnd==system_frame && message==WM_SYSCOMMAND) {
        require(init_system==1 && wparam==SC_CLOSE && lparam==0x10000,58);
        ++system_commands;
        return 0;
    }
    if (hwnd==carry && message==WM_INITMENU) {
        require((HMENU)wparam==menu && !lparam && init_menu==init_popup,51);
        ++init_menu;
        return 0;
    }
    if (hwnd==carry && message==WM_INITMENUPOPUP) {
        require((HMENU)wparam==popup && lparam==1 && init_menu==init_popup+1,52);
        ++init_popup;
        require(EnableMenuItem(popup,101,allow_command ? MF_ENABLED : MF_GRAYED)!=-1,53);
        return 0;
    }
    if (message==WM_COMMAND && (hwnd==system_frame || (hwnd==carry && LOWORD(wparam)!=101))) {
        require(HIWORD(wparam)==1 && !lparam && !extra_command,59);
        extra_command=LOWORD(wparam);
        return 0;
    }
    if (hwnd==carry && message==WM_COMMAND) {
        require(allow_command && init_popup && init_menu==init_popup &&
                wparam==MAKEWPARAM(101,1) && !lparam,54);
        ++menu_commands;
        return 0;
    }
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
                     {FVIRTKEY,'U',104},{0,'K',105},{FVIRTKEY,'X',SC_CLOSE},
                     {FALT,'P',106}};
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
    menu=CreatePopupMenu();
    popup=CreatePopupMenu();
    require(plain && menu && popup && AppendMenuW(popup,MF_STRING,101,L"Target") &&
            AppendMenuW(menu,MF_STRING,110,L"Other") &&
            AppendMenuW(menu,MF_POPUP,(UINT_PTR)popup,L"File"),4);
    carry=window(L"Accel has menu",base|WS_VISIBLE|WS_SYSMENU,menu);
    system_frame=window(L"Accel system menu",base|WS_VISIBLE|WS_SYSMENU,NULL);
    const HWND disabled=window(L"Accel disabled",base|WS_VISIBLE|WS_DISABLED,NULL);
    const HWND hidden=window(L"Accel hidden",base,NULL);
    const HWND stale=window(L"Accel disposable",base,NULL);
    require(carry && system_frame && disabled && hidden && stale && DestroyWindow(stale),5);
    require(TranslateAcceleratorW(carry,table,&sample) && init_popup==1 && !menu_commands,55);
    allow_command=TRUE;
    require(TranslateAcceleratorW(carry,table,&sample) && init_popup==2 && menu_commands==1,56);
    allow_command=FALSE;
    require(TranslateAcceleratorW(carry,table,&sample) && init_popup==3 && menu_commands==1 &&
            TranslateAcceleratorW(system_frame,table,&sample) && extra_command==101 && !init_system &&
            !TranslateAcceleratorW(disabled,table,&sample) &&
            !TranslateAcceleratorW(hidden,table,&sample) &&
            !TranslateAcceleratorW(stale,table,&sample) && !forwarded,6);
    extra_command=0;
    sample.message=WM_CHAR;
    require(TranslateAcceleratorW(system_frame,table,&sample) && extra_command==105 &&
            !TranslateAcceleratorW(plain,probe_table,&sample),7);
    extra_command=0;
    sample.message=WM_SYSKEYDOWN;
    sample.wParam='P';
    sample.lParam=0x21000000;
    require(!TranslateAcceleratorW(system_frame,table,&sample),60);
    sample.lParam=0x20000000;
    require(TranslateAcceleratorW(system_frame,table,&sample) && extra_command==106,61);
    extra_command=0;
    sample.lParam=0;
    sample.message=WM_KEYDOWN;
    sample.wParam='X';
    require(TranslateAcceleratorW(system_frame,table,&sample) && system_commands==1,62);
    require(EnableMenuItem(GetSystemMenu(system_frame,FALSE),SC_CLOSE,MF_GRAYED)!=-1 &&
            TranslateAcceleratorW(system_frame,table,&sample) && init_system==2 && system_commands==1,63);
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
        require(TranslateAcceleratorW(carry,table,&message)==(commands[press]!=0) &&
                menu_commands==1 && extra_command==(commands[press]==101 ? 0 : commands[press]),12);
        extra_command=0;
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
