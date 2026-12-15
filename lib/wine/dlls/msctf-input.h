/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Browser composition results enter the ordinary Unicode IME queue. Only
 * offer them to a focused, transitory document on the receiving UI thread. */

static BOOL commit_text(Context *ctx,const WCHAR *text,ULONG length)
{
    ITfContextOwnerCompositionSink *sink=ctx->composition_sink;
    if (!sink || !ctx->manager || ctx->busy) return FALSE;
    ITfCompositionView *view=new_composition(ctx);
    if (!view) return FALSE;
    BOOL accepted=FALSE,committed=FALSE;
    ctx->busy=TRUE;
    ctx->composing=TRUE;
    HRESULT hr=ITfContextOwnerCompositionSink_OnStartComposition(sink,view,&accepted);
    if (SUCCEEDED(hr) && accepted) {
        if (ctx->manager && SUCCEEDED(replace_text(ctx,ctx->sel_start,ctx->sel_end,text,length))) {
            ctx->sel_start=ctx->sel_end;
            ctx->selection_changed=TRUE;
            committed=TRUE;
        }
        ctx->composing=FALSE;
        ITfContextOwnerCompositionSink_OnEndComposition(sink,view);
    } else ctx->composing=FALSE;
    notify_edit(ctx);
    drain_edits(ctx);
    ctx->busy=FALSE;
    ITfCompositionView_Release(view);
    return committed;
}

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
                if (!IS_LOW_SURROGATE(units[0])) handled=commit_text(ctx,units,length);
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

static LRESULT CALLBACK text_messages(INT code,WPARAM flags,LPARAM param)
{
    if (code==HC_ACTION && (flags&PM_REMOVE) && param) {
        MSG *msg=(MSG *)param;
        if (msg->message==WM_IME_CHAR && msg->hwnd) {
            ThreadMgr *thread=TlsGetValue(tlsIndex);
            if (thread) {
                ThreadMgr_AddRef(&thread->ITfThreadMgrEx_iface);
                if (offer_ime_text(thread,msg)) {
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
    if (thread->focus && thread->activationCount) {
        if (!thread->hook)
            thread->hook=SetWindowsHookExW(WH_GETMESSAGE,text_messages,NULL,GetCurrentThreadId());
    } else if (thread->hook) {
        UnhookWindowsHookEx(thread->hook);
        thread->hook=NULL;
    }
}
