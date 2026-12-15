/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine owns the stroke descriptors and expands the predefined dash tables.
 * Turn the visible spans into one winding mask before handing it to WebGPU. */
struct dash_cursor {
    const struct d2d_stroke_style *style;
    UINT index;
    BOOL ink,empty;
    double left;
};

static void advance_dash(struct dash_cursor *d)
{
    if (++d->index==d->style->dash_count) d->index=0;
    d->ink=!d->ink;
    d->left=d->style->dashes[d->index];
}

static HRESULT begin_dashes(ID2D1StrokeStyle *iface,struct dash_cursor *d)
{
    if (!iface) return S_OK;
    if ((const void *)iface->lpVtbl!=&d2d_stroke_style_vtbl) return D2DERR_WRONG_FACTORY;
    const struct d2d_stroke_style *style=impl_from_ID2D1StrokeStyle1((void *)iface);
    d->style=style;
    if (!style->dash_count) return S_OK;
    double period=0;
    d->empty=!(style->dash_count&1) && style->desc.dashCap==D2D1_CAP_STYLE_FLAT;
    for (UINT i=0;i<style->dash_count;i++) {
        const float v=style->dashes[i];
        if (!__builtin_isfinite(v) || v<0) return E_INVALIDARG;
        if (!(i&1) && v>0) d->empty=FALSE;
        period+=v;
    }
    if (period==0 || !__builtin_isfinite(style->desc.dashOffset)) return E_INVALIDARG;
    // An odd number of entries swaps ink and gap on the next repetition.
    if (style->dash_count&1) period*=2;
    double offset=style->desc.dashOffset;
    if (offset<0 || offset>=period) {
        offset=fmod(offset,period);
        if (offset<0) offset+=period;
    }
    d->ink=TRUE;
    d->left=style->dashes[0];
    while (offset>0 && offset>=d->left) {
        offset-=d->left;
        advance_dash(d);
    }
    d->left-=offset;
    return S_OK;
}

static void stroke_cap(full_sink *sink,D2D1_POINT_2F p,FLOAT x,FLOAT y,D2D1_CAP_STYLE cap)
{
    const D2D1_POINT_2F end={p.x-x,p.y-y};
    const D2D1_POINT_2F apex={p.x-y,p.y+x};
    if (cap==D2D1_CAP_STYLE_ROUND) {
        const FLOAT k=.55228475f;
        path_cubic(sink,&(D2D1_BEZIER_SEGMENT){{p.x+x-k*y,p.y+y+k*x},{apex.x+k*x,apex.y+k*y},apex});
        path_cubic(sink,&(D2D1_BEZIER_SEGMENT){{apex.x-k*x,apex.y-k*y},{end.x-k*y,end.y+k*x},end});
        return;
    }
    if (cap==D2D1_CAP_STYLE_SQUARE) {
        path_line(sink,(D2D1_POINT_2F){apex.x+x,apex.y+y});
        path_line(sink,(D2D1_POINT_2F){apex.x-x,apex.y-y});
    } else if (cap==D2D1_CAP_STYLE_TRIANGLE) path_line(sink,apex);
    path_line(sink,end);
}

static void stroke_span(struct path *out,D2D1_POINT_2F a,D2D1_POINT_2F b,FLOAT dx,FLOAT dy,
                        D2D1_CAP_STYLE start,D2D1_CAP_STYLE end)
{
    simple_sink *s=(void *)&out->sink;
    path_start(s,(D2D1_POINT_2F){a.x+dx,a.y+dy},D2D1_FIGURE_BEGIN_FILLED);
    stroke_cap(&out->sink,a,dx,dy,start);
    path_line(&out->sink,(D2D1_POINT_2F){b.x-dx,b.y-dy});
    stroke_cap(&out->sink,b,-dx,-dy,end);
    path_end(s,D2D1_FIGURE_END_CLOSED);
}

static HRESULT stroke_segment(struct path *out,D2D1_POINT_2F a,D2D1_POINT_2F b,FLOAT width,
                              struct dash_cursor *d,BOOL first,BOOL last)
{
    FLOAT x=b.x-a.x,y=b.y-a.y,len=__builtin_sqrtf(x*x+y*y);
    if (!__builtin_isfinite(len)) return E_INVALIDARG;
    if (!len || !width || d->empty) return S_OK;
    const FLOAT dx=-y*width/(2*len),dy=x*width/(2*len);
    const struct d2d_stroke_style *style=d->style;
    D2D1_CAP_STYLE start=style && first ? style->desc.startCap : D2D1_CAP_STYLE_FLAT;
    D2D1_CAP_STYLE end=style && last ? style->desc.endCap : D2D1_CAP_STYLE_FLAT;
    if (!style || !style->dash_count) {
        stroke_span(out,a,b,dx,dy,start,end);
        return out->error;
    }
    const double length=(double)len/width;
    const D2D1_CAP_STYLE cap=style->desc.dashCap;
    for (double pos=0;pos<length;) {
        const double n=min(length-pos,d->left);
        if (n>0 && pos+n==pos) return E_INVALIDARG;
        if (d->ink && (n>0 || cap!=D2D1_CAP_STYLE_FLAT)) {
            double t=pos/length,u=(pos+n)/length;
            stroke_span(out,(D2D1_POINT_2F){a.x+x*t,a.y+y*t},(D2D1_POINT_2F){a.x+x*u,a.y+y*u},dx,dy,
                        first && !pos && n ? start : cap,last && pos+n>=length ? end : cap);
            if (FAILED(out->error)) return out->error;
        }
        pos+=n;
        d->left-=n;
        if (d->left<=0) advance_dash(d);
    }
    return S_OK;
}
