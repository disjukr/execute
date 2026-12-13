/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Retain segments for consumers that stream a path to their own sink. */
struct path_segment {
    UINT type,flags;
    D2D1_POINT_2F points[3];
    D2D1_ARC_SEGMENT arc;
};
struct path {
    ID2D1PathGeometry iface;
    LONG refs;
    ID2D1Factory *owner;
    ID2D1GeometrySink sink;
    HRESULT error;
    UINT mode,flags,count,figures,segments,capacity;
    BOOL opened,started,closed;
    struct path_segment *items;
};
static const ID2D1PathGeometryVtbl path_vt;
static struct path *sink_path(void *i) {return CONTAINING_RECORD(i,struct path,sink);}
static HRESULT WINAPI path_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Geometry) &&
        !equal(iid,&IID_ID2D1Resource) && !equal(iid,&IID_ID2D1PathGeometry)) return E_NOINTERFACE;
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI path_release(IUnknown *i)
{
    struct path *p=(void *)i;
    ULONG n=InterlockedDecrement(&p->refs);
    if (!n) {
        IUnknown_Release((IUnknown *)p->owner);
        if (p->items) dispose(p->items);
        dispose(p);
    }
    return n;
}
static HRESULT WINAPI sink_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1SimplifiedGeometrySink) &&
        !equal(iid,&IID_ID2D1GeometrySink)) return E_NOINTERFACE;
    *out=i;
    retain((IUnknown *)sink_path(i));
    return S_OK;
}
static ULONG WINAPI sink_retain(IUnknown *i) {return retain((IUnknown *)sink_path(i));}
static ULONG WINAPI sink_release(IUnknown *i) {return path_release((IUnknown *)sink_path(i));}
static void append_segment(struct path *p,struct path_segment segment)
{
    if (FAILED(p->error)) return;
    if (p->closed || (segment.type==0)==p->started) {p->error=D2DERR_WRONG_STATE;return;}
    if (p->count==p->capacity) {
        if (p->capacity>=65536) {p->error=E_OUTOFMEMORY;return;}
        UINT n=p->capacity?2*p->capacity:32;
        struct path_segment *next=allocate(n*sizeof(*next));
        if (!next) {p->error=E_OUTOFMEMORY;return;}
        if (p->items) {
            for (UINT j=0;j<p->count;j++) next[j]=p->items[j];
            dispose(p->items);
        }
        p->items=next;
        p->capacity=n;
    }
    if (segment.type==0) {p->figures++;p->started=TRUE;}
    else if (segment.type==1) {p->started=FALSE;p->segments+=segment.flags==D2D1_FIGURE_END_CLOSED;}
    else {p->segments++;segment.flags=p->flags;}
    p->items[p->count++]=segment;
}
typedef ID2D1SimplifiedGeometrySink simple_sink;
typedef ID2D1GeometrySink full_sink;
static void WINAPI path_mode(simple_sink *i,D2D1_FILL_MODE mode) {sink_path(i)->mode=mode;}
static void WINAPI path_flags(simple_sink *i,D2D1_PATH_SEGMENT flags) {sink_path(i)->flags=flags;}
static void WINAPI path_start(simple_sink *i,D2D1_POINT_2F point,D2D1_FIGURE_BEGIN begin)
{ append_segment(sink_path(i),(struct path_segment){0,begin,{point}}); }
static void WINAPI path_end(simple_sink *i,D2D1_FIGURE_END end)
{ append_segment(sink_path(i),(struct path_segment){1,end}); }
static void WINAPI path_line(full_sink *i,D2D1_POINT_2F p)
{ append_segment(sink_path(i),(struct path_segment){2,0,{p}}); }
static void WINAPI path_cubic(full_sink *i,const D2D1_BEZIER_SEGMENT *s)
{ append_segment(sink_path(i),(struct path_segment){3,0,{s->point1,s->point2,s->point3}}); }
static void WINAPI path_quad(full_sink *i,const D2D1_QUADRATIC_BEZIER_SEGMENT *s)
{ append_segment(sink_path(i),(struct path_segment){4,0,{s->point1,s->point2}}); }
static void WINAPI path_arc(full_sink *i,const D2D1_ARC_SEGMENT *s)
{ append_segment(sink_path(i),(struct path_segment){.type=5,.arc=*s}); }
static void WINAPI path_lines(simple_sink *i,const D2D1_POINT_2F *p,UINT n)
{ for (UINT j=0;j<n;j++) path_line((full_sink *)i,p[j]); }
static void WINAPI path_cubics(simple_sink *i,const D2D1_BEZIER_SEGMENT *p,UINT n)
{ for (UINT j=0;j<n;j++) path_cubic((full_sink *)i,p+j); }
static void WINAPI path_quads(full_sink *i,const D2D1_QUADRATIC_BEZIER_SEGMENT *p,UINT n)
{ for (UINT j=0;j<n;j++) path_quad(i,p+j); }
static HRESULT WINAPI path_close(simple_sink *i)
{
    struct path *p=sink_path(i);
    if (p->closed || p->started) return D2DERR_WRONG_STATE;
    p->closed=TRUE;
    return p->error;
}
static const ID2D1GeometrySinkVtbl sink_vt={
    {{sink_query,sink_retain,sink_release},path_mode,path_flags,path_start,path_lines,path_cubics,path_end,path_close},
    path_line,path_cubic,path_quad,path_quads,path_arc
};
static HRESULT WINAPI path_open(ID2D1PathGeometry *i,full_sink **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct path *p=(void *)i;
    if (p->opened) return D2DERR_WRONG_STATE;
    p->opened=TRUE;
    *out=&p->sink;
    retain((IUnknown *)p);
    return S_OK;
}
static HRESULT WINAPI count_figures(ID2D1PathGeometry *i,UINT *n)
{ if (!n) return E_POINTER; *n=((struct path *)i)->figures;return S_OK; }
static HRESULT WINAPI count_segments(ID2D1PathGeometry *i,UINT *n)
{ if (!n) return E_POINTER; *n=((struct path *)i)->segments;return S_OK; }
static HRESULT WINAPI path_stream(ID2D1PathGeometry *i,full_sink *sink)
{
    struct path *p=(void *)i;
    if (!p->closed || FAILED(p->error)) return D2DERR_WRONG_STATE;
    if (!sink) return E_INVALIDARG;
    simple_sink *s=(simple_sink *)sink;
    s->lpVtbl->SetFillMode(s,p->mode);
    for (UINT j=0;j<p->count;j++) {
        struct path_segment *a=&p->items[j];
        if (a->type>=2) s->lpVtbl->SetSegmentFlags(s,a->flags);
        switch (a->type) {
            case 0:s->lpVtbl->BeginFigure(s,a->points[0],a->flags);break;
            case 1:s->lpVtbl->EndFigure(s,a->flags);break;
            case 2:sink->lpVtbl->AddLine(sink,a->points[0]);break;
            case 3:sink->lpVtbl->AddBezier(sink,(const D2D1_BEZIER_SEGMENT *)a->points);break;
            case 4:sink->lpVtbl->AddQuadraticBezier(sink,(const D2D1_QUADRATIC_BEZIER_SEGMENT *)a->points);break;
            case 5:sink->lpVtbl->AddArc(sink,&a->arc);break;
        }
    }
    return S_OK;
}
static HRESULT WINAPI make_path(ID2D1Factory *owner,ID2D1PathGeometry **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct path *p=allocate(sizeof(*p));
    if (!p) return E_OUTOFMEMORY;
    p->iface.lpVtbl=&path_vt;
    p->sink.lpVtbl=&sink_vt;
    p->refs=1;
    p->owner=owner;
    IUnknown_AddRef((IUnknown *)owner);
    *out=&p->iface;
    return S_OK;
}
