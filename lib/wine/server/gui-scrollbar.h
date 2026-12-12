/* Range, page, position and visibility rules from Wine win32u/scroll.c.
 * The browser paints the supported top-level bars and reports line/page hits.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct guest_scrollbar {
    int min,max,pos,page;
    unsigned disabled;
};

static struct window *scroll_window(unsigned tid,unsigned hwnd,unsigned bar)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (bar>SB_VERT || !current || !w || w->thread!=current || w->in_destroy ||
        is_desktop_window(w)) return NULL;
    return w;
}

static bool init_scrollbars(struct window *w)
{
    if (w->scrollbars) return true;
    w->scrollbars=calloc(2,sizeof(*w->scrollbars));
    if (!w->scrollbars) return false;
    w->scrollbars[0].max=w->scrollbars[1].max=100;
    return true;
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
    result[5]=s->min>=scrollbar_last_pos(s) ? ESB_DISABLE_BOTH : s->disabled;
    return 0;
}

EXPORT("setScrollState") unsigned set_scroll_state(unsigned tid,unsigned hwnd,unsigned bar,
                                                  unsigned mask,int min,int max,int page,int pos)
{
    struct window *w=scroll_window(tid,hwnd,bar);
    if (!w) return ERROR_INVALID_WINDOW_HANDLE;
    if (!(mask&SIF_ALL) || (mask&~(SIF_ALL|SIF_DISABLENOSCROLL|SIF_RETURNPREV)))
        return ERROR_INVALID_PARAMETER;
    if (!init_scrollbars(w)) return ERROR_NOT_ENOUGH_MEMORY;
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
            if (mask&SIF_DISABLENOSCROLL) s->disabled=ESB_DISABLE_BOTH;
            else if (changed) show=false;
        } else if (mask!=SIF_PAGE) {
            s->disabled=ESB_ENABLE_BOTH;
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

EXPORT("controlScrollState") unsigned control_scroll_state(unsigned tid,unsigned hwnd,unsigned bar,
                                                          unsigned action,unsigned value)
{
    if (bar!=SB_HORZ && bar!=SB_VERT && bar!=SB_BOTH) return ERROR_INVALID_PARAMETER;
    struct window *w=scroll_window(tid,hwnd,bar==SB_BOTH ? SB_HORZ : bar);
    if (!w) return ERROR_INVALID_WINDOW_HANDLE;
    result[0]=0;
    if (action==SCROLL_STATE_SHOW && value<=1) {
        const unsigned mask=bar==SB_BOTH ? WS_HSCROLL|WS_VSCROLL : bar==SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
        const unsigned changed=(w->shared->info.style.ws^(value ? mask : 0))&mask;
        if (!changed) return 0;
        if (!init_scrollbars(w)) return ERROR_NOT_ENOUGH_MEMORY;
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            shared->info.style.ws^=changed;
        } SHARED_WRITE_END;
        result[0]=(!!(changed&WS_HSCROLL))|((!!(changed&WS_VSCROLL))<<1);
    } else if (action==SCROLL_STATE_ENABLE && value<=ESB_DISABLE_BOTH) {
        if (!init_scrollbars(w)) return ERROR_NOT_ENOUGH_MEMORY;
        for (unsigned index=SB_HORZ;index<=SB_VERT;++index) {
            if (bar!=SB_BOTH && index!=bar) continue;
            if (w->scrollbars[index].disabled==value) continue;
            w->scrollbars[index].disabled=value;
            result[0]|=1u<<index;
        }
    } else return ERROR_INVALID_PARAMETER;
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
    const unsigned direction=(action==SB_LINEUP || action==SB_PAGEUP) ? ESB_DISABLE_UP : ESB_DISABLE_DOWN;
    if ((s->disabled&direction) || s->min>=scrollbar_last_pos(s)) return 0;
    const unsigned message=bar==SB_HORZ ? WM_HSCROLL : WM_VSCROLL;
    post_message(hwnd,message,action,0);
    post_message(hwnd,message,SB_ENDSCROLL,0);
    return 1;
}
