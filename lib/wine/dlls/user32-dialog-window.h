/* Dialog initialization and lifetime follow Wine user32/dialog.c and defdlg.c.
 * The HWND table owns one reference and guest callbacks may destroy the HWND. */
#include "user32-dialog-resource.h"

__declspec(dllimport) LONG WINAPI GdiGetCharDimensions(HDC, TEXTMETRICW *, LONG *);

struct guest_dialog_info {
    struct guest_dialog_info *next;
    HWND hwnd, owner;
    DWORD tid;
    LONG refs;
    BOOL ansi, modal, ended, restore_owner, use_default_focus;
    INT_PTR result;
    HFONT font, owned_font;
    INT unit_x, unit_y;
    BYTE *owned_template;
    UINT default_id;
    ULONG_PTR extra[3];
};
static struct guest_dialog_info *guest_dialogs;
static CRITICAL_SECTION guest_dialog_lock={NULL,-1,0,NULL,NULL,0};

static void dialog_release(struct guest_dialog_info *info)
{
    if (InterlockedDecrement(&info->refs)) return;
    if (info->owned_font) DeleteObject(info->owned_font);
    if (info->owned_template) HeapFree(GetProcessHeap(),0,info->owned_template);
    HeapFree(GetProcessHeap(),0,info);
}

static struct guest_dialog_info *dialog_lookup(HWND hwnd)
{
    if (!hwnd) return NULL;
    EnterCriticalSection(&guest_dialog_lock);
    struct guest_dialog_info *info=guest_dialogs;
    while (info && info->hwnd!=hwnd) info=info->next;
    if (info) InterlockedIncrement(&info->refs);
    LeaveCriticalSection(&guest_dialog_lock);
    return info;
}

/* Wine user32/dialog.c uses the font metrics captured at creation. */
BOOL WINAPI MapDialogRect(HWND hwnd, RECT *rect)
{
    if (!rect) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (!info) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    rect->left=MulDiv(rect->left,info->unit_x,4);
    rect->right=MulDiv(rect->right,info->unit_x,4);
    rect->top=MulDiv(rect->top,info->unit_y,8);
    rect->bottom=MulDiv(rect->bottom,info->unit_y,8);
    dialog_release(info);
    return TRUE;
}

/* A control may set these flags before it belongs to a dialog. The guest
 * has one desktop DPI, so changing the policy does not itself resize it. */
static const WCHAR dialog_control_dpi[]=L"Execute.DialogControlDpiChangeBehavior";
static BOOL dialog_control_access(HWND hwnd)
{
    DWORD pid;
    if (!GetWindowThreadProcessId(hwnd,&pid)) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    return TRUE;
}

DIALOG_CONTROL_DPI_CHANGE_BEHAVIORS WINAPI GetDialogControlDpiChangeBehavior(HWND hwnd)
{
    if (!dialog_control_access(hwnd)) return DCDC_DEFAULT;
    return (DIALOG_CONTROL_DPI_CHANGE_BEHAVIORS)(UINT_PTR)GetPropW(hwnd,dialog_control_dpi);
}

BOOL WINAPI SetDialogControlDpiChangeBehavior(HWND hwnd, DIALOG_CONTROL_DPI_CHANGE_BEHAVIORS mask,
                                             DIALOG_CONTROL_DPI_CHANGE_BEHAVIORS values)
{
    if (!dialog_control_access(hwnd)) return FALSE;
    EnterCriticalSection(&guest_dialog_lock);
    UINT old=(UINT_PTR)GetPropW(hwnd,dialog_control_dpi);
    UINT next=(old & ~mask) | (values & mask);
    BOOL ok=TRUE;
    if (next!=old) {
        if (next) ok=SetPropW(hwnd,dialog_control_dpi,(HANDLE)(UINT_PTR)next);
        else ok=RemovePropW(hwnd,dialog_control_dpi)!=NULL;
    }
    LeaveCriticalSection(&guest_dialog_lock);
    return ok;
}

static BOOL has_guest_dialog(HWND hwnd)
{
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (!info) return FALSE;
    dialog_release(info);
    return TRUE;
}

static BOOL dialog_window_long(HWND hwnd, INT offset, ULONG_PTR *value, UINT width, BOOL write)
{
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (!info) return FALSE;
    if (offset<0 || (UINT)offset>sizeof(info->extra)-width || offset%width) {
        *value=0;
        SetLastError(ERROR_INVALID_INDEX);
    } else {
        const UINT shift=(offset%8)*8;
        const ULONG_PTR mask=width==4 ? (ULONG_PTR)UINT32_MAX<<shift : ~(ULONG_PTR)0;
        EnterCriticalSection(&guest_dialog_lock);
        ULONG_PTR *slot=&info->extra[offset/8];
        const ULONG_PTR previous=(*slot&mask)>>shift;
        if (write) *slot=(*slot&~mask)|((*value<<shift)&mask);
        *value=previous;
        LeaveCriticalSection(&guest_dialog_lock);
    }
    dialog_release(info);
    return TRUE;
}

static void dialog_restore_owner(struct guest_dialog_info *info)
{
    if (!info->restore_owner) return;
    info->restore_owner=FALSE;
    if (IsWindow(info->owner) && !IsWindowInDestroy(info->owner)) EnableWindow(info->owner,TRUE);
}

static void dialog_detach(struct guest_dialog_info *info)
{
    EnterCriticalSection(&guest_dialog_lock);
    struct guest_dialog_info **entry=&guest_dialogs;
    while (*entry && *entry!=info) entry=&(*entry)->next;
    const BOOL removed=*entry!=NULL;
    if (removed) {
        *entry=info->next;
        info->hwnd=NULL;
    }
    LeaveCriticalSection(&guest_dialog_lock);
    if (removed) dialog_release(info);
}

static LRESULT dialog_default(struct guest_dialog_info *info, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG: return 0;
    case WM_GETFONT: return (LRESULT)info->font;
    case WM_SETFONT:
        info->font=(HFONT)wp;
        if (LOWORD(lp)) InvalidateRect(hwnd,NULL,TRUE);
        return 0;
    case DM_SETDEFID:
        if (!info->ended) info->default_id=LOWORD(wp);
        return 1;
    case DM_GETDEFID:
        return !info->ended && info->default_id ? MAKELRESULT(info->default_id,DC_HASDEFID) : 0;
    case WM_NEXTDLGCTL: {
        HWND next=lp ? (HWND)wp : GetNextDlgTabItem(hwnd,GetFocus(),wp!=0);
        if (next && IsChild(hwnd,next)) {
            if (SendMessageW(next,WM_GETDLGCODE,0,0)&DLGC_HASSETSEL)
                SendMessageW(next,EM_SETSEL,0,MAXLONG);
            if (IsChild(hwnd,next)) {
                SetFocus(next);
                dialog_fix_focus(hwnd,next);
            }
        }
        return 0;
    }
    case WM_CLOSE:
        PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(IDCANCEL,BN_CLICKED),(LPARAM)GetDlgItem(hwnd,IDCANCEL));
        return 0;
    case WM_ERASEBKGND: {
        RECT rect;
        HBRUSH brush=GetSysColorBrush(COLOR_BTNFACE);
        return brush && GetClientRect(hwnd,&rect) && FillRect((HDC)wp,&rect,brush);
    }
    default:
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
}

static LRESULT CALLBACK guest_dialog_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message==WM_NCCREATE) {
        const CREATESTRUCTW *create=(const void *)lp;
        DWORD tid=GetCurrentThreadId();
        EnterCriticalSection(&guest_dialog_lock);
        for (struct guest_dialog_info *info=guest_dialogs;info;info=info->next) {
            if (info!=create->lpCreateParams || info->hwnd || info->tid!=tid) continue;
            info->hwnd=hwnd;
            break;
        }
        LeaveCriticalSection(&guest_dialog_lock);
        return DefWindowProcW(hwnd,message,wp,lp);
    }
    if (message==WM_CREATE) return 0;
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (!info) return DefWindowProcW(hwnd,message,wp,lp);
    EnterCriticalSection(&guest_dialog_lock);
    DLGPROC callback=(DLGPROC)info->extra[1];
    info->extra[0]=0;
    LeaveCriticalSection(&guest_dialog_lock);
    /* The resource and window procedure are Unicode, even for an ANSI
     * resource name. Marshal text exchanged with the application's DLGPROC. */
    INT_PTR handled=0;
    if (callback && info->ansi && lp && message==WM_SETTEXT) {
        char *text=caption_to_ansi((LPCWSTR)lp);
        if (text) {
            handled=callback(hwnd,message,wp,(LPARAM)text);
            HeapFree(GetProcessHeap(),0,text);
        }
    } else if (callback && info->ansi && lp && message==WM_GETTEXT && wp && wp<=INT_MAX) {
        char *text=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,wp);
        if (text) {
            handled=callback(hwnd,message,wp,(LPARAM)text);
            if (handled) {
                text[wp-1]=0;
                int n=MultiByteToWideChar(CP_ACP,0,text,-1,(LPWSTR)lp,wp);
                info->extra[0]=n ? n-1 : 0;
            }
            HeapFree(GetProcessHeap(),0,text);
        }
    } else if (callback) handled=callback(hwnd,message,wp,lp);
    LRESULT result=0;
    if (message==WM_NCDESTROY) {
        result=DefWindowProcW(hwnd,message,wp,lp);
        dialog_detach(info);
        dialog_restore_owner(info);
    } else if (message==WM_INITDIALOG || message==WM_COMPAREITEM || message==WM_VKEYTOITEM ||
               message==WM_CHARTOITEM || message==WM_QUERYDRAGICON || message==0x0019 ||
               (message>=WM_CTLCOLORMSGBOX && message<=WM_CTLCOLORSTATIC)) result=handled;
    else if (!handled && IsWindow(hwnd)) result=dialog_default(info,hwnd,message,wp,lp);
    else {
        EnterCriticalSection(&guest_dialog_lock);
        result=info->extra[0];
        LeaveCriticalSection(&guest_dialog_lock);
    }
    dialog_release(info);
    return result;
}

static BOOL dialog_font_units(struct guest_dialog_info *info, const struct dialog_resource *resource,
                              INT *x, INT *y)
{
    HFONT font=GetStockObject(SYSTEM_FONT);
    if (resource->style&DS_SETFONT) {
        if (!resource->face || !resource->face[0] || resource->point_size<=0 ||
            dialog_text_length(resource->face)>=LF_FACESIZE) return FALSE;
        LOGFONTW request={.lfHeight=-MulDiv(resource->point_size,GetDpiForSystem(),72),
            .lfWeight=resource->weight,.lfItalic=resource->italic,.lfCharSet=DEFAULT_CHARSET};
        for (UINT i=0;(request.lfFaceName[i]=resource->face[i]);i++) {}
        font=info->owned_font=CreateFontIndirectW(&request);
        info->font=font;
    }
    HDC dc=font ? CreateCompatibleDC(NULL) : NULL;
    if (!dc) return FALSE;
    HGDIOBJ old=SelectObject(dc,font);
    LONG height=0;
    LONG width=old && old!=HGDI_ERROR ? GdiGetCharDimensions(dc,NULL,&height) : 0;
    if (old && old!=HGDI_ERROR) SelectObject(dc,old);
    DeleteDC(dc);
    *x=width;
    *y=height;
    return width>0 && height>0;
}

static ATOM dialog_class_atom(void)
{
    static ATOM atom;
    EnterCriticalSection(&guest_dialog_lock);
    if (!atom) {
        const WNDCLASSEXW info={.cbSize=sizeof(info),.lpfnWndProc=guest_dialog_proc,
            .hInstance=GetModuleHandleW(L"user32.dll"),.lpszClassName=L"#32770"};
        atom=register_class_ex_w(&info);
    }
    ATOM result=atom;
    LeaveCriticalSection(&guest_dialog_lock);
    return result;
}

static LPCWSTR dialog_control_class(LPCWSTR value)
{
    static const WCHAR *const classes[]={L"Button",L"Edit",L"Static",L"ListBox",L"ScrollBar",L"ComboBox"};
    if (!IS_INTRESOURCE(value)) return *value ? value : NULL;
    UINT id=(UINT)(UINT_PTR)value;
    if (id>=0x80 && id<=0x85) id-=0x80;
    return id<ARRAYSIZE(classes) ? classes[id] : NULL;
}

static BOOL dialog_create_controls(HWND hwnd, HINSTANCE module, struct dialog_reader items,
                                   const struct dialog_resource *resource, INT x, INT y, HFONT font)
{
    for (UINT i=0;i<resource->count;i++) {
        struct dialog_control_resource item;
        if (!read_dialog_control(&items,resource->extended,&item)) return FALSE;
        const DWORD style=(item.style|WS_CHILD)&~WS_POPUP;
        HWND control=CreateWindowExW(item.ex|WS_EX_NOPARENTNOTIFY,dialog_control_class(item.class_name),
            item.title,style,MulDiv(item.x,x,4),MulDiv(item.y,y,8),MulDiv(item.width,x,4),MulDiv(item.height,y,8),
            hwnd,(HMENU)(UINT_PTR)item.id,module,(void *)item.extra);
        if (!control) {
            if ((resource->style&DS_NOFAILCREATE) && IsWindow(hwnd)) continue;
            return FALSE;
        }
        if (font) SendMessageW(control,WM_SETFONT,(WPARAM)font,0);
        if (!IsWindow(hwnd)) return FALSE;
        if (SendMessageW(control,WM_GETDLGCODE,0,0)&DLGC_DEFPUSHBUTTON)
            SendMessageW(hwnd,DM_SETDEFID,item.id,0);
    }
    return TRUE;
}

static HWND dialog_create_template(HINSTANCE module, const BYTE *bytes, DWORD size, HWND owner,
                                  DLGPROC callback, LPARAM param, BOOL ansi, BOOL modal,
                                  struct guest_dialog_info **retain)
{
    struct dialog_reader items={bytes,size,0,bytes && size};
    struct dialog_resource resource={0};
    if (!read_dialog_resource(&items,&resource)) {
        SetLastError(ERROR_INVALID_DATA);
        return NULL;
    }
    if ((resource.class_name && (IS_INTRESOURCE(resource.class_name) ?
         (UINT_PTR)resource.class_name!=32770 : *resource.class_name &&
         CompareStringOrdinal(resource.class_name,-1,L"#32770",-1,FALSE)!=CSTR_EQUAL)) ||
         (resource.menu && (IS_INTRESOURCE(resource.menu) || *resource.menu)) ||
         (modal && (resource.style&WS_CHILD))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct dialog_reader check=items;
    for (UINT i=0;i<resource.count;i++) {
        struct dialog_control_resource item;
        if (!read_dialog_control(&check,resource.extended,&item)) {
            SetLastError(ERROR_INVALID_DATA);
            return NULL;
        }
        if (!dialog_control_class(item.class_name) || (IS_INTRESOURCE(item.title) && item.title)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return NULL;
        }
    }
    const DWORD tid=GetCurrentThreadId();
    if (modal && owner) owner=GetAncestor(owner,GA_ROOT);
    if (owner && GetWindowThreadProcessId(owner,NULL)!=tid) {
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    ATOM atom=dialog_class_atom();
    if (!atom) return NULL;
    struct guest_dialog_info *info=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*info));
    if (!info) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    info->refs=1;
    info->owner=owner;
    info->tid=tid;
    info->ansi=ansi;
    info->modal=modal;
    info->extra[1]=(ULONG_PTR)callback;
    if (!dialog_font_units(info,&resource,&info->unit_x,&info->unit_y)) {
        dialog_release(info);
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    INT unit_x=info->unit_x,unit_y=info->unit_y;
    DWORD style=resource.style|DS_3DLOOK,ex=resource.ex;
    if (style&DS_CONTROL) style&=~(WS_CAPTION|WS_SYSMENU);
    if ((style&DS_CONTROL) || !(style&WS_CHILD)) ex|=WS_EX_CONTROLPARENT;
    if (style&DS_MODALFRAME) ex|=WS_EX_DLGMODALFRAME;
    INT frame=GUEST_FRAME_BORDER(style);
    INT caption=GUEST_CAPTION_INSET(style);
    INT cx=MulDiv(resource.width,unit_x,4)+2*frame,cy=MulDiv(resource.height,unit_y,8)+2*frame+caption;
    POINT pos={MulDiv(resource.x,unit_x,4),MulDiv(resource.y,unit_y,8)};
    if (resource.x==SHRT_MIN) pos.x=pos.y=CW_USEDEFAULT;
    else if (style&(DS_CENTER|DS_CENTERMOUSE)) {
        MONITORINFO monitor={.cbSize=sizeof(monitor)};
        if (style&DS_CENTERMOUSE) GetCursorPos(&pos);
        HMONITOR nearest=(style&DS_CENTERMOUSE) ? MonitorFromPoint(pos,MONITOR_DEFAULTTOPRIMARY) :
            MonitorFromWindow(owner,MONITOR_DEFAULTTOPRIMARY);
        if (GetMonitorInfoW(nearest,&monitor) && !(style&DS_CENTERMOUSE)) {
            pos.x=(monitor.rcWork.left+monitor.rcWork.right-cx)/2;
            pos.y=(monitor.rcWork.top+monitor.rcWork.bottom-cy)/2;
        }
    } else if (!(style&(WS_CHILD|DS_ABSALIGN)) && owner) ClientToScreen(owner,&pos);

    if (modal && owner && IsWindowEnabled(owner)) {
        EnableWindow(owner,FALSE);
        info->restore_owner=IsWindow(owner) && !IsWindowEnabled(owner);
        if (!info->restore_owner) goto failure;
    }
    EnterCriticalSection(&guest_dialog_lock);
    InterlockedIncrement(&info->refs);
    info->next=guest_dialogs;
    guest_dialogs=info;
    LeaveCriticalSection(&guest_dialog_lock);
    const HWND hwnd=CreateWindowExW(ex,MAKEINTRESOURCEW(atom),resource.title,style&~WS_VISIBLE,
        pos.x,pos.y,cx,cy,owner,NULL,module,info);
    if (!hwnd || hwnd!=info->hwnd) {
        if (hwnd) DestroyWindow(hwnd);
        goto failure;
    }
    if (info->font) SendMessageW(hwnd,WM_SETFONT,(WPARAM)info->font,0);
    if (!IsWindow(hwnd) || !dialog_create_controls(hwnd,module,items,&resource,unit_x,unit_y,info->font)) {
        if (IsWindow(hwnd)) DestroyWindow(hwnd);
        goto failure;
    }
    HWND focus=GetNextDlgTabItem(hwnd,NULL,FALSE);
    info->use_default_focus=SendMessageW(hwnd,WM_INITDIALOG,(WPARAM)focus,param)!=0;
    if (!IsWindow(hwnd)) goto failure;
    if (!info->ended && (style&WS_VISIBLE))
        ShowWindow(hwnd,style&WS_CHILD ? SW_SHOWNA : SW_SHOWNORMAL);
    if (!info->ended && info->use_default_focus && IsWindowVisible(hwnd)) {
        focus=GetNextDlgTabItem(hwnd,NULL,FALSE);
        if (focus) {
            if (SendMessageW(focus,WM_GETDLGCODE,0,0)&DLGC_HASSETSEL)
                SendMessageW(focus,EM_SETSEL,0,MAXLONG);
            if (IsChild(hwnd,focus)) SetFocus(focus);
        }
    }
    if (!IsWindow(hwnd)) goto failure;
    if (retain) *retain=info;
    else dialog_release(info);
    return hwnd;
failure:
    dialog_detach(info);
    dialog_restore_owner(info);
    dialog_release(info);
    return NULL;
}

static HWND dialog_create_resource(HINSTANCE module, LPCWSTR name, HWND owner, DLGPROC callback,
                                  LPARAM param, BOOL ansi, BOOL modal, struct guest_dialog_info **retain)
{
    HRSRC entry=ansi ? FindResourceA(module,(LPCSTR)name,MAKEINTRESOURCEA(5)) :
                       FindResourceW(module,name,MAKEINTRESOURCEW(5));
    if (!entry) return NULL;
    const BYTE *bytes=LockResource(LoadResource(module,entry));
    return dialog_create_template(module,bytes,SizeofResource(module,entry),owner,callback,param,ansi,modal,retain);
}

static HWND dialog_create_indirect(HINSTANCE module, LPCDLGTEMPLATEW template, HWND owner,
                                  DLGPROC callback, LPARAM param, BOOL ansi, BOOL modal, struct guest_dialog_info **retain)
{
    enum { snapshot_limit=65536 };
    BYTE *bytes=HeapAlloc(GetProcessHeap(),0,snapshot_limit);
    if (!bytes) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    struct { LPCDLGTEMPLATEW source; BYTE *target; } packet={template,bytes};
    const DWORD size=GuiRequest(NULL,GUI_DIALOG_TEMPLATE_READ,snapshot_limit,(unsigned *)&packet);
    HWND hwnd=dialog_create_template(module,bytes,size,owner,callback,param,ansi,modal,retain);
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (info) {
        info->owned_template=bytes;
        dialog_release(info);
    } else HeapFree(GetProcessHeap(),0,bytes);
    return hwnd;
}

HWND WINAPI CreateDialogParamW(HINSTANCE module, LPCWSTR name, HWND owner, DLGPROC callback, LPARAM param)
{
    return dialog_create_resource(module,name,owner,callback,param,FALSE,FALSE,NULL);
}

HWND WINAPI CreateDialogParamA(HINSTANCE module, LPCSTR name, HWND owner, DLGPROC callback, LPARAM param)
{
    return dialog_create_resource(module,(LPCWSTR)name,owner,callback,param,TRUE,FALSE,NULL);
}

HWND WINAPI CreateDialogIndirectParamW(HINSTANCE module, LPCDLGTEMPLATEW template, HWND owner,
                                     DLGPROC callback, LPARAM param)
{
    return dialog_create_indirect(module,template,owner,callback,param,FALSE,FALSE,NULL);
}

HWND WINAPI CreateDialogIndirectParamA(HINSTANCE module, LPCDLGTEMPLATEA template, HWND owner,
                                     DLGPROC callback, LPARAM param)
{
    return dialog_create_indirect(module,template,owner,callback,param,TRUE,FALSE,NULL);
}

static INT_PTR dialog_modal_loop(HWND hwnd, struct guest_dialog_info *info)
{
    BOOL first_idle=TRUE;
    while (!info->ended && IsWindow(hwnd)) {
        MSG message;
        if (!PeekMessageW(&message,NULL,0,0,PM_REMOVE)) {
            if (first_idle) {
                ShowWindow(hwnd,SW_SHOWNORMAL);
                first_idle=FALSE;
                if (!info->ended && info->use_default_focus && IsWindow(hwnd) && GetFocus()==hwnd) {
                    HWND focus=GetNextDlgTabItem(hwnd,NULL,FALSE);
                    if (focus) SetFocus(focus);
                }
            }
            if (!info->ended && IsWindow(hwnd) &&
                !(GetWindowLongW(hwnd,GWL_STYLE)&DS_NOIDLEMSG) && IsWindow(info->owner))
                SendMessageW(info->owner,WM_ENTERIDLE,MSGF_DIALOGBOX,(LPARAM)hwnd);
            if (info->ended || !IsWindow(hwnd)) break;
            const int picked=GetMessageW(&message,NULL,0,0);
            if (picked==-1) break;
            if (!picked) {
                PostQuitMessage((int)message.wParam);
                break;
            }
        } else if (message.message==WM_QUIT) {
            PostQuitMessage((int)message.wParam);
            break;
        }
        if (info->ended || !IsWindow(hwnd)) break;
        if (!IsDialogMessageW(hwnd,&message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    const INT_PTR result=info->result;
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    dialog_restore_owner(info);
    dialog_release(info);
    return result;
}

INT_PTR WINAPI DialogBoxParamW(HINSTANCE module, LPCWSTR name, HWND owner, DLGPROC callback, LPARAM param)
{
    if (owner && !IsWindow(owner)) return 0;
    struct guest_dialog_info *info;
    HWND hwnd=dialog_create_resource(module,name,owner,callback,param,FALSE,TRUE,&info);
    return hwnd ? dialog_modal_loop(hwnd,info) : -1;
}

INT_PTR WINAPI DialogBoxParamA(HINSTANCE module, LPCSTR name, HWND owner, DLGPROC callback, LPARAM param)
{
    if (owner && !IsWindow(owner)) return 0;
    struct guest_dialog_info *info;
    HWND hwnd=dialog_create_resource(module,(LPCWSTR)name,owner,callback,param,TRUE,TRUE,&info);
    return hwnd ? dialog_modal_loop(hwnd,info) : -1;
}

INT_PTR WINAPI DialogBoxIndirectParamW(HINSTANCE module, LPCDLGTEMPLATEW template, HWND owner,
                                     DLGPROC callback, LPARAM param)
{
    if (owner && !IsWindow(owner)) return 0;
    struct guest_dialog_info *info;
    HWND hwnd=dialog_create_indirect(module,template,owner,callback,param,FALSE,TRUE,&info);
    return hwnd ? dialog_modal_loop(hwnd,info) : -1;
}

INT_PTR WINAPI DialogBoxIndirectParamA(HINSTANCE module, LPCDLGTEMPLATEA template, HWND owner,
                                     DLGPROC callback, LPARAM param)
{
    if (owner && !IsWindow(owner)) return 0;
    struct guest_dialog_info *info;
    HWND hwnd=dialog_create_indirect(module,template,owner,callback,param,TRUE,TRUE,&info);
    return hwnd ? dialog_modal_loop(hwnd,info) : -1;
}

BOOL WINAPI EndDialog(HWND hwnd, INT_PTR result)
{
    struct guest_dialog_info *info=dialog_lookup(hwnd);
    if (!info || info->tid!=GetCurrentThreadId() || IsWindowInDestroy(hwnd)) {
        if (info) dialog_release(info);
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    info->result=result;
    info->ended=TRUE;
    const BOOL was_active=GetActiveWindow()==hwnd;
    dialog_restore_owner(info);
    if (IsWindow(hwnd)) {
        if (IsChild(hwnd,GetFocus())) SetFocus(hwnd);
        ShowWindow(hwnd,SW_HIDE);
        if (was_active && IsWindow(info->owner) && IsWindowEnabled(info->owner)) SetActiveWindow(info->owner);
        if (IsWindow(hwnd)) PostMessageW(hwnd,WM_NULL,0,0);
    }
    dialog_release(info);
    return TRUE;
}
