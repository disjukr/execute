/* Range, page, position and visibility rules from Wine win32u/scroll.c.
 * The browser paints the supported top-level bars and reports line/page hits.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct guest_scrollbar {
    int min,max,pos,page;
    bool disabled;
};

static struct window *scroll_window(unsigned tid,unsigned hwnd,unsigned bar)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (bar>SB_VERT || !current || !w || w->thread!=current || w->in_destroy ||
        !display_desktop || w->parent!=display_desktop->top_window || !w->frame_recorded) return NULL;
    return w;
}

static int scrollbar_last_pos(const struct guest_scrollbar *s)
{
    return s->max-(s->page>1 ? s->page-1 : 0);
}

EXPORT("getScrollState") unsigned get_scroll_state(unsigned tid,unsigned hwnd,unsigned bar)
{
    struct window *w=scroll_window(tid,hwnd,bar);
    if (!w) return ERROR_INVALID_WINDOW_HANDLE;
    const unsigned bit=bar==SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
    const struct guest_scrollbar initial={.max=100};
    const struct guest_scrollbar *s=w->scrollbars ? &w->scrollbars[bar] : &initial;
    if (!w->scrollbars && !(w->shared->info.style.ws&bit)) return ERROR_NO_SCROLLBARS;
    result[0]=s->min;
    result[1]=s->max;
    result[2]=s->page;
    result[3]=s->pos;
    result[4]=!!(w->shared->info.style.ws&bit);
    result[5]=s->disabled || s->min>=scrollbar_last_pos(s);
    return 0;
}

EXPORT("setScrollState") unsigned set_scroll_state(unsigned tid,unsigned hwnd,unsigned bar,
                                                  unsigned mask,int min,int max,int page,int pos)
{
    struct window *w=scroll_window(tid,hwnd,bar);
    if (!w) return ERROR_INVALID_WINDOW_HANDLE;
    if (!(mask&SIF_ALL) || (mask&~(SIF_ALL|SIF_DISABLENOSCROLL|SIF_RETURNPREV)))
        return ERROR_INVALID_PARAMETER;
    if (!w->scrollbars) {
        w->scrollbars=calloc(2,sizeof(*w->scrollbars));
        if (!w->scrollbars) return ERROR_NOT_ENOUGH_MEMORY;
        w->scrollbars[0].max=w->scrollbars[1].max=100;
    }
    struct guest_scrollbar *s=&w->scrollbars[bar];
    const struct guest_scrollbar previous=*s;
    if (mask&SIF_RANGE) {
        if (min>max || (int64_t)max-min>INT_MAX) min=max=0;
        s->min=min;
        s->max=max;
    }
    if (mask&SIF_PAGE) s->page=page;
    if (mask&SIF_POS) s->pos=pos;
    if (s->page<0) s->page=0;
    const int64_t range=(int64_t)s->max-s->min+1;
    if (s->page>range) s->page=range;
    const int last=scrollbar_last_pos(s);
    if (s->pos<s->min) s->pos=s->min;
    else if (s->pos>last) s->pos=last;

    const unsigned bit=bar==SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
    const bool visible=!!(w->shared->info.style.ws&bit);
    bool show=visible;
    const bool changed=previous.min!=s->min || previous.max!=s->max ||
        previous.page!=s->page || previous.pos!=s->pos;
    if (mask&(SIF_RANGE|SIF_PAGE|SIF_DISABLENOSCROLL)) {
        if (s->min>=last) {
            if (mask&SIF_DISABLENOSCROLL) s->disabled=true;
            else if (changed) show=false;
        } else if (mask!=SIF_PAGE) {
            s->disabled=false;
            if (changed) show=true;
        }
    }
    if (show!=visible) {
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            if (show) shared->info.style.ws|=bit;
            else shared->info.style.ws&=~bit;
        } SHARED_WRITE_END;
    }
    result[0]=(mask&SIF_RETURNPREV) ? previous.pos : s->pos;
    result[1]=show!=visible;
    return 0;
}

EXPORT("scrollbarHit") int scrollbar_hit(unsigned tid,unsigned hwnd,unsigned bar,unsigned action)
{
    struct window *w=scroll_window(tid,hwnd,bar);
    if (!w || !is_visible(w) || !window_input_enabled(w) ||
        action>SB_PAGEDOWN || !(w->shared->info.style.ws&(bar==SB_HORZ ? WS_HSCROLL : WS_VSCROLL)))
        return 0;
    const struct guest_scrollbar initial={.max=100};
    const struct guest_scrollbar *s=w->scrollbars ? &w->scrollbars[bar] : &initial;
    if (s->disabled || s->min>=scrollbar_last_pos(s)) return 0;
    const unsigned message=bar==SB_HORZ ? WM_HSCROLL : WM_VSCROLL;
    post_message(hwnd,message,action,0);
    post_message(hwnd,message,SB_ENDSCROLL,0);
    return 1;
}
