/* Browser-only scoped owner modal primitive. The Wine HWND, owner edge,
 * input queue and WS_DISABLED remain authoritative. No host UI or default
 * DialogBox/EnableWindow substitution occurs. */
static unsigned modal_active_pairs;

static struct window *modal_window(user_handle_t hwnd)
{
    struct window *w=hwnd ? get_user_object(hwnd,NTUSER_OBJ_WINDOW) : NULL;
    return w && w->handle==hwnd && w->desktop==display_desktop ? w : NULL;
}

static bool modal_focus_restorable(const struct window *w,const struct window *owner)
{
    for (unsigned depth=0;w && depth<=32;w=w->parent,depth++) {
        if (w->thread!=owner->thread || w->in_destroy ||
            (w->shared->info.style.ws&(WS_VISIBLE|WS_DISABLED|WS_MINIMIZE))!=WS_VISIBLE) return false;
        if (w==owner) return true;
    }
    return false;
}

static bool modal_input_blocked(const struct window *w)
{
    if (!modal_active_pairs) return false;
    for (unsigned depth=0;w && depth<=32;w=w->parent,depth++)
        if (w->modal_child) return true;
    return false;
}

static void modal_style(struct window *w,unsigned set,unsigned clear)
{
    SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
        shared->info.style.ws=(shared->info.style.ws|set)&~clear;
    } SHARED_WRITE_END;
}

/* Run on the server's one synchronous operation. The queue and exact
 * same-thread top-level handles were validated before making changes.
 * Callers do not cross into a guest callback while this is held. */
static bool modal_focus(struct window *active,struct window *target,bool retiring)
{
    struct set_active_window_reply activation={0};
    struct set_focus_window_reply focus={0};
    clear_error();
    req_set_active_window(&(struct set_active_window_request){.handle=active->handle},&activation);
    if (get_error()) return false;
    req_set_focus_window(&(struct set_focus_window_request){.handle=target->handle},&focus);
    if (get_error()) {
        req_set_active_window(&(struct set_active_window_request){.handle=activation.previous},&activation);
        return false;
    }
    if (activation.previous!=active->handle) {
        if (!retiring && activation.previous) post_message(activation.previous,WM_ACTIVATE,WA_INACTIVE,active->handle);
        post_message(active->handle,WM_ACTIVATE,WA_ACTIVE,activation.previous);
    }
    if (focus.previous!=target->handle) {
        revoke_edit_packet(current->id);
        if (!retiring && focus.previous) post_message(focus.previous,WM_KILLFOCUS,target->handle,0);
        post_message(target->handle,WM_SETFOCUS,focus.previous,0);
    }
    return true;
}

static unsigned owner_modal(struct window *popup,unsigned action)
{
    result[0]=result[1]=result[2]=result[3]=0;
    if (action==OWNER_MODAL_QUERY_CHILD) {
        const struct window *child=modal_window(popup->modal_child);
        if (child && child->modal_owner==popup->handle) result[0]=child->handle;
        return 1;
    }
    if (action!=OWNER_MODAL_ENTER) return 0;
    struct window *owner=modal_window(popup->owner);
    struct thread_input *input=current->queue ? current->queue->input : NULL;
    if (!owner || owner==popup || !input || popup->desktop->foreground_input!=input ||
        owner->desktop!=popup->desktop || owner->thread!=current || popup->thread!=current ||
        popup->parent!=popup->desktop->top_window || owner->parent!=popup->desktop->top_window ||
        popup->in_destroy || owner->in_destroy || popup->shared->ansi || owner->shared->ansi ||
        !popup->has_surface_geometry || !owner->has_surface_geometry ||
        !popup->frame_recorded || !owner->frame_recorded ||
        popup->modal_owner || popup->modal_child || owner->modal_child ||
        popup->shared->info.style.ws!=WS_POPUP ||
        (owner->shared->info.style.ws&(WS_VISIBLE|WS_CHILD|WS_DISABLED|WS_MINIMIZE))!=WS_VISIBLE ||
        input->shared->active!=owner->handle || input->shared->capture || input->shared->menu_owner)
        return 0;
    /* Saved guest focus can be the actual owner's focused child, not just
     * the top-level frame. Exact handle/generation is checked on restore. */
    struct window *focus=modal_window(input->shared->focus);
    if (!modal_focus_restorable(focus,owner)) return 0;

    const struct window *ancestor=owner;
    for (unsigned depth=1;ancestor->modal_owner;depth++) {
        if (depth>=16 || !(ancestor=modal_window(ancestor->modal_owner)) || ancestor==popup) return 0;
    }
    popup->modal_owner=owner->handle;
    popup->modal_restore_focus=focus->handle;
    owner->modal_child=popup->handle;
    release_foreground_keys(owner->desktop);
    modal_style(owner,WS_DISABLED,0);
    modal_style(popup,WS_VISIBLE,0);
    if (!modal_focus(popup,popup,false)) {
        popup->modal_owner=popup->modal_restore_focus=owner->modal_child=0;
        modal_style(owner,0,WS_DISABLED);
        modal_style(popup,0,WS_VISIBLE);
        return 0;
    }
    ++modal_active_pairs;
    post_message(owner->handle,WM_ENABLE,FALSE,0);
    struct region *r=create_empty_region();
    if (r) { set_region_rect(r,&popup->client_rect); set_update_region(popup,r); }

    result[0]=owner->handle;
    result[1]=owner->shared->info.style.ws;
    result[2]=popup->shared->info.style.ws;
    return 1;
}

/* Also called on forced thread teardown: unlink both exact generations
 * before releasing either object. Dying owners aren't reactivated. If a
 * different top-level gained activation, don't steal it on dismissal. */
static user_handle_t modal_retire(struct window *w)
{
    struct window *child=modal_window(w->modal_child);
    if (child && child->modal_owner==w->handle) {
        child->modal_owner=child->modal_restore_focus=0;
        --modal_active_pairs;
    }
    w->modal_child=0;

    struct window *owner=modal_window(w->modal_owner);
    struct window *focus=modal_window(w->modal_restore_focus);
    w->modal_owner=w->modal_restore_focus=0;
    if (!owner || owner->modal_child!=w->handle || owner->thread!=w->thread) return 0;
    owner->modal_child=0;
    --modal_active_pairs;
    if (owner->in_destroy) return 0;
    modal_style(owner,0,WS_DISABLED);
    post_message(owner->handle,WM_ENABLE,TRUE,0);
    struct thread *saved=current;
    current=w->thread;
    struct thread_input *input=current->queue ? current->queue->input : NULL;
    user_handle_t restored=0;
    if (input && w->desktop->foreground_input==input && input->shared->active==w->handle) {
        if (!modal_focus_restorable(focus,owner)) focus=owner;
        release_foreground_keys(w->desktop);
        if (modal_focus(owner,focus,true)) restored=owner->handle;
    }
    current=saved;
    return restored;
}
