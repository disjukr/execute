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

static UINT label_clicks,label_colors,button_clicks;
static HWND last_button;
static UINT control_track,control_lines,control_ends;
static UINT combo_measures,combo_selections,combo_comparisons,combo_deletions,combo_draws;

static INT_PTR CALLBACK controls_dialog_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_VSCROLL && lp && GetDlgCtrlID((HWND)lp)==220) {
        HWND bar=(HWND)lp;
        if (LOWORD(wp)==SB_THUMBTRACK) {
            SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_TRACKPOS};
            if (!GetScrollInfo(bar,SB_CTL,&info) || info.nTrackPos!=HIWORD(wp)) ExitProcess(25061);
            control_track=info.nTrackPos;
        }
        if (LOWORD(wp)==SB_THUMBPOSITION) SetScrollPos(bar,SB_CTL,HIWORD(wp),TRUE);
        if (LOWORD(wp)==SB_LINEDOWN) control_lines++;
        if (LOWORD(wp)==SB_ENDSCROLL) control_ends++;
        return TRUE;
    }
    if (msg==WM_MEASUREITEM && wp==217) {
        MEASUREITEMSTRUCT *m=(MEASUREITEMSTRUCT *)lp;
        if (m->CtlType!=ODT_COMBOBOX || m->CtlID!=217) ExitProcess(25031);
        m->itemHeight=m->itemID==(UINT)-1 ? 19 : 17;
        combo_measures++;
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==216 && HIWORD(wp)==CBN_SELCHANGE) {
        combo_selections++;
        if (GetCapture()==(HWND)lp) ReleaseCapture();
        return TRUE;
    }
    if (msg==WM_COMPAREITEM && wp==217) {
        COMPAREITEMSTRUCT *cmp=(COMPAREITEMSTRUCT *)lp;
        if (cmp->CtlType!=ODT_COMBOBOX || !cmp->hwndItem || cmp->CtlID!=217) ExitProcess(25032);
        combo_comparisons++;
        return (cmp->itemData1>cmp->itemData2)-(cmp->itemData1<cmp->itemData2);
    }
    if (msg==WM_DELETEITEM && wp==217) {
        DELETEITEMSTRUCT *d=(DELETEITEMSTRUCT *)lp;
        if (d->CtlType!=ODT_COMBOBOX || !d->hwndItem || d->CtlID!=217) ExitProcess(25033);
        combo_deletions++;
        return TRUE;
    }
    if (msg==WM_DRAWITEM && wp==217) {
        DRAWITEMSTRUCT *d=(DRAWITEMSTRUCT *)lp;
        if (d->CtlType!=ODT_COMBOBOX || !d->hDC || !d->hwndItem || d->CtlID!=217) ExitProcess(25034);
        if ((d->itemState&ODS_COMBOBOXEDIT) && d->itemID==0 && d->itemData==0x100000002ull)
            combo_draws++;
        return TRUE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)>=213 && LOWORD(wp)<=215 && HIWORD(wp)==BN_CLICKED) {
        if (!lp || GetDlgItem(hwnd,LOWORD(wp))!=(HWND)lp || GetCapture()) ExitProcess(25020);
        button_clicks++;
        last_button=(HWND)lp;
        return TRUE;
    }
    if (msg==WM_CTLCOLORSTATIC && GetDlgCtrlID((HWND)lp)==211) {
        label_colors++;
        return (INT_PTR)GetSysColorBrush(COLOR_WINDOW);
    }
    if (msg==WM_COMMAND && wp==MAKEWPARAM(211,STN_CLICKED) && (HWND)lp==GetDlgItem(hwnd,211)) {
        label_clicks++;
        return TRUE;
    }
    return FALSE;
}

static void check_control_labels(HWND dialog,HMODULE gdi)
{
    HWND label=GetDlgItem(dialog,211);
    HWND other=GetDlgItem(dialog,212);
    WCHAR text[16];
    if (!label || !other || SendMessageW(label,WM_GETDLGCODE,0,0)!=DLGC_STATIC ||
        SendMessageW(label,WM_NCHITTEST,0,0)!=HTCLIENT || SendMessageW(other,WM_NCHITTEST,0,0)!=HTTRANSPARENT ||
        !SendMessageW(label,WM_GETFONT,0,0) || GetWindowTextW(label,text,ARRAYSIZE(text))!=3 ||
        text[0]!='&' || text[1]!='A' || text[2]!='i') ExitProcess(25011);
    SendMessageW(label,WM_LBUTTONDOWN,0,0);
    SendMessageW(other,WM_LBUTTONDOWN,0,0);
    if (label_clicks!=1 || !SetWindowTextW(label,L"Ai 한글") ||
        GetWindowTextW(label,text,ARRAYSIZE(text))!=5 || text[3]!=L'한' || text[4]!=L'글')
        ExitProcess(25012);

    HDC (WINAPI *create_dc)(HDC)=(void *)required(gdi,"CreateCompatibleDC");
    HBITMAP (WINAPI *dib)(HDC,const BITMAPINFO *,UINT,void **,HANDLE,DWORD)=(void *)required(gdi,"CreateDIBSection");
    HGDIOBJ (WINAPI *select)(HDC,HGDIOBJ)=(void *)required(gdi,"SelectObject");
    BOOL (WINAPI *destroy_dc)(HDC)=(void *)required(gdi,"DeleteDC");
    BOOL (WINAPI *destroy_object)(HGDIOBJ)=(void *)required(gdi,"DeleteObject");
    HDC dc=create_dc(NULL);
    BITMAPINFO bmp={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=96,.biHeight=-24,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels=NULL;
    HBITMAP bitmap=dib(dc,&bmp,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    HGDIOBJ original=select(dc,bitmap);
    if (!pixels || !original) ExitProcess(25013);
    for (int i=0;i<96*24;i++) pixels[i]=0xff00ff;
    label_colors=0;
    SendMessageW(label,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    DWORD ink=0,background=0;
    for (int i=0;i<96*24;i++) {
        DWORD value=pixels[i]&0xffffff;
        if (value==0xffffff) background++;
        else if (value!=0xff00ff) ink++;
    }
    if (!label_colors || !background) ExitProcess(25014);
    if (!ink) ExitProcess(25015);
    if (select(dc,original)!=bitmap || !destroy_object(bitmap) || !destroy_dc(dc)) ExitProcess(25016);
}

static void check_control_buttons(HWND dialog)
{
    HWND push=GetDlgItem(dialog,213);
    HWND check=GetDlgItem(dialog,214);
    HWND tri=GetDlgItem(dialog,215);
    if (!push || !check || !tri || !SendMessageW(push,WM_GETFONT,0,0) ||
        SendMessageW(push,WM_GETDLGCODE,0,0)!=(DLGC_BUTTON|DLGC_DEFPUSHBUTTON) ||
        SendMessageW(check,WM_GETDLGCODE,0,0)!=DLGC_BUTTON) ExitProcess(25021);
    SendMessageW(push,BM_SETSTYLE,BS_PUSHBUTTON,TRUE);
    if (SendMessageW(push,WM_GETDLGCODE,0,0)!=(DLGC_BUTTON|DLGC_UNDEFPUSHBUTTON)) ExitProcess(25022);
    SendMessageW(push,BM_CLICK,0,0);
    if (button_clicks!=1 || last_button!=push || GetCapture() ||
        (SendMessageW(push,BM_GETSTATE,0,0)&BST_PUSHED)) ExitProcess(25023);
    SendMessageW(check,BM_CLICK,0,0);
    if (button_clicks!=2 || last_button!=check || SendMessageW(check,BM_GETCHECK,0,0)!=BST_CHECKED)
        ExitProcess(25024);
    SendMessageW(check,WM_LBUTTONDOWN,0,MAKELPARAM(2,2));
    if (GetCapture()!=check || !(SendMessageW(check,BM_GETSTATE,0,0)&BST_PUSHED)) ExitProcess(25025);
    SendMessageW(check,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(-1,-1));
    SendMessageW(check,WM_LBUTTONUP,0,MAKELPARAM(-1,-1));
    if (button_clicks!=2 || GetCapture() || SendMessageW(check,BM_GETCHECK,0,0)!=BST_CHECKED)
        ExitProcess(25026);
    SendMessageW(check,WM_KEYDOWN,VK_SPACE,0);
    SendMessageW(check,WM_KEYUP,VK_SPACE,0);
    if (button_clicks!=3 || last_button!=check || SendMessageW(check,BM_GETCHECK,0,0)) ExitProcess(25027);
    for (UINT i=1;i<=3;i++) {
        SendMessageW(tri,BM_CLICK,0,0);
        if (last_button!=tri || SendMessageW(tri,BM_GETCHECK,0,0)!=i%3) ExitProcess(25028);
    }
    SendMessageW(check,BM_SETCHECK,BST_INDETERMINATE,0);
    if (SendMessageW(check,BM_GETCHECK,0,0)!=BST_CHECKED || button_clicks!=6) ExitProcess(25029);
}

static void check_control_combos(HWND dialog)
{
    HWND box=GetDlgItem(dialog,216),custom=GetDlgItem(dialog,217);
    WCHAR buffer[12];
    if (!box || !custom || combo_measures!=2 || SendMessageW(custom,CB_GETITEMHEIGHT,-1,0)!=19 ||
        SendMessageW(custom,CB_GETITEMHEIGHT,0,0)!=17) ExitProcess(25035);
    if (SendMessageW(box,CB_GETCURSEL,0,0)!=CB_ERR ||
        SendMessageW(box,CB_ADDSTRING,0,(LPARAM)L"한글")!=0 ||
        SendMessageW(box,CB_ADDSTRING,0,(LPARAM)L"Ai")!=0 ||
        SendMessageW(box,CB_INSERTSTRING,1,(LPARAM)L"A")!=1 ||
        SendMessageW(box,CB_GETCOUNT,0,0)!=3 || SendMessageW(box,CB_GETLBTEXTLEN,2,0)!=2 ||
        SendMessageW(box,CB_GETLBTEXT,2,(LPARAM)buffer)!=2 || buffer[0]!=L'한' || buffer[1]!=L'글' || buffer[2])
        ExitProcess(25036);
    if (SendDlgItemMessageW(dialog,216,CB_SELECTSTRING,-1,(LPARAM)L"absent")!=CB_ERR ||
        SendDlgItemMessageW(dialog,216,CB_SETCURSEL,2,0)!=2 ||
        SendMessageW(box,CB_GETCURSEL,0,0)!=2 ||
        SendDlgItemMessageW(dialog,216,CB_SETITEMDATA,2,0x100000001ull) ||
        SendMessageW(box,CB_GETITEMDATA,2,0)!=0x100000001ull ||
        SendMessageW(box,CB_GETITEMDATA,3,0)!=CB_ERR ||
        SendMessageW(box,CB_FINDSTRINGEXACT,-1,(LPARAM)L"a")!=1 ||
        SendMessageW(box,CB_SELECTSTRING,-1,(LPARAM)L"a")!=0 ||
        GetWindowTextW(box,buffer,ARRAYSIZE(buffer))!=2 || buffer[0]!=L'A' || buffer[1]!=L'i' || buffer[2] ||
        combo_selections) ExitProcess(25037);
    SendMessageW(box,WM_KEYDOWN,VK_END,0);
    if (SendMessageW(box,CB_GETCURSEL,0,0)!=2 || combo_selections!=1 ||
        SendMessageW(box,CB_DELETESTRING,0,0)!=2 || SendMessageW(box,CB_GETCURSEL,0,0)!=1)
        ExitProcess(25038);
    if (SendMessageW(custom,CB_ADDSTRING,0,0x100000003ull) ||
        SendMessageW(custom,CB_ADDSTRING,0,0x100000002ull) || !combo_comparisons ||
        SendMessageW(custom,CB_GETITEMDATA,1,0)!=0x100000003ull || SendMessageW(custom,CB_SETCURSEL,0,0))
        ExitProcess(25039);
    HDC dc=GetDC(custom);
    SendMessageW(custom,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    if (!dc || !ReleaseDC(custom,dc) || !combo_draws) ExitProcess(25040);
    SendMessageW(custom,CB_RESETCONTENT,0,0);
    if (combo_deletions!=2 || SendMessageW(custom,CB_GETCOUNT,0,0) ||
        SendMessageW(custom,CB_GETCURSEL,0,0)!=CB_ERR) ExitProcess(25041);
    SendMessageW(box,CB_SHOWDROPDOWN,TRUE,0);
    if (!SendMessageW(box,CB_GETDROPPEDSTATE,0,0)) ExitProcess(25042);
    if (GetCapture()!=box) ExitProcess(25045);
    SendMessageW(box,WM_KEYDOWN,VK_UP,0);
    if (SendMessageW(box,CB_GETCURSEL,0,0) || GetCapture()!=box ||
        !SendMessageW(box,CB_GETDROPPEDSTATE,0,0)) ExitProcess(25043);
    SendMessageW(box,WM_KEYDOWN,VK_ESCAPE,0);
    if (SendMessageW(box,CB_GETDROPPEDSTATE,0,0) || GetCapture() ||
        SendMessageW(box,CB_GETCURSEL,0,0)!=1) ExitProcess(25044);
    SendMessageW(box,CB_SHOWDROPDOWN,TRUE,0);
    SendMessageW(box,WM_KEYDOWN,VK_UP,0);
    SendMessageW(box,WM_KEYDOWN,VK_RETURN,0);
    if (SendMessageW(box,CB_GETDROPPEDSTATE,0,0) || GetCapture() ||
        SendMessageW(box,CB_GETCURSEL,0,0)) ExitProcess(25046);
}

static void check_direct_status_window(HWND dialog)
{
    HWND bar=CreateWindowExW(0,L"MSCTLS_STATUSBAR32",L"",WS_CHILD,0,0,120,20,dialog,
        (HMENU)(UINT_PTR)218,GetModuleHandleW(NULL),NULL);
    int parts[2]={40,-1};
    WCHAR text[8];
    if (!bar || !SendMessageW(bar,SB_SETPARTS,2,(LPARAM)parts) ||
        !SendMessageW(bar,SB_SETTEXTW,1,(LPARAM)L"한글") ||
        SendMessageW(bar,SB_GETTEXTW,1,(LPARAM)text)!=2 ||
        text[0]!=L'한' || text[1]!=L'글' || text[2] || !DestroyWindow(bar))
        ExitProcess(25051);
    HMODULE common=GetModuleHandleW(L"comctl32.dll");
    BOOLEAN (WINAPI *register_name)(LPCWSTR)=(void *)required(common,"RegisterClassNameW");
    HWND (WINAPI *create)(LONG,LPCWSTR,HWND,UINT)=(void *)required(common,"CreateStatusWindowW");
    if (register_name(L"UnknownControl") || register_name(NULL) || !register_name(STATUSCLASSNAMEW))
        ExitProcess(25052);
    bar=create(WS_CHILD,L"Ai",dialog,219);
    if (!bar || SendMessageW(bar,SB_GETTEXTLENGTHW,0,0)!=2 || !DestroyWindow(bar)) ExitProcess(25053);
}

static void check_scroll_control(HWND dialog)
{
    HWND bar=CreateWindowExW(0,L"SCROLLBAR",NULL,WS_CHILD|SBS_VERT,3,2,16,140,dialog,
        (HMENU)(UINT_PTR)220,GetModuleHandleW(NULL),NULL);
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_ALL,.nMin=-10,.nMax=100,.nPage=15,.nPos=120};
    if (!bar || SendMessageW(bar,WM_GETDLGCODE,0,0)!=DLGC_WANTARROWS ||
        SetScrollInfo(bar,SB_CTL,&info,FALSE)!=86 || !GetScrollInfo(bar,SB_CTL,&info) ||
        info.nMin!=-10 || info.nMax!=100 || info.nPage!=15 || info.nPos!=86 || info.nTrackPos!=86)
        ExitProcess(25062);
    int first=0,last=0;
    if (SetScrollPos(bar,SB_CTL,-50,TRUE)!=86 || GetScrollPos(bar,SB_CTL)!=-10 ||
        SendMessageW(bar,SBM_SETPOS,12,FALSE)!=-10 || SendMessageW(bar,SBM_GETPOS,0,0)!=12 ||
        !GetScrollRange(bar,SB_CTL,&first,&last) || first!=-10 || last!=100) ExitProcess(25063);
    info=(SCROLLINFO){.cbSize=sizeof(info),.fMask=SIF_ALL,.nMax=109,.nPage=10};
    if (SetScrollInfo(bar,SB_CTL,&info,TRUE)!=0) ExitProcess(25064);
    SendMessageW(bar,WM_KEYDOWN,VK_DOWN,0);
    SendMessageW(bar,WM_KEYUP,VK_DOWN,0);
    SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,135));
    SendMessageW(bar,WM_LBUTTONUP,0,MAKELPARAM(8,135));
    if (control_lines!=2 || control_ends!=2 || GetCapture()) ExitProcess(25065);
    SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,18));
    SendMessageW(bar,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(8,123));
    if (GetCapture()!=bar || control_track!=100 || GetScrollPos(bar,SB_CTL)!=0) ExitProcess(25066);
    SendMessageW(bar,WM_LBUTTONUP,0,MAKELPARAM(8,123));
    if (GetCapture() || GetScrollPos(bar,SB_CTL)!=100 || control_ends!=3) ExitProcess(25067);
    info.fMask=SIF_PAGE|SIF_DISABLENOSCROLL;
    info.nPage=500;
    if (SetScrollInfo(bar,SB_CTL,&info,FALSE) || IsWindowEnabled(bar) ||
        !GetScrollInfo(bar,SB_CTL,&info) || info.nPage!=110) ExitProcess(25068);
    RECT rect;
    if (!SetWindowPos(bar,HWND_TOP,12,30,18,131,0) || (GetWindowLongW(bar,GWL_STYLE)&WS_VISIBLE) ||
        !GetClientRect(bar,&rect) || rect.right!=18 || rect.bottom!=131 ||
        !SetWindowPos(bar,HWND_BOTTOM,0,0,20,138,SWP_NOMOVE) || (GetWindowLongW(bar,GWL_STYLE)&WS_VISIBLE))
        ExitProcess(25070);
    ShowWindow(bar,SW_SHOWNA);
    if (!(GetWindowLongW(bar,GWL_STYLE)&WS_VISIBLE) || !MoveWindow(bar,4,7,21,154,FALSE) ||
        !GetClientRect(bar,&rect) || rect.right!=21 || rect.bottom!=154 ||
        !SetWindowPos(bar,HWND_TOP,20,12,24,122,0) || !(GetWindowLongW(bar,GWL_STYLE)&WS_VISIBLE))
        ExitProcess(25071);
    if (!SetScrollRange(bar,SB_CTL,0,1000,FALSE) || !IsWindowEnabled(bar) || !DestroyWindow(bar))
        ExitProcess(25069);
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
    HWND controls=create(exe,MAKEINTRESOURCEW(210),NULL,controls_dialog_proc,0);
    if (!controls) ExitProcess(25010);
    check_control_labels(controls,gdi);
    check_control_buttons(controls);
    check_control_combos(controls);
    check_direct_status_window(controls);
    check_scroll_control(controls);
    if (!DestroyWindow(controls)) ExitProcess(25017);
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
