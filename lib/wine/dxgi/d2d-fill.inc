/* SPDX-License-Identifier: LGPL-2.1-or-later */
static HRESULT flatten_geometry(ID2D1Geometry *geometry,const D2D1_MATRIX_3X2_F *m,
        struct path *p,D2D1_RECT_F *bounds)
{
    p->sink.lpVtbl=&sink_vt;
    simple_sink *sink=(void *)&p->sink;
    HRESULT hr=simplify_path(geometry,D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,m,.0625f,sink);
    if (FAILED(hr) || FAILED(hr=path_close(sink))) return hr;
    *bounds=(D2D1_RECT_F){FLT_MAX,FLT_MAX,-FLT_MAX,-FLT_MAX};
    for (UINT j=0;j<p->count;j++) {
        if (p->items[j].type==1) continue;
        D2D1_POINT_2F v=p->items[j].points[0];
        bounds->left=min(bounds->left,v.x);
        bounds->top=min(bounds->top,v.y);
        bounds->right=max(bounds->right,v.x);
        bounds->bottom=max(bounds->bottom,v.y);
    }
    return S_OK;
}
static HRESULT WINAPI geometry_bounds(ID2D1Geometry *i,const D2D1_MATRIX_3X2_F *m,D2D1_RECT_F *out)
{
    if (!out) return E_INVALIDARG;
    struct path p={0};
    HRESULT hr=flatten_geometry(i,m,&p,out);
    if (p.items) dispose(p.items);
    return hr;
}

/* Integrate horizontal spans at four vertical samples per pixel. */
struct crossing {FLOAT x; INT winding;};
static void fill_row(const struct path *p,struct crossing *edges,BYTE *row,INT left,INT width,FLOAT y)
{
    D2D1_POINT_2F start={0},a={0};
    UINT n=0;
    BOOL filled=FALSE;
    for (UINT j=0;j<p->count;j++) {
        const struct path_segment *item=p->items+j;
        if (!item->type) {
            start=a=item->points[0];
            filled=item->flags==D2D1_FIGURE_BEGIN_FILLED;
            continue;
        }
        if (!filled) continue;
        D2D1_POINT_2F b=item->type==1?start:item->points[0];
        if ((a.y>y)!=(b.y>y)) {
            FLOAT x=a.x+(y-a.y)*(b.x-a.x)/(b.y-a.y)-left;
            UINT k=n++;
            while (k && edges[k-1].x>x) {edges[k]=edges[k-1];--k;}
            edges[k]=(struct crossing){x,b.y>a.y?1:-1};
        }
        a=b;
    }
    INT winding=0;
    for (UINT j=0;j+1<n;j++) {
        winding+=edges[j].winding;
        if (!(p->mode==D2D1_FILL_MODE_ALTERNATE?winding&1:winding)) continue;
        FLOAT l=max(0,edges[j].x),r=min(width,edges[j+1].x);
        if (!(l<r)) continue;
        for (INT x=(INT)l;x<r;x++) {
            int alpha=(int)((min(x+1,r)-max(x,l))*63.75f+.5f);
            row[x]=min(255,row[x]+alpha);
        }
    }
}
static void WINAPI fill_geometry(ID2D1RenderTarget *rt,ID2D1Geometry *g,ID2D1Brush *brush,ID2D1Brush *opacity)
{
    struct context *c=(void *)rt;
    if (FAILED(c->error)) return;
    if (opacity) {c->error=E_NOTIMPL;return;}
    struct path p={0};
    D2D1_RECT_F bounds;
    D2D1_MATRIX_3X2_F m=c->identity;
    m._31=m._32=0; /* paint applies the translation. */
    c->error=flatten_geometry(g,&m,&p,&bounds);
    if (SUCCEEDED(c->error) && bounds.left<bounds.right && bounds.top<bounds.bottom) {
        if (bounds.left< -65536 || bounds.top< -65536 || bounds.right>65536 || bounds.bottom>65536) {
            c->error=E_INVALIDARG;
            goto done;
        }
        INT l=(INT)bounds.left-(bounds.left<(INT)bounds.left);
        INT t=(INT)bounds.top-(bounds.top<(INT)bounds.top);
        INT w=(INT)bounds.right+(bounds.right>(INT)bounds.right)-l;
        INT h=(INT)bounds.bottom+(bounds.bottom>(INT)bounds.bottom)-t;
        if (w>2048 || h>2048 || w<=0 || h<=0) {c->error=E_INVALIDARG;goto done;}
        struct crossing *edges=allocate(p.count*sizeof(*edges));
        INT rows=min(h,(65536-sizeof(struct packet))/w);
        struct packet *packet=allocate(sizeof(*packet)+rows*w);
        if (!edges || !packet) c->error=E_OUTOFMEMORY;
        for (INT y=0;y<h && SUCCEEDED(c->error);y+=rows) {
            INT count=min(rows,h-y);
            packet->x=l;packet->y=t+y;packet->w=w;packet->h=count;
            for (INT j=0;j<count*w;j++) packet->mask[j]=0;
            for (INT j=0;j<count;j++)
                for (UINT k=0;k<4;k++) fill_row(&p,edges,packet->mask+j*w,l,w,t+y+j+(k+.5f)*.25f);
            c->error=paint(c,brush,packet,count*w);
        }
        if (edges) dispose(edges);
        if (packet) dispose(packet);
    }
done:
    if (p.items) dispose(p.items);
}

#include "d2d-stroke.inc"

/* Build the stroke in local coordinates so that the target transform also
 * scales its width. Nonzero winding avoids double blending at joins. */
static HRESULT stroke_outline(ID2D1Geometry *g,FLOAT width,ID2D1StrokeStyle *style,struct path *out)
{
    if (!g || !__builtin_isfinite(width) || width<0) return E_INVALIDARG;
    struct dash_cursor initial={0},dashes={0};
    struct path p={0};
    out->iface.lpVtbl=&path_vt;
    out->mode=D2D1_FILL_MODE_WINDING;
    simple_sink *s=(void *)&out->sink;
    HRESULT hr;
    D2D1_RECT_F bounds;
    D2D1_POINT_2F start={0},a={0};
    hr=begin_dashes(style,&initial);
    if (FAILED(hr)) return hr;
    hr=flatten_geometry(g,NULL,&p,&bounds);
    for (UINT j=0;SUCCEEDED(hr) && j<p.count;j++) {
        const struct path_segment *v=p.items+j;
        if (!v->type) {start=a=v->points[0];dashes=initial;continue;}
        if (v->type==1 && v->flags==D2D1_FIGURE_END_OPEN) continue;
        D2D1_POINT_2F b=v->type==1?start:v->points[0];
        if (v->type==1 || !(v->flags&D2D1_PATH_SEGMENT_FORCE_UNSTROKED)) {
            BOOL last=j+1<p.count && p.items[j+1].type==1 && p.items[j+1].flags==D2D1_FIGURE_END_OPEN;
            hr=stroke_segment(out,a,b,width,&dashes,j && !p.items[j-1].type,last);
        }
        a=b;
    }
    if (SUCCEEDED(hr)) hr=path_close(s);
    if (p.items) dispose(p.items);
    return hr;
}

static HRESULT WINAPI widened_bounds(ID2D1Geometry *g,FLOAT width,ID2D1StrokeStyle *style,
        const D2D1_MATRIX_3X2_F *matrix,FLOAT tolerance,D2D1_RECT_F *bounds)
{
    if (!bounds) return E_INVALIDARG;
    if (!width) return geometry_bounds(g,matrix,bounds);
    struct path out={0};
    HRESULT hr=stroke_outline(g,width,style,&out);
    if (SUCCEEDED(hr)) hr=geometry_bounds((ID2D1Geometry *)&out,matrix,bounds);
    if (out.items) dispose(out.items);
    return hr;
}

static void WINAPI draw_geometry(ID2D1RenderTarget *rt,ID2D1Geometry *g,ID2D1Brush *brush,
        FLOAT width,ID2D1StrokeStyle *style)
{
    struct context *c=(void *)rt;
    if (FAILED(c->error) || width<=0) return;
    struct path out={0};
    c->error=stroke_outline(g,width,style,&out);
    if (SUCCEEDED(c->error)) fill_geometry(rt,(void *)&out,brush,NULL);
    if (out.items) dispose(out.items);
}

/* Wine draws lines as a single open figure. Feed its one segment directly
 * into the same stroker as DrawGeometry without a second flattening pass. */
static void WINAPI draw_line(ID2D1RenderTarget *rt,D2D1_POINT_2F a,D2D1_POINT_2F b,
                             ID2D1Brush *brush,FLOAT width,ID2D1StrokeStyle *style)
{
    struct context *c=(void *)rt;
    if (FAILED(c->error) || width<=0) return;
    if (!__builtin_isfinite(width)) {c->error=E_INVALIDARG;return;}
    struct path out={0};
    out.iface.lpVtbl=&path_vt;
    out.mode=D2D1_FILL_MODE_WINDING;
    struct dash_cursor dashes={0};
    c->error=begin_dashes(style,&dashes);
    if (SUCCEEDED(c->error)) c->error=stroke_segment(&out,a,b,width,&dashes,TRUE,TRUE);
    if (SUCCEEDED(c->error) && out.count) {
        c->error=path_close((simple_sink *)&out.sink);
        if (SUCCEEDED(c->error)) fill_geometry(rt,(void *)&out,brush,NULL);
    }
    if (out.items) dispose(out.items);
}

/* A convex outer contour containing a second contour can be cut out
 * using alternate fill. Check the flattened edges before emitting either. */
static BOOL contains_contour(const struct path *outer,const struct path *inner)
{
    if (outer->figures!=1 || inner->figures!=1 || outer->count<4 || inner->count<2 ||
        outer->items[0].flags || inner->items[0].flags || outer->count>2048 || inner->count>2048) return FALSE;
    INT side=0;
    for (UINT j=0;j<outer->count-1;j++) {
        D2D1_POINT_2F a=outer->items[j].points[0],b=outer->items[(j+1)%(outer->count-1)].points[0];
        FLOAT x=b.x-a.x,y=b.y-a.y;
        FLOAT epsilon=(__builtin_fabsf(x)+__builtin_fabsf(y))*.001f;
        for (unsigned k=0;k<2;k++) {
            const struct path *p=k?inner:outer;
            for (UINT l=0;l<p->count-1;l++) {
                D2D1_POINT_2F q=p->items[l].points[0];
                FLOAT d=x*(q.y-a.y)-y*(q.x-a.x);
                if (__builtin_fabsf(d)<=epsilon) continue;
                INT direction=d>0?1:-1;
                if (side && direction!=side) return FALSE;
                side=direction;
            }
        }
    }
    return side!=0;
}
static HRESULT WINAPI combine_geometry(ID2D1Geometry *i,ID2D1Geometry *other,D2D1_COMBINE_MODE mode,
        const D2D1_MATRIX_3X2_F *m,FLOAT tolerance,simple_sink *s)
{
    if (!other || !s || mode>D2D1_COMBINE_MODE_EXCLUDE) return E_INVALIDARG;
    struct path a={0},b={0};
    D2D1_RECT_F bounds;
    HRESULT hr=flatten_geometry(i,NULL,&a,&bounds);
    if (SUCCEEDED(hr)) hr=flatten_geometry(other,m,&b,&bounds);
    if (SUCCEEDED(hr)) {
        BOOL ab=contains_contour(&a,&b),ba=contains_contour(&b,&a);
        BOOL first=FALSE,second=FALSE;
        if (!ab && !ba) hr=E_NOTIMPL;
        else if (mode==D2D1_COMBINE_MODE_UNION) {first=ab;second=!ab;}
        else if (mode==D2D1_COMBINE_MODE_INTERSECT) {first=ba;second=!ba;}
        else if (!ba || (!ab && mode==D2D1_COMBINE_MODE_XOR)) first=second=TRUE;
        if (first || second) s->lpVtbl->SetFillMode(s,D2D1_FILL_MODE_ALTERNATE);
        FLOAT tol=tolerance>0?tolerance:.25f;
        if (first) hr=simplify_parts(i,0,NULL,tol,s,1);
        if (second && SUCCEEDED(hr)) hr=simplify_parts(other,0,m,tol,s,1);
    }
    if (a.items) dispose(a.items);
    if (b.items) dispose(b.items);
    return hr;
}
