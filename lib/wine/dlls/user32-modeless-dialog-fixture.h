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

static HWND dialog_fixture_create_hidden(HWND parent,LPCWSTR title,INT x,INT y,INT width,INT height,
                                           DLGPROC callback)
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
    return hwnd;
}

HWND WINAPI ExecuteCreateOwnedDialogFixture(HWND parent,LPCWSTR title,INT x,INT y,INT width,INT height,
                                           DLGPROC callback,LPARAM param)
{
    const HWND hwnd=dialog_fixture_create_hidden(parent,title,x,y,width,height,callback);
    if (!hwnd) return NULL;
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

#include "user32-dialog-template.h"

_Static_assert(dialog_template_limit==MODELESS_TEMPLATE_LIMIT && sizeof(WCHAR)==sizeof(uint16_t),
    "bounded AMD64 dialog resource layout");

/* A trusted typed guest HFONT is borrowed for the layout calculation only.
 * Unlike Wine's ordinary dialog manager, this diagnostic cannot realize its
 * stock desktop font. Don't substitute a made-up base unit or own the caller
 * font. Use Wine's get_char_dimensions alphabet-average and real height. */
static BOOL dialog_fixture_units(HFONT font,int *x,int *y)
{
    static const WCHAR alphabet[]=L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    LOGFONTW logical;
    if (!font || GetObjectW(font,sizeof(logical),&logical)!=sizeof(logical)) return FALSE;
    const HDC dc=CreateCompatibleDC(NULL);
    if (!dc) return FALSE;
    const HGDIOBJ previous=SelectObject(dc,font);
    SIZE size;
    BOOL ok=previous && previous!=HGDI_ERROR &&
        GetTextExtentPoint32W(dc,alphabet,ARRAY_SIZE(alphabet)-1,&size) &&
        size.cx>0 && size.cy>0 && size.cy<=4096;
    if (ok) {
        *x=(size.cx/26+1)/2;
        *y=size.cy;
        ok=*x>0 && *x<=4096;
    }
    if (previous && previous!=HGDI_ERROR) SelectObject(dc,previous);
    DeleteDC(dc);
    return ok;
}

static int dialog_fixture_muldiv(int value,int scale,int divisor)
{
    const int n=value*scale;
    return n<0 ? -((-n+divisor/2)/divisor) : (n+divisor/2)/divisor;
}

static BOOL dialog_fixture_pixels(const int16_t source[4],int x,int y,int result[4])
{
    for (unsigned i=0;i<4;i++) result[i]=dialog_fixture_muldiv(source[i],i%2 ? y : x,i%2 ? 8 : 4);
    return result[0]>=SHRT_MIN && result[0]<=SHRT_MAX && result[1]>=SHRT_MIN && result[1]<=SHRT_MAX &&
        result[2]>0 && result[2]<=4096 && result[3]>0 && result[3]<=4096;
}

static void dialog_template_fail(HWND page,DWORD error)
{
    if (IsWindow(page)) DestroyWindow(page);
    SetLastError(error);
}

/* Private, explicit-capability counterpart to the authored page witness.
 * Not an alias for the unbounded public CreateDialogIndirectParamW. */
HWND WINAPI ExecuteCreateOwnedDialogTemplateFixture(HWND parent,const void *resource,SIZE_T length,
                                                    HFONT layout_font,DLGPROC callback,LPARAM param)
{
    BYTE resource_copy[dialog_template_limit];
    struct dialog_template_shape shape;
    struct { const void *in; void *out; SIZE_T count; } request={resource,resource_copy,length};
    DWORD error=GuiRequest(NULL,GUI_MODELESS_DIALOG_FIXTURE,MODELESS_DIALOG_TEMPLATE_SNAPSHOT,
                           (unsigned *)&request);
    if (error) { SetLastError(error); return NULL; }
    if (!parse_dialog_template(resource_copy,length,&shape)) {
        SetLastError(ERROR_INVALID_DATA);
        return NULL;
    }

    int x_unit,y_unit,page_rect[4],control_rect[4];
    if (!dialog_fixture_units(layout_font,&x_unit,&y_unit) ||
        !dialog_fixture_pixels(shape.dialog,x_unit,y_unit,page_rect) ||
        !dialog_fixture_pixels(shape.control,x_unit,y_unit,control_rect)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    const HWND page=dialog_fixture_create_hidden(parent,(LPCWSTR)shape.title,
        page_rect[0],page_rect[1],page_rect[2],page_rect[3],callback);
    if (!page) return NULL;
    /* The private child profile installs real WS_TABSTOP and
     * WS_EX_NOPARENTNOTIFY before WM_NCCREATE. hMenu is its typed control ID. */
    CREATESTRUCTW control={.hwndParent=page,.hMenu=(HMENU)(UINT_PTR)shape.id,.x=control_rect[0],
        .y=control_rect[1],.cx=control_rect[2],.cy=control_rect[3],
        .style=WS_CHILD|WS_VISIBLE|WS_TABSTOP,.dwExStyle=WS_EX_NOPARENTNOTIFY,
        .lpszName=(LPCWSTR)shape.control_title,.lpszClass=(LPCWSTR)shape.control_class};
    const HWND child=create_visible_child_fixture(&control,control.lpszClass,TRUE,MODELESS_TEMPLATE_CONTROL);
    if (!child || !IsWindow(page) || GetParent(child)!=page || GetDlgItem(page,shape.id)!=child) {
        dialog_template_fail(page,ERROR_CANNOT_MAKE);
        return NULL;
    }
    HWND focus=GetNextDlgTabItem(page,NULL,FALSE);
    if (focus!=child) {
        dialog_template_fail(page,ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }

    const LRESULT use_default=modeless_dialog_wndproc(page,WM_INITDIALOG,(WPARAM)focus,param);
    if (!IsWindow(page)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    if (use_default) {
        focus=GetNextDlgTabItem(page,NULL,FALSE); /* The callback may change the control chain. */
        if (focus==child && GetParent(child)==page) {
            const WNDPROC proc=window_procedure(focus);
            if (proc && (CallWindowProcW(proc,focus,WM_GETDLGCODE,0,0)&DLGC_HASSETSEL) &&
                IsWindow(focus) && GetParent(focus)==page) {
                const WNDPROC current=window_procedure(focus);
                if (current) CallWindowProcW(current,focus,EM_SETSEL,0,MAXLONG);
            }
            if (IsWindow(focus) && GetParent(focus)==page) SetFocus(focus);
        }
    }
    if (IsWindow(page) && (!shape.visible ||
        (GuiRequest(page,GUI_SHOW,0,NULL) && IsWindow(page) && InvalidateRect(page,NULL,FALSE)))) return page;
    dialog_template_fail(page,ERROR_INVALID_WINDOW_HANDLE);
    return NULL;
}
