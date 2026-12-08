#include <windows.h>
#include <stdint.h>
#include "process-services.h"

unsigned GuiRequest(HWND hwnd,unsigned op,unsigned arg,unsigned *reply);
#define CONTROL_ID 183
static WCHAR text[64];
static unsigned gets,sets,probes,custom;
static HWND reenter_parent;
static const LRESULT wide_result=(LRESULT)UINT64_C(0x876543219a00bcde);

static LRESULT CALLBACK parent_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

LRESULT CALLBACK DlgTextProbeProc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message==WM_GETTEXTLENGTH) {
        ++probes;
        if (reenter_parent) {
            WCHAR text[]={L'X',L'X',L'X',L'X',L'Z'};
            if (wparam!=UINT64_C(0x11223344aabbccdd) || lparam!=(LPARAM)UINT64_C(0xaa00dd0055667788) ||
                SendDlgItemMessageW(reenter_parent,CONTROL_ID,WM_GETTEXT,4,(LPARAM)text)!=3 ||
                text[0]!=0xd83e || text[1]!=0xdd8a || text[2]!=L'한' || text[3] || text[4]!=L'Z')
                ExitProcess(50);
            return wide_result;
        }
        return 0; /* Convenience getter must not consult this probe. */
    }
    if (message==WM_APP+1) {
        ++custom;
        return 123;
    }
    if (message==WM_GETTEXT) {
        ++gets;
        if (!wparam || !lparam) return 0;
        WCHAR *out=(WCHAR *)lparam;
        unsigned i=0;
        while (i<ARRAYSIZE(text) && i+1<wparam && text[i]) {
            out[i]=text[i];
            ++i;
        }
        out[i]=0;
        return i;
    }
    if (message==WM_SETTEXT) {
        ++sets;
        const WCHAR *in=(const WCHAR *)lparam;
        if (in && in[0]==L'!') return 0;
        unsigned i=0;
        if (in) for (;i+1<ARRAYSIZE(text) && in[i];++i) text[i]=in[i];
        text[i]=0;
        return 7; /* SetDlgItemTextW returns the actual message's BOOL. */
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

static HWND child(HWND parent,ATOM atom,INT id)
{
    unsigned reply[4];
    if (!GuiRequest(parent,GUI_CREATE_CHILD,atom|((unsigned)id<<16),reply)) return NULL;
    return (HWND)(UINT_PTR)reply[0];
}

static HWND next_hwnd(const WCHAR **args)
{
    UINT_PTR value=0;
    while (**args==L' ') ++*args;
    for (;;) {
        WCHAR ch=**args;
        if (ch>=L'0' && ch<=L'9') ch-=L'0';
        else if (ch>=L'a' && ch<=L'f') ch-=L'a'-10;
        else break;
        value=value*16+ch;
        ++*args;
    }
    return (HWND)value;
}

static void check_inaccessible(const WCHAR *args)
{
    HWND scopes[2];
    scopes[0]=next_hwnd(&args);
    scopes[1]=next_hwnd(&args);
    const DWORD errors[]={ERROR_CALL_NOT_IMPLEMENTED,ERROR_ACCESS_DENIED};
    for (unsigned i=0;i<ARRAYSIZE(scopes);++i) {
        WCHAR out[]={L'X',L'Y',0};
        if (!GetDlgItem(scopes[i],CONTROL_ID)) ExitProcess(10+i);
        if (GetDlgItemTextW(scopes[i],CONTROL_ID,out,3) || out[0] || out[1]!=L'Y' ||
            GetLastError()!=errors[i]) ExitProcess(12+i);
        if (SetDlgItemTextW(scopes[i],CONTROL_ID,L"wrong process") ||
            GetLastError()!=errors[i]) ExitProcess(14+i);
        out[0]=L'X';
        if (SendDlgItemMessageW(scopes[i],CONTROL_ID,WM_GETTEXT,3,(LPARAM)out) ||
            out[0]!=L'X' || out[1]!=L'Y' || GetLastError()!=errors[i])
            ExitProcess(17+i);
    }
    if (gets || sets || probes || custom) ExitProcess(16);
}

static void check_raw_messages(LPCWSTR name,ATOM unicode,ATOM ansi)
{
    const HWND dialog=CreateWindowExW(0,name,name,WS_POPUP,0,0,64,32,NULL,NULL,NULL,NULL);
    const HWND control=child(dialog,unicode,CONTROL_ID),ansi_control=child(dialog,ansi,CONTROL_ID+1);
    if (!dialog || !control || !ansi_control) ExitProcess(51);
    const unsigned before_gets=gets,before_sets=sets,before_probes=probes;
    const WCHAR input[]={0xd83e,0xdd8a,L'한',0};
    if (SendDlgItemMessageW(dialog,CONTROL_ID,WM_SETTEXT,0,(LPARAM)input)!=7 ||
        gets!=before_gets || sets!=before_sets+1 || probes!=before_probes)
        ExitProcess(52);
    WCHAR out[]={L'X',L'Y',L'X',L'W',L'Z'};
    if (SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXT,4,(LPARAM)out)!=3 ||
        out[0]!=0xd83e || out[1]!=0xdd8a || out[2]!=L'한' || out[3] ||
        out[4]!=L'Z' || gets!=before_gets+1 || probes!=before_probes)
        ExitProcess(53);
    reenter_parent=dialog;
    if (SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXTLENGTH,UINT64_C(0x11223344aabbccdd),
                            (LPARAM)UINT64_C(0xaa00dd0055667788))!=wide_result ||
        gets!=before_gets+2 || probes!=before_probes+1)
        ExitProcess(54);
    reenter_parent=NULL;

    /* The raw send need not initialize any byte or hide zero capacity from
     * the chosen WndProc. The convenience wrapper retains its usual guards. */
    out[0]=L'X'; out[1]=L'Y';
    if (SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXT,0,(LPARAM)out) ||
        SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXT,4,0) ||
        out[0]!=L'X' || out[1]!=L'Y' || gets!=before_gets+4)
        ExitProcess(55);

    if (SendDlgItemMessageW(dialog,CONTROL_ID,WM_APP+1,0,0) || custom ||
        GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED)
        ExitProcess(56);
    if (SendDlgItemMessageW(dialog,CONTROL_ID+1,WM_GETTEXT,4,(LPARAM)out) ||
        out[0]!=L'X' || out[1]!=L'Y' || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        SendDlgItemMessageW(dialog,CONTROL_ID+2,WM_GETTEXT,4,(LPARAM)out) || out[0]!=L'X' ||
        gets!=before_gets+4)
        ExitProcess(57);
    if (!GuiRequest(control,GUI_RELEASE_WINDOW,0,NULL) ||
        SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXT,4,(LPARAM)out) || out[0]!=L'X' ||
        gets!=before_gets+4 || !DestroyWindow(dialog) ||
        SendDlgItemMessageW(dialog,CONTROL_ID,WM_GETTEXT,4,(LPARAM)out) ||
        out[0]!=L'X' || gets!=before_gets+4)
        ExitProcess(58);
}

void WINAPI start(void)
{
    const WCHAR *args=GetCommandLineW();
    if (*args==L'X') {
        check_inaccessible(args+1);
        ExitProcess(42);
    }
    static const WCHAR parent_name[]=L"DlgText Parent";
    const WNDCLASSW parent_class={.lpfnWndProc=parent_proc,.lpszClassName=parent_name};
    const WNDCLASSW control_class={.lpfnWndProc=DlgTextProbeProc,.lpszClassName=L"DlgText Unicode"};
    const WNDCLASSA ansi_class={.lpfnWndProc=DlgTextProbeProc,.lpszClassName="DlgText ANSI"};
    const ATOM parent_atom=RegisterClassW(&parent_class);
    const ATOM control_atom=RegisterClassW(&control_class),ansi_atom=RegisterClassA(&ansi_class);
    HWND parent=CreateWindowExW(0,parent_name,parent_name,WS_POPUP,0,0,64,32,NULL,NULL,NULL,NULL);
    if (!parent_atom || !control_atom || !ansi_atom || !parent) ExitProcess(20);
    HWND control=child(parent,control_atom,CONTROL_ID),other=child(parent,control_atom,CONTROL_ID+1);
    HWND ansi=child(parent,ansi_atom,CONTROL_ID+2);
    if (!control || !other || !ansi || GetDlgItem(parent,CONTROL_ID)!=control ||
        !IsWindowUnicode(control) || IsWindowUnicode(ansi)) ExitProcess(21);
    if (!DefWindowProcW(control,WM_SETTEXT,0,(LPARAM)L"stored decoy")) ExitProcess(22);
    WCHAR cached[32];
    if (InternalGetWindowText(control,cached,ARRAYSIZE(cached))!=12 || cached[0]!=L's') ExitProcess(23);

    if (SetDlgItemTextW(parent,CONTROL_ID,L"한é글")!=7 || sets!=1) ExitProcess(24);
    WCHAR small[]={L'X',L'Y',L'Z'};
    if (GetDlgItemTextW(parent,CONTROL_ID,small,2)!=1 || small[0]!=L'한' ||
        small[1] || small[2]!=L'Z' || gets!=1 || probes) ExitProcess(25);
    WCHAR out[8];
    if (GetDlgItemTextW(parent,CONTROL_ID,out,ARRAYSIZE(out))!=3 ||
        out[0]!=L'한' || out[1]!=L'é' || out[2]!=L'글' || out[3] || gets!=2 || probes) ExitProcess(26);
    if (SetDlgItemTextW(parent,CONTROL_ID,L"!refused") || sets!=2 ||
        GetDlgItemTextW(parent,CONTROL_ID,out,ARRAYSIZE(out))!=3 || out[0]!=L'한' || gets!=3) ExitProcess(27);
    if (InternalGetWindowText(control,cached,ARRAYSIZE(cached))!=12 || cached[0]!=L's') ExitProcess(28);

    out[0]=L'X';
    if (GetDlgItemTextW(parent,CONTROL_ID,out,0) || out[0]!=L'X' ||
        GetDlgItemTextW(parent,CONTROL_ID,out,-1) || out[0]!=L'X' ||
        GetDlgItemTextW(parent,CONTROL_ID,NULL,4) || gets!=3 || probes) ExitProcess(29);
    out[0]=L'X';out[1]=L'Y';
    if (GetDlgItemTextW(parent,CONTROL_ID+3,out,8) || out[0] || out[1]!=L'Y' ||
        SetDlgItemTextW(parent,CONTROL_ID+3,L"missing") || gets!=3 || sets!=2) ExitProcess(30);
    out[0]=L'X';
    if (GetDlgItemTextW(parent,CONTROL_ID+2,out,8) || out[0] ||
        GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED || SetDlgItemTextW(parent,CONTROL_ID+2,L"ANSI") ||
        GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED || gets!=3 || sets!=2 || probes) ExitProcess(31);

    /* This server-owned control does not have a separate browser DC.
     * Release its live Wine HWND directly, then exercise stale lookup. */
    if (!GuiRequest(control,GUI_RELEASE_WINDOW,0,NULL) || GetDlgItem(parent,CONTROL_ID)) ExitProcess(32);
    out[0]=L'X';
    if (GetDlgItemTextW(parent,CONTROL_ID,out,8) || out[0] ||
        SetDlgItemTextW(parent,CONTROL_ID,L"stale child") || gets!=3 || sets!=2) ExitProcess(33);
    if (SetDlgItemTextW(parent,CONTROL_ID+1,NULL)!=7 || sets!=3) ExitProcess(34);
    out[0]=L'X';
    if (GetDlgItemTextW(parent,CONTROL_ID+1,out,8) || out[0] || gets!=4 || probes) ExitProcess(35);
    if (!DestroyWindow(parent)) ExitProcess(36);
    out[0]=L'X';
    if (GetDlgItemTextW(parent,CONTROL_ID,out,8) || out[0] ||
        SetDlgItemTextW(parent,CONTROL_ID,L"stale parent") || gets!=4 || sets!=3) ExitProcess(37);
    check_raw_messages(parent_name,control_atom,ansi_atom);
    ExitProcess(42);
}
