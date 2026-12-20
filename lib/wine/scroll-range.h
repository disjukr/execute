/* Range and page rules shared by non-client bars and ScrollBar controls.
 * Based on Wine win32u/scroll.c. SPDX-License-Identifier: LGPL-2.1-or-later */
struct guest_scrollbar {
    int min,max,pos,page;
    unsigned disabled;
};

static int scrollbar_last_pos(const struct guest_scrollbar *s)
{
    return s->max-(s->page>1 ? s->page-1 : 0);
}

static void update_scroll_range(struct guest_scrollbar *s,unsigned mask,int min,int max,int page,int pos)
{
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
}
