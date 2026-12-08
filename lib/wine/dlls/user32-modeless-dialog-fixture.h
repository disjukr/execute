/* Scoped AMD64 USER modeless child dialog. The real callback-and-result
 * rule is from Wine user32/defdlg.c USER_DefDlgProcW and the construction
 * order from DIALOG_CreateIndirect. No public parser, modal loop or FNID.
 */
_Static_assert(DWLP_MSGRESULT==MODELESS_DIALOG_RESULT&&DWLP_DLGPROC==MODELESS_DIALOG_PROC&&
               DWLP_USER==MODELESS_DIALOG_USER&&DLGWINDOWEXTRA==MODELESS_DIALOG_EXTRA,
               "AMD64 dialog-extra layout");

struct dialog_fixture_exchange { UINT64 value; UINT offset,size; };
_Static_assert(sizeof(struct dialog_fixture_exchange)==16,"bounded browser wire");

static BOOL dialog_fixture_extra(HWND hwnd,UINT offset,UINT width,UINT action,UINT64 *value)
{
    if (!hwnd || (UINT_PTR)hwnd>UINT32_MAX) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    struct dialog_fixture_exchange args={*value,offset,width};
    const DWORD error=GuiRequest(hwnd,GUI_MODELESS_DIALOG_FIXTURE,action,(unsigned *)&args);
    if (error) {
        SetLastError(error);
        return FALSE;
    }
    *value=args.value;
    return TRUE;
}

static LONG_PTR dialog_fixture_window_long(HWND hwnd,UINT index,LONG_PTR value,UINT width,UINT action)
{
    UINT64 bits=(UINT64)value;
    return dialog_fixture_extra(hwnd,index,width,action,&bits) ? (LONG_PTR)bits : 0;
}

static LRESULT CALLBACK modeless_dialog_wndproc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) return DefWindowProcW(hwnd,msg,wp,lp);
    if (msg==WM_CREATE) return 0;
    UINT64 candidate=0,value=0;
    if (!dialog_fixture_extra(hwnd,DWLP_DLGPROC,8,MODELESS_DIALOG_CALLBACK,&candidate) || !candidate)
        return DefWindowProcW(hwnd,msg,wp,lp);
    if (!dialog_fixture_extra(hwnd,DWLP_MSGRESULT,8,MODELESS_DIALOG_WRITE,&value)) return 0;

    const INT_PTR accepted=((DLGPROC)(UINT_PTR)candidate)(hwnd,msg,wp,lp);
    /* Wine returns these directly rather than from DWLP_MSGRESULT. */
    if (msg==WM_INITDIALOG || (msg>=WM_CTLCOLORMSGBOX && msg<=WM_CTLCOLORSTATIC) ||
        msg==0x0019 /* legacy WM_CTLCOLOR in Wine windowsx.h */ || msg==WM_COMPAREITEM || msg==WM_VKEYTOITEM ||
        msg==WM_CHARTOITEM || msg==WM_QUERYDRAGICON) return accepted;

    if (!IsWindow(hwnd)) return 0;
    if (!accepted) return DefWindowProcW(hwnd,msg,wp,lp);
    /* A synchronous nested message deliberately shares this slot. Win32
     * callers set it immediately before returning TRUE, not before a
     * call able to dispatch another message to the same dialog. */
    value=0;
    return dialog_fixture_extra(hwnd,DWLP_MSGRESULT,8,MODELESS_DIALOG_READ,&value) ? (LRESULT)value : 0;
}

HWND WINAPI ExecuteCreateOwnedDialogFixture(HWND parent,LPCWSTR title,INT x,INT y,INT width,INT height,
                                           DLGPROC callback,LPARAM param)
{
    static const WCHAR class_name[]=L"ExecuteModelessDialogFixture";
    DWORD pid=0;
    if (!parent || !callback || !title || width<=0 || height<=0 || width>4096 || height>4096 ||
        x<SHRT_MIN || x>SHRT_MAX || y<SHRT_MIN || y>SHRT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if ((UINT_PTR)parent>UINT32_MAX || GetWindowThreadProcessId(parent,&pid)!=GetCurrentThreadId() ||
        pid!=GetCurrentProcessId() || !IsWindowUnicode(parent) || !IsWindowEnabled(parent) ||
        IsWindowInDestroy(parent)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    const DWORD admission=GuiRequest(NULL,GUI_MODELESS_DIALOG_FIXTURE,MODELESS_DIALOG_ADMISSION,NULL);
    if (admission) {
        SetLastError(admission);
        return NULL;
    }
    /* Use the private registered class atom; a normal caller cannot bind
     * a second class using the same spelling into this capability. */
    static ATOM atom;
    if (!atom) atom=RegisterDisplayClass(class_name,modeless_dialog_wndproc);
    if (!atom) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    const HWND hwnd=CreateWindowExW(0,(LPCWSTR)(UINT_PTR)atom,title,WS_CHILD,x,y,width,height,
                                    parent,NULL,NULL,NULL);
    if (!hwnd) return NULL;
    UINT64 proc=(UINT_PTR)callback;
    if (!dialog_fixture_extra(hwnd,DWLP_DLGPROC,8,MODELESS_DIALOG_INSTALL,&proc)) {
        const DWORD error=GetLastError();
        DestroyWindow(hwnd);
        SetLastError(error);
        return NULL;
    }
    /* Empty child template has no default focus candidate. A TRUE return
     * does not move focus to the child itself in Wine for WS_CHILD. */
    modeless_dialog_wndproc(hwnd,WM_INITDIALOG,0,param);
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }
    if (GuiRequest(hwnd,GUI_SHOW,0,NULL) && InvalidateRect(hwnd,NULL,FALSE)) return hwnd;
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return NULL;
}
