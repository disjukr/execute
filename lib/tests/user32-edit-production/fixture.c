#include <windows.h>

#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

static UINT changed, focused;
static WCHAR long_text[64001], copy[64001];
static HWND numeric_child;
static BOOL saw_text;

static LRESULT CALLBACK owner_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (hwnd==numeric_child && message==WM_GETTEXT) {
        CHECK(wp==47 && lp,90);
        WCHAR *text=(WCHAR *)lp;
        text[0]=L'7'; text[1]=0;
        return 1;
    }
    if (hwnd==numeric_child && message==WM_SETTEXT) {
        const WCHAR *text=(const WCHAR *)lp;
        saw_text=text && text[0]==L'-' && text[1]==L'9' && !text[2];
        return FALSE;
    }
    if (message==WM_COMMAND && LOWORD(wp)==73) {
        if (HIWORD(wp)==EN_CHANGE) ++changed;
        if (HIWORD(wp)==EN_SETFOCUS) ++focused;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}

static void dialog_integers(HWND frame,LPCWSTR class_name)
{
    /* Observed on native Windows with a Unicode Edit and a custom child.
     * A decimal prefix can be returned even if conversion was incomplete. */
    static const struct { const WCHAR *text; BOOL sign; UINT value; BOOL ok; } cases[]={
        {L"",TRUE,0,FALSE}, {L"0",TRUE,0,TRUE}, {L"  -42",TRUE,(UINT)-42,TRUE},
        {L"-1",FALSE,0,FALSE}, {L"+1",TRUE,0,FALSE}, {L"\t2",TRUE,0,FALSE},
        {L"42!",FALSE,42,FALSE}, {L"42 ",TRUE,42,FALSE}, {L"0019",FALSE,19,TRUE},
        {L"4294967295",FALSE,0xffffffffu,TRUE}, {L"4294967296",FALSE,0,FALSE},
        {L"2147483647",TRUE,0x7fffffff,TRUE}, {L"2147483648",TRUE,0,FALSE},
        {L"-2147483648",TRUE,0x80000000u,FALSE}, {L"-2147483649",TRUE,0,FALSE},
        {L"\x2212\xff14\xff12",TRUE,(UINT)-42,TRUE}, {L"\x661\x662\x663",FALSE,123,TRUE},
        {L"00000000000000000000000000000000000000000000123",TRUE,12,TRUE},
    };
    HWND edit=CreateWindowExW(0,L"Edit",L"",WS_CHILD,0,0,100,20,frame,(HMENU)75,NULL,NULL);
    CHECK(edit,61);
    for (UINT i=0;i<ARRAYSIZE(cases);i++) {
        BOOL ok=77;
        CHECK(SetWindowTextW(edit,cases[i].text),62);
        CHECK(GetDlgItemInt(frame,75,&ok,cases[i].sign)==cases[i].value && ok==cases[i].ok,63+i);
    }
    BOOL ok=TRUE;
    CHECK(SetDlgItemInt(frame,75,0xffffffffu,FALSE) && GetDlgItemInt(frame,75,NULL,FALSE)==0xffffffffu,81);
    CHECK(SetDlgItemInt(frame,75,(UINT)-73,TRUE) && GetDlgItemInt(frame,75,&ok,TRUE)==(UINT)-73 && ok,82);
    WCHAR text[12];
    CHECK(SetDlgItemInt(frame,75,0x80000000u,TRUE) && GetWindowTextW(edit,text,12)==2 &&
        text[0]==L'-' && text[1]==L'0' && !text[2],83);
    CHECK(DestroyWindow(edit),84);
    CHECK(!GetDlgItemInt(frame,75,&ok,FALSE) && !ok && GetLastError()==ERROR_CONTROL_ID_NOT_FOUND,85);
    CHECK(!SetDlgItemInt(frame,75,1,TRUE) && GetLastError()==ERROR_CONTROL_ID_NOT_FOUND,86);
    numeric_child=CreateWindowExW(0,class_name,NULL,WS_CHILD,0,0,50,20,frame,(HMENU)76,NULL,NULL);
    CHECK(numeric_child && GetDlgItemInt(frame,76,&ok,TRUE)==7 && ok,87);
    CHECK(SetDlgItemInt(frame,76,(UINT)-9,TRUE) && saw_text && DestroyWindow(numeric_child),88);
    numeric_child=NULL;
}

void WINAPI start(void)
{
    WNDCLASSW cls={.lpfnWndProc=owner_proc,.lpszClassName=L"Ordinary Edit probe"};
    CHECK(RegisterClassW(&cls),10);
    HWND frame=CreateWindowExW(0,cls.lpszClassName,L"Edit probe",WS_POPUP|WS_VISIBLE,
        12,14,420,240,NULL,NULL,NULL,NULL);
    CHECK(frame,11);
    dialog_integers(frame,cls.lpszClassName);
    MSG posted;
    CHECK(PostMessageW(frame,WM_APP+1,73,9) && WaitMessage() &&
        PeekMessageW(&posted,frame,WM_APP+1,WM_APP+1,PM_REMOVE) &&
        posted.wParam==73 && posted.lParam==9,56);
    WNDCLASSW edit,button;
    CHECK(GetClassInfoW(GetModuleHandleW(NULL),L"EDIT",&edit) && edit.lpfnWndProc &&
        (edit.style&CS_GLOBALCLASS) && edit.cbWndExtra==(sizeof(void *)==4 ? 6 : 8),51);
    CHECK(GetClassInfoW(NULL,L"Button",&button) && button.lpfnWndProc &&
        button.lpfnWndProc!=edit.lpfnWndProc,52);
    HWND check=CreateWindowExW(0,L"Button",L"check",WS_CHILD|BS_CHECKBOX,
        0,0,50,18,frame,(HMENU)70,NULL,NULL);
    CHECK(check && SendMessageW(check,WM_GETDLGCODE,0,0)==DLGC_BUTTON,53);
    SendMessageW(check,BM_SETCHECK,BST_CHECKED,0);
    CHECK(SendMessageW(check,BM_GETCHECK,0,0)==BST_CHECKED && DestroyWindow(check),54);
    HWND label=CreateWindowExW(0,L"Static",L"name",WS_CHILD|SS_LEFT,
        0,0,50,18,frame,(HMENU)71,NULL,NULL);
    CHECK(label && SendMessageW(label,WM_GETDLGCODE,0,0)==DLGC_STATIC && DestroyWindow(label),55);
    HWND upper=CreateWindowExW(0,L"Edit",L"",WS_CHILD|ES_UPPERCASE,
        0,0,50,18,frame,(HMENU)72,NULL,NULL);
    CHECK(upper,43);
    SendMessageW(upper,WM_CHAR,L'a',0);
    CHECK(GetWindowTextW(upper,copy,2)==1 && copy[0]==L'A' && DestroyWindow(upper),44);
    HWND editor=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",NULL,
        WS_CHILD|WS_BORDER|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL,
        3,4,360,140,frame,(HMENU)73,NULL,NULL);
    CHECK(editor && GetParent(editor)==frame,12);
    RECT bounds;
    CHECK(MoveWindow(editor,8,9,380,160,TRUE) && GetWindowRect(editor,&bounds) &&
        bounds.left==20 && bounds.top==23 && bounds.right-bounds.left==380 && bounds.bottom-bounds.top==160,31);
    WCHAR class_name[8];
    CHECK(GetClassNameW(editor,class_name,8)==4 && class_name[0]==L'E',13);
    for (UINT i=0;i<64000;++i) long_text[i]=L'x';
    CHECK(SetWindowTextW(editor,long_text),14);
    CHECK(GetWindowTextLengthW(editor)==64000 && GetWindowTextW(editor,copy,64001)==64000,15);
    CHECK(copy[63999]==L'x' && !copy[64000],16);

    /* A multiline editor can give its current buffer to the application.
     * Replace it with a resized local block as file editors do on open. */
    HLOCAL buffer=(HLOCAL)SendMessageW(editor,EM_GETHANDLE,0,0);
    CHECK(buffer && LocalSize(buffer)>=64001*sizeof(WCHAR),32);
    WCHAR *text=LocalLock(buffer);
    CHECK(text && text[63999]==L'x' && !text[64000],33);
    CHECK(!LocalUnlock(buffer),34);
    buffer=LocalReAlloc(buffer,4*sizeof(WCHAR),LMEM_MOVEABLE);
    CHECK(buffer && (text=LocalLock(buffer)),35);
    text[0]=0xd55c; text[1]=L'\n'; text[2]=L'B'; text[3]=0;
    LocalUnlock(buffer);
    SendMessageW(editor,EM_SETHANDLE,(WPARAM)buffer,0);
    CHECK(GetWindowTextW(editor,copy,16)==3 && copy[0]==0xd55c && copy[2]==L'B',36);
    CHECK(!SendMessageW(editor,EM_GETMODIFY,0,0) && !SendMessageW(editor,EM_GETSEL,0,0),37);
    SendMessageW(editor,EM_SETSEL,3,3);
    SendMessageW(editor,EM_REPLACESEL,TRUE,(LPARAM)L" longer");
    CHECK((HLOCAL)SendMessageW(editor,EM_GETHANDLE,0,0)==buffer,38);
    text=LocalLock(buffer);
    CHECK(text && text[3]==L' ' && text[9]==L'r' && !text[10],39);
    LocalUnlock(buffer);
    HLOCAL empty=LocalAlloc(LMEM_MOVEABLE|LMEM_ZEROINIT,32);
    CHECK(empty && !LocalFree(buffer),40);
    SendMessageW(editor,EM_SETHANDLE,(WPARAM)empty,0);
    CHECK(!GetWindowTextLengthW(editor) && !SendMessageW(editor,EM_CANUNDO,0,0),41);

    CHECK(SetWindowTextW(editor,L"alpha\r\n\x03b2" L"eta"),17);
    CHECK(SendMessageW(editor,EM_GETLINECOUNT,0,0)==2 && SendMessageW(editor,EM_LINEINDEX,1,0)==7,18);
    WCHAR line[16]={16};
    CHECK(SendMessageW(editor,EM_GETLINE,1,(LPARAM)line)==4 && line[0]==0x03b2,19);
    SendMessageW(editor,EM_SETSEL,0,5);
    SendMessageW(editor,WM_COPY,0,0);
    /* Password controls expose their text to the owner, but both copy and
     * cut must leave the previous clipboard ("alpha") untouched. */
    HWND secret=CreateWindowExW(0,L"Edit",L"Wi42",WS_CHILD|WS_VISIBLE|ES_PASSWORD|ES_NOHIDESEL,
        8,180,130,24,frame,(HMENU)74,NULL,NULL);
    CHECK(secret && SendMessageW(secret,EM_GETPASSWORDCHAR,0,0)==L'*',57);
    CHECK(SendMessageW(secret,EM_SETPASSWORDCHAR,0,0) && !(GetWindowLongW(secret,GWL_STYLE)&ES_PASSWORD) &&
        !SendMessageW(secret,EM_GETPASSWORDCHAR,0,0),58);
    CHECK(SendMessageW(secret,EM_SETPASSWORDCHAR,L'#',0) && (GetWindowLongW(secret,GWL_STYLE)&ES_PASSWORD) &&
        SendMessageW(secret,EM_GETPASSWORDCHAR,0,0)==L'#',59);
    SendMessageW(secret,EM_SETSEL,1,3);
    SendMessageW(secret,WM_COPY,0,0);
    SendMessageW(secret,WM_CUT,0,0);
    CHECK(GetWindowTextW(secret,copy,16)==4 && copy[0]==L'W' && copy[1]==L'i' &&
        copy[2]==L'4' && copy[3]==L'2',60);
    HWND reference=CreateWindowExW(0,L"Edit",L"####",WS_CHILD|WS_VISIBLE|ES_NOHIDESEL,
        150,180,131,24,frame,(HMENU)75,NULL,NULL);
    CHECK(reference,61);
    SendMessageW(reference,EM_SETSEL,1,3);
    SendMessageW(editor,EM_SETSEL,(WPARAM)-1,0);
    SendMessageW(editor,EM_SETSEL,11,11);
    SendMessageW(editor,WM_PASTE,0,0);
    CHECK(GetWindowTextW(editor,copy,32)==16 && copy[11]==L'a' && copy[15]==L'a' &&
        SendMessageW(editor,EM_CANUNDO,0,0),20);
    CHECK(SendMessageW(editor,EM_UNDO,0,0) && GetWindowTextLengthW(editor)==11,21);
    CHECK(SendMessageW(editor,EM_SETREADONLY,TRUE,0),22);
    SendMessageW(editor,WM_CHAR,L'Z',0);
    CHECK(GetWindowTextLengthW(editor)==11,23);
    CHECK(SendMessageW(editor,EM_SETREADONLY,FALSE,0),24);
    CHECK(SetWindowTextW(editor,L"Ready\r\n"),25);
    SendMessageW(editor,EM_SETSEL,7,7);
    SetFocus(editor);
    CHECK(GetFocus()==editor && focused==1,26);
    MSG message;
    while (GetMessageW(&message,NULL,0,0)>0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
        if (message.message!=WM_CHAR || message.wParam!=L'x') continue;
        CHECK(GetWindowTextW(editor,copy,6401)==12 &&
            copy[7]==L'h' && copy[8]==0xe9 && copy[9]==L'\r' && copy[10]==L'\n' && copy[11]==L'x',27);
        CHECK(changed>=6 && SendMessageW(editor,EM_GETLINECOUNT,0,0)==3,28);
        CHECK(DestroyWindow(frame),29);
        ExitProcess(42);
    }
    ExitProcess(30);
}
