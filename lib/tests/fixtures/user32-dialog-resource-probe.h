static HWND resource_owner, resource_last_dialog;
static HFONT resource_control_font;
static UINT resource_initialized, resource_destroyed;
static UINT resource_button_state[2];
static BOOL (WINAPI *resource_end_dialog)(HWND, INT_PTR);
static const INT_PTR dialog_resource_result=0x1234567880001020LL;

static LRESULT CALLBACK resource_control_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg==WM_SETFONT) {
        resource_control_font=(HFONT)wp;
        return 0;
    }
    if (msg==WM_GETDLGCODE) return DLGC_BUTTON|DLGC_DEFPUSHBUTTON;
    if (msg==BM_SETCHECK || msg==BM_GETCHECK) {
        UINT *state=&resource_button_state[GetDlgCtrlID(hwnd)==206];
        if (msg==BM_GETCHECK) return *state;
        *state=wp;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void check_dialog_scaling(HWND hwnd, HWND control)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *map)(HWND,RECT *)=(void *)required(user,"MapDialogRect");
    typedef DIALOG_CONTROL_DPI_CHANGE_BEHAVIORS policy;
    policy (WINAPI *get)(HWND)=(void *)required(user,"GetDialogControlDpiChangeBehavior");
    BOOL (WINAPI *set)(HWND,policy,policy)=(void *)required(user,"SetDialogControlDpiChangeBehavior");
    RECT rect={5,7,38,12}, child;
    if (!map(hwnd,&rect) || !GetWindowRect(control,&child) ||
        child.right-child.left!=rect.right || child.bottom-child.top!=rect.bottom) ExitProcess(25001);
    POINT origin={child.left,child.top};
    if (!ScreenToClient(hwnd,&origin) || origin.x!=rect.left || origin.y!=rect.top) ExitProcess(25002);
    RECT signed_units={-4,-8,4,8};
    if (!map(hwnd,&signed_units) || signed_units.right<=0 || signed_units.bottom<=0 ||
        signed_units.left!=-signed_units.right || signed_units.top!=-signed_units.bottom ||
        map(control,&rect)) ExitProcess(25003);

    if (get(control)!=DCDC_DEFAULT ||
        !set(control,DCDC_DISABLE_FONT_UPDATE,DCDC_DISABLE_FONT_UPDATE|DCDC_DISABLE_RELAYOUT) ||
        get(control)!=DCDC_DISABLE_FONT_UPDATE ||
        !set(control,DCDC_DISABLE_RELAYOUT,DCDC_DISABLE_RELAYOUT) ||
        get(control)!=(DCDC_DISABLE_FONT_UPDATE|DCDC_DISABLE_RELAYOUT) ||
        !set(control,DCDC_DISABLE_FONT_UPDATE,DCDC_DEFAULT) || get(control)!=DCDC_DISABLE_RELAYOUT ||
        get(hwnd)!=DCDC_DEFAULT || !set(control,DCDC_DISABLE_RELAYOUT,DCDC_DEFAULT) ||
        get(control)!=DCDC_DEFAULT) ExitProcess(25004);
    SetLastError(0);
    if (set(NULL,DCDC_DISABLE_RELAYOUT,DCDC_DEFAULT) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(25005);
}

static INT_PTR CALLBACK resource_dialog_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg==WM_INITDIALOG) {
        HWND control=GetDlgItem(hwnd,205);
        resource_last_dialog=hwnd;
        resource_initialized++;
        if (!control || (HWND)wp!=control || !resource_control_font ||
            !GetWindowLongPtrW(hwnd,DWLP_DLGPROC) || IsWindowVisible(hwnd) ||
            IsWindowEnabled(resource_owner)!=(lp==1))
            ExitProcess(220);
        check_dialog_scaling(hwnd,control);
        if (SetWindowLongPtrW(hwnd,DWLP_USER,lp) || GetWindowLongPtrW(hwnd,DWLP_USER)!=lp)
            ExitProcess(221);
        if (lp==2 && !resource_end_dialog(hwnd,dialog_resource_result)) ExitProcess(222);
        if (lp==3 && !PostMessageW(hwnd,WM_APP+20,0,0)) ExitProcess(223);
        return TRUE;
    }
    if (msg==WM_APP+19) {
        SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,dialog_resource_result);
        return TRUE;
    }
    if (msg==WM_APP+20) {
        if (IsWindowEnabled(resource_owner) || !resource_end_dialog(hwnd,dialog_resource_result+1))
            ExitProcess(224);
        return TRUE;
    }
    if (msg==WM_NCDESTROY) resource_destroyed++;
    return FALSE;
}

static void check_dialog_resources(void)
{
    HMODULE user=GetModuleHandleW(L"user32.dll"), gdi=GetModuleHandleW(L"gdi32.dll"), exe=GetModuleHandleW(NULL);
    HWND (WINAPI *create)(HINSTANCE,LPCWSTR,HWND,DLGPROC,LPARAM)=(void *)required(user,"CreateDialogParamW");
    HWND (WINAPI *indirect)(HINSTANCE,LPCDLGTEMPLATEW,HWND,DLGPROC,LPARAM)=
        (void *)required(user,"CreateDialogIndirectParamW");
    INT_PTR (WINAPI *modal)(HINSTANCE,LPCWSTR,HWND,DLGPROC,LPARAM)=(void *)required(user,"DialogBoxParamW");
    resource_end_dialog=(void *)required(user,"EndDialog");
    HANDLE (WINAPI *add_font)(void *,DWORD,void *,DWORD *)=(void *)required(gdi,"AddFontMemResourceEx");
    BOOL (WINAPI *remove_font)(HANDLE)=(void *)required(gdi,"RemoveFontMemResourceEx");
    HRSRC resource=FindResourceW(exe,MAKEINTRESOURCEW(201),MAKEINTRESOURCEW(10));
    DWORD face_count=0;
    HANDLE font=resource ? add_font(LockResource(LoadResource(exe,resource)),SizeofResource(exe,resource),
        NULL,&face_count) : NULL;
    if (!font || face_count!=1) ExitProcess(225);
    WNDCLASSW cls={.lpfnWndProc=resource_control_proc,.lpszClassName=L"Execute Resource Control"};
    ATOM atom=RegisterClassW(&cls);
    resource_owner=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Modal owner",WS_POPUP,8,12,100,100,
        NULL,NULL,exe,NULL);
    if (!atom || !resource_owner || resource_end_dialog(resource_owner,0) ||
        create(exe,MAKEINTRESOURCEW(999),resource_owner,resource_dialog_proc,1))
        ExitProcess(226);
    HWND dialog=create(exe,MAKEINTRESOURCEW(203),resource_owner,resource_dialog_proc,1);
    WCHAR cls_name[16];
    if (!dialog || resource_initialized!=1) ExitProcess(227);
    if (!IsWindowVisible(dialog) || !IsWindowEnabled(resource_owner)) ExitProcess(231);
    if (GetClassNameW(dialog,cls_name,ARRAYSIZE(cls_name))!=6 || cls_name[0]!=L'#') ExitProcess(232);
    if (SendMessageW(dialog,DM_GETDEFID,0,0)!=MAKELRESULT(205,DC_HASDEFID)) ExitProcess(233);
    if (SendMessageW(dialog,WM_APP+19,0,0)!=dialog_resource_result) ExitProcess(234);
    if (!resource_end_dialog(dialog,3) || IsWindowVisible(dialog) || !IsWindow(dialog) ||
        !DestroyWindow(dialog) || resource_destroyed!=1)
        ExitProcess(228);
    if (modal(exe,L"ResourceModal",resource_owner,resource_dialog_proc,2)!=dialog_resource_result ||
        IsWindow(resource_last_dialog) || !IsWindowEnabled(resource_owner) || resource_destroyed!=2)
        ExitProcess(229);
    if (modal(exe,L"ResourceModal",resource_owner,resource_dialog_proc,3)!=dialog_resource_result+1 ||
        IsWindow(resource_last_dialog) || !IsWindowEnabled(resource_owner) || resource_destroyed!=3)
        ExitProcess(230);
    HRSRC template=FindResourceW(exe,MAKEINTRESOURCEW(203),MAKEINTRESOURCEW(5));
    LPCDLGTEMPLATEW data=template ? LockResource(LoadResource(exe,template)) : NULL;
    BOOL (WINAPI *check)(HWND,int,UINT)=(void *)required(user,"CheckDlgButton");
    UINT (WINAPI *checked)(HWND,int)=(void *)required(user,"IsDlgButtonChecked");
    BOOL (WINAPI *radio)(HWND,int,int,int)=(void *)required(user,"CheckRadioButton");
    DWORD bytes=template ? SizeofResource(exe,template) : 0;
    static DWORD template_copy[1024];
    if (!data || !bytes || bytes>sizeof(template_copy) ||
        indirect(exe,(LPCDLGTEMPLATEW)(UINT_PTR)4096,resource_owner,resource_dialog_proc,1) ||
        indirect(exe,(LPCDLGTEMPLATEW)(UINT_PTR)1,resource_owner,resource_dialog_proc,1)) ExitProcess(235);
    for (DWORD i=0;i<bytes;i++) ((BYTE *)template_copy)[i]=((const BYTE *)data)[i];
    dialog=indirect(exe,(LPCDLGTEMPLATEW)template_copy,resource_owner,resource_dialog_proc,1);
    if (!dialog || resource_initialized!=4) ExitProcess(236);
    HWND other=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Second control",WS_CHILD,3,3,15,15,
        dialog,(HMENU)206,exe,NULL);
    if (!other) ExitProcess(237);
    if (!check(dialog,205,BST_INDETERMINATE) || checked(dialog,205)!=BST_INDETERMINATE) ExitProcess(238);
    if (!radio(dialog,205,206,206) || checked(dialog,205)!=BST_UNCHECKED || checked(dialog,206)!=BST_CHECKED)
        ExitProcess(239);
    if (!radio(dialog,205,205,205) || checked(dialog,205)!=BST_CHECKED || checked(dialog,206)!=BST_CHECKED)
        ExitProcess(240);
    INT_PTR (WINAPI *modal_ansi)(HINSTANCE,LPCSTR,HWND,DLGPROC,LPARAM)=(void *)required(user,"DialogBoxParamA");
    if (!DestroyWindow(dialog) || resource_destroyed!=4 ||
        modal_ansi(exe,"ResourceModal",resource_owner,resource_dialog_proc,2)!=dialog_resource_result ||
        !IsWindowEnabled(resource_owner) || resource_destroyed!=5 ||
        !DestroyWindow(resource_owner) || !remove_font(font))
        ExitProcess(236);
}
