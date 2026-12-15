/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Deliver browser text edits or queued WM_IME_CHAR characters to the
 * focused transitory document on the receiving UI thread. */

static BOOL focused_document(ThreadMgr *thread,HWND target,Context *ctx)
{
    HWND window;
    TF_STATUS status;
    if (!ctx->composition_sink || ctx->busy || !ctx->manager || !thread->activationCount ||
        FAILED(view_hwnd(&ctx->view,&window)) || !window ||
        (window!=target && !IsChild(window,target)) ||
        FAILED(context_status(&ctx->ITfContext_iface,&status)) ||
        !(status.dwStaticFlags&TS_SS_TRANSITORY) || (status.dwDynamicFlags&TS_SD_READONLY)) return FALSE;
    return ctx->manager && ctx->manager==thread->focus;
}

static BOOL offer_ime_text(ThreadMgr *thread,MSG *msg)
{
    ITfContext *iface=NULL;
    WCHAR units[2]={(WCHAR)msg->wParam,0};
    ULONG length=1;
    if (!thread->focus || FAILED(ITfDocumentMgr_GetTop(thread->focus,&iface)) || !iface) return FALSE;
    BOOL handled=FALSE;
    if (iface->lpVtbl==&context_methods) {
        Context *ctx=impl_from_ITfContext(iface);
        if (focused_document(thread,msg->hwnd,ctx)) {
            if (IS_HIGH_SURROGATE(units[0])) {
                /* Both halves are queued together by the browser input
                 * transaction. Avoid delivering a lone surrogate to a sink. */
                thread->high=units[0];
                thread->target=msg->hwnd;
                thread->document_id=ctx->document_id;
                handled=TRUE;
            } else {
                if (IS_LOW_SURROGATE(units[0]) && thread->high && thread->target==msg->hwnd &&
                    thread->document_id==ctx->document_id) {
                    units[1]=units[0];
                    units[0]=thread->high;
                    length=2;
                }
                thread->high=0;
                if (!IS_LOW_SURROGATE(units[0])) handled=update_composition(ctx,units,length,length,FALSE);
                if (!handled && length==2) {
                    PostMessageW(msg->hwnd,WM_CHAR,units[0],1);
                    PostMessageW(msg->hwnd,WM_CHAR,units[1],1);
                    handled=TRUE;
                }
            }
        }
    }
    ITfContext_Release(iface);
    return handled;
}

static BOOL receive_edit(ThreadMgr *thread,MSG *msg)
{
    struct edit_message { unsigned id,length,preview,caret; WCHAR text[]; };
    if (!thread->bound || (UINT_PTR)msg->lParam>GUEST_TSF_LIMIT) return FALSE;
    struct edit_message *edit=malloc(sizeof(*edit)+msg->lParam*sizeof(WCHAR));
    if (!edit) return FALSE;
    edit->id=msg->wParam;
    edit->length=msg->lParam;
    if (!GuiRequest(msg->hwnd,GUI_TSF_INPUT,GUEST_TSF_TAKE,(unsigned *)edit)) {
        free(edit);
        return FALSE;
    }
    BOOL handled=FALSE;
    ITfContext *iface=NULL;
    if (thread->focus && SUCCEEDED(ITfDocumentMgr_GetTop(thread->focus,&iface)) && iface) {
        if (iface->lpVtbl==&context_methods) {
            Context *ctx=impl_from_ITfContext(iface);
            if (focused_document(thread,msg->hwnd,ctx))
                handled=update_composition(ctx,edit->text,edit->length,edit->caret,edit->preview);
        }
        ITfContext_Release(iface);
    }
    if (!handled && !edit->preview)
        for (unsigned i=0;i<edit->length;i++) PostMessageW(msg->hwnd,WM_CHAR,edit->text[i],1);
    free(edit);
    return TRUE;
}

static LRESULT CALLBACK text_messages(INT code,WPARAM flags,LPARAM param)
{
    if (code==HC_ACTION && (flags&PM_REMOVE) && param) {
        MSG *msg=(MSG *)param;
        if ((msg->message==WM_IME_CHAR || msg->message==GUEST_TSF_MESSAGE) && msg->hwnd) {
            ThreadMgr *thread=TlsGetValue(tlsIndex);
            if (thread) {
                ThreadMgr_AddRef(&thread->ITfThreadMgrEx_iface);
                if (msg->message==GUEST_TSF_MESSAGE ? receive_edit(thread,msg) : offer_ime_text(thread,msg)) {
                    msg->message=WM_NULL;
                    msg->wParam=msg->lParam=0;
                }
                ThreadMgr_Release(&thread->ITfThreadMgrEx_iface);
            }
        }
    }
    return CallNextHookEx(NULL,code,flags,param);
}

static void update_input_hook(ThreadMgr *thread)
{
    thread->high=0;
    if (thread->bound) {
        GuiRequest(NULL,GUI_TSF_INPUT,GUEST_TSF_UNBIND,NULL);
        thread->bound=FALSE;
    }
    if (thread->focus && thread->activationCount) {
        if (!thread->hook)
            thread->hook=SetWindowsHookExW(WH_GETMESSAGE,text_messages,NULL,GetCurrentThreadId());
        ITfContext *iface=NULL;
        if (thread->hook && SUCCEEDED(ITfDocumentMgr_GetTop(thread->focus,&iface)) && iface) {
            if (iface->lpVtbl==&context_methods && impl_from_ITfContext(iface)->composition_sink)
                thread->bound=GuiRequest(NULL,GUI_TSF_INPUT,GUEST_TSF_BIND,NULL);
            ITfContext_Release(iface);
        }
    } else if (thread->hook) {
        UnhookWindowsHookEx(thread->hook);
        thread->hook=NULL;
    }
}
