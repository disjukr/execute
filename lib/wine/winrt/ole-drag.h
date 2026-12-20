/* In-thread OLE drags use the same HWND registrations as browser drops.
 * Follow Wine ole32/ole2.c's tracking loop. No proxy is available for
 * targets in other apartments, so never dereference their properties. */
#define DRAG_USER_FUNCTIONS(X) \
    X(WindowFromPoint) X(GetCursorPos) X(GetWindowThreadProcessId) X(GetPropW) X(GetParent) \
    X(GetKeyState) X(GetCapture) X(SetCapture) X(ReleaseCapture) X(GetFocus) X(GetMessageW) \
    X(DispatchMessageW) X(PostQuitMessage) X(GetCursor) X(SetCursor) X(LoadCursorW)
struct drag_user {
#define DRAG_MEMBER(name) __typeof__(&name) name;
    DRAG_USER_FUNCTIONS(DRAG_MEMBER)
#undef DRAG_MEMBER
};

static BOOL drag_load_user(struct drag_user *ui)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) user=LoadLibraryW(L"user32.dll");
    if (!user) return FALSE;
#define DRAG_IMPORT(name) if (!(ui->name=(void *)GetProcAddress(user,#name))) return FALSE;
    DRAG_USER_FUNCTIONS(DRAG_IMPORT)
#undef DRAG_IMPORT
    return TRUE;
}
#undef DRAG_USER_FUNCTIONS

struct drag_target {
    IDropTarget *object;
    HWND window;
    struct ole_drop_registration *registration;
};

static void drag_leave(struct drag_target *target)
{
    if (!target->object) return;
    IDropTarget_DragLeave(target->object);
    IDropTarget_Release(target->object);
    target->object=NULL;
}

static void drag_enter(const struct drag_user *ui,struct drag_target *target,HWND window,
                       IDataObject *data,DWORD keys,POINTL point,DWORD *effect)
{
    struct ole_drop_registration *registration=NULL;
    for (unsigned depth=0;window && depth<128;depth++,window=ui->GetParent(window)) {
        if (ui->GetWindowThreadProcessId(window,NULL)!=GetCurrentThreadId()) return;
        registration=ui->GetPropW(window,ole_drop_property);
        if (registration) break;
    }
    if (!registration) return;
    IDropTarget *object=registration->target;
    IDropTarget_AddRef(object);
    if (FAILED(IDropTarget_DragEnter(object,data,keys,point,effect))) {
        IDropTarget_Release(object);
        return;
    }
    *target=(struct drag_target){object,window,registration};
}

static DWORD drag_keys(const struct drag_user *ui)
{
    static const struct {int key; DWORD mask;} keys[]={
        {VK_LBUTTON,MK_LBUTTON},{VK_RBUTTON,MK_RBUTTON},{VK_MBUTTON,MK_MBUTTON},
        {VK_XBUTTON1,MK_XBUTTON1},{VK_XBUTTON2,MK_XBUTTON2},
        {VK_SHIFT,MK_SHIFT},{VK_CONTROL,MK_CONTROL}
    };
    DWORD state=0;
    for (unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++)
        if (ui->GetKeyState(keys[i].key)&0x8000) state|=keys[i].mask;
    return state;
}

static void drag_feedback(const struct drag_user *ui,IDropSource *source,DWORD effect)
{
    if (IDropSource_GiveFeedback(source,effect)==DRAGDROP_S_USEDEFAULTCURSORS) {
        LPCWSTR id=effect ? MAKEINTRESOURCEW(32512) : MAKEINTRESOURCEW(32648); /* arrow or no-drop */
        HCURSOR cursor=ui->LoadCursorW(NULL,id);
        if (cursor) ui->SetCursor(cursor);
    }
}

HRESULT WINAPI DoDragDrop(IDataObject *data,IDropSource *source,DWORD allowed,DWORD *result)
{
    DWORD slot=context_get_slot(FALSE);
    const struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!context || !context->ole_refs) return CO_E_NOTINITIALIZED;
    if (!data || !source || !result) return E_INVALIDARG;
    *result=DROPEFFECT_NONE;
    struct drag_user ui;
    if (!drag_load_user(&ui)) return E_NOTIMPL;

    POINT pos;
    if (!ui.GetCursorPos(&pos)) return E_FAIL;
    HWND capture=ui.GetCapture();
    if (!capture) {
        capture=ui.WindowFromPoint(pos);
        if (ui.GetWindowThreadProcessId(capture,NULL)!=GetCurrentThreadId()) capture=ui.GetFocus();
        if (capture) ui.SetCapture(capture);
    }
    HCURSOR previous=ui.GetCursor();
    struct drag_target target={0};
    DWORD keys=drag_keys(&ui),effect=DROPEFFECT_NONE;
    BOOL escape=FALSE;
    POINTL point;
    HWND last=NULL;
    HRESULT hr;
    for (;;) {
        point=(POINTL){pos.x,pos.y};
        HWND hit=ui.WindowFromPoint(pos);
        hr=IDropSource_QueryContinueDrag(source,escape,keys);
        if (hr!=S_OK && hr!=DRAGDROP_S_DROP) break;
        /* Callbacks may revoke the target or destroy its window. The
         * interface reference remains ours until Drop or DragLeave. */
        if (hit!=last || (target.object && !drop_is_registered(target.window,target.registration))) {
            drag_leave(&target);
            last=hit;
            effect=allowed;
            drag_enter(&ui,&target,hit,data,keys,point,&effect);
            effect=target.object ? effect & allowed : DROPEFFECT_NONE;
            drag_feedback(&ui,source,effect);
        }
        if (hr==DRAGDROP_S_DROP) break;
        effect=DROPEFFECT_NONE;
        if (target.object && drop_is_registered(target.window,target.registration)) {
            DWORD proposed=allowed;
            if (SUCCEEDED(IDropTarget_DragOver(target.object,keys,point,&proposed))) effect=proposed & allowed;
        }
        drag_feedback(&ui,source,effect);

        MSG msg;
        for (;;) {
            BOOL got=ui.GetMessageW(&msg,NULL,0,0);
            if (got<=0) {
                if (!got) ui.PostQuitMessage((int)msg.wParam);
                hr=got ? E_FAIL : DRAGDROP_S_CANCEL;
                goto done;
            }
            if (msg.message>=WM_KEYFIRST && msg.message<=WM_KEYLAST) {
                if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) escape=TRUE;
                keys=drag_keys(&ui);
                break;
            }
            if (msg.message>=WM_MOUSEFIRST && msg.message<=WM_MOUSELAST) {
                keys=LOWORD(msg.wParam);
                break;
            }
            if (msg.message==WM_CANCELMODE || (capture && ui.GetCapture()!=capture)) {
                hr=DRAGDROP_S_CANCEL;
                goto done;
            }
            ui.DispatchMessageW(&msg);
        }
        if (!ui.GetCursorPos(&pos)) { hr=E_FAIL; break; }
    }
done:
    if (capture && ui.GetCapture()==capture) ui.ReleaseCapture();
    if (hr==DRAGDROP_S_DROP && effect && target.object &&
        drop_is_registered(target.window,target.registration)) {
        effect=allowed;
        HRESULT drop=IDropTarget_Drop(target.object,data,keys,point,&effect);
        if (FAILED(drop)) hr=drop;
        else *result=effect & allowed;
        IDropTarget_Release(target.object);
    } else drag_leave(&target);
    ui.SetCursor(previous);
    return hr;
}
