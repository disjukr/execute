/* Update regions in the compact desktop are stored in client coordinates. */
EXPORT("updateRect") unsigned guest_update_rect(unsigned tid,unsigned hwnd,unsigned options,
                                                int left,int top,int right,int bottom)
{
    if (options&~(UPDATE_RECT_OPERATION_MASK|UPDATE_RECT_HAS_RECT|UPDATE_RECT_ERASE)) return 0;
    struct thread *thread=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!thread || !w || w->thread!=thread || w->in_destroy || is_desktop_window(w)) return 0;
    current=thread;
    const unsigned operation=options&UPDATE_RECT_OPERATION_MASK;

    if (operation==UPDATE_RECT_QUERY) {
        struct rectangle bounds={0};
        unsigned state=UPDATE_RECT_OK;
        if (w->update_region && is_visible(w)) {
            state|=UPDATE_RECT_PENDING;
            get_region_extents(w->update_region,&bounds);
            if ((options&UPDATE_RECT_ERASE) && w->erase_background) {
                w->erase_background=false;
                state|=UPDATE_RECT_NEEDS_ERASE;
            }
        }
        result[0]=bounds.left;
        result[1]=bounds.top;
        result[2]=bounds.right;
        result[3]=bounds.bottom;
        return state;
    }
    if (operation==UPDATE_RECT_RESTORE_ERASE) {
        if (w->update_region) w->erase_background=true;
        return UPDATE_RECT_OK;
    }

    if (operation==UPDATE_RECT_VALIDATE && !(options&UPDATE_RECT_HAS_RECT)) {
        set_update_region(w,NULL);
        w->erase_background=false;
        return UPDATE_RECT_OK;
    }
    const struct rectangle client=w->client_rect;
    const struct rectangle rect={
        left>client.left ? left : client.left,
        top>client.top ? top : client.top,
        right<client.right ? right : client.right,
        bottom<client.bottom ? bottom : client.bottom
    };
    if (rect.left>=rect.right || rect.top>=rect.bottom) return UPDATE_RECT_OK;
    if (operation==UPDATE_RECT_INVALIDATE && !is_visible(w)) return UPDATE_RECT_OK;
    if (operation==UPDATE_RECT_VALIDATE && !w->update_region) return UPDATE_RECT_OK;

    struct region *region=create_empty_region();
    if (!region) return 0;
    set_region_rect(region,&rect);
    if (w->update_region) {
        struct region *updated=operation==UPDATE_RECT_VALIDATE ?
            subtract_region(region,w->update_region,region) : union_region(region,w->update_region,region);
        if (!updated) {
            free_region(region);
            return 0;
        }
    }
    set_update_region(w,region);
    if (!w->update_region) w->erase_background=false;
    else if (operation==UPDATE_RECT_INVALIDATE && (options&UPDATE_RECT_ERASE))
        w->erase_background=true;
    return UPDATE_RECT_OK;
}
