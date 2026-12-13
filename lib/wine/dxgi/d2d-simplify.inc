/* SPDX-License-Identifier: LGPL-2.1-or-later */
static D2D1_POINT_2F path_transform(D2D1_POINT_2F p,const D2D1_MATRIX_3X2_F *m)
{
    if (!m) return p;
    return (D2D1_POINT_2F){p.x*m->_11+p.y*m->_21+m->_31,p.x*m->_12+p.y*m->_22+m->_32};
}
static D2D1_POINT_2F middle(D2D1_POINT_2F a,D2D1_POINT_2F b)
{ return (D2D1_POINT_2F){(a.x+b.x)*0.5f,(a.y+b.y)*0.5f}; }
static void path_flatten(simple_sink *sink,D2D1_POINT_2F a,D2D1_POINT_2F b,
        D2D1_POINT_2F c,D2D1_POINT_2F d,FLOAT tol,UINT depth)
{
    FLOAT x=a.x-2*b.x+c.x,y=a.y-2*b.y+c.y;
    FLOAT u=b.x-2*c.x+d.x,v=b.y-2*c.y+d.y;
    if (depth>=10 || (x*x+y*y<=tol && u*u+v*v<=tol)) {
        sink->lpVtbl->AddLines(sink,&d,1);
        return;
    }
    D2D1_POINT_2F ab=middle(a,b),bc=middle(b,c),cd=middle(c,d);
    D2D1_POINT_2F left=middle(ab,bc),right=middle(bc,cd),mid=middle(left,right);
    path_flatten(sink,a,ab,left,mid,tol,depth+1);
    path_flatten(sink,mid,right,cd,d,tol,depth+1);
}
#include "d2d-rect.inc"
static HRESULT simplify_parts(ID2D1Geometry *i,D2D1_GEOMETRY_SIMPLIFICATION_OPTION mode,
        const D2D1_MATRIX_3X2_F *m,FLOAT tolerance,simple_sink *s,UINT depth)
{
    if (!i || !s || depth>=32) return E_INVALIDARG;
    if (is_rectangle(i)) return emit_rect((void *)i,mode,m,tolerance,s,depth);
    if (i->lpVtbl==&group_vt.Base) {
        struct group *g=(void *)i;
        if (!depth) s->lpVtbl->SetFillMode(s,g->mode);
        for (UINT j=0;j<g->count;j++) {
            HRESULT hr=simplify_parts(g->children[j],mode,m,tolerance,s,depth+1);
            if (FAILED(hr)) return hr;
        }
        return S_OK;
    }
    if (i->lpVtbl!=&path_vt.Base) return E_NOTIMPL;
    struct path *p=(void *)i;
    if (!p->closed || FAILED(p->error)) return D2DERR_WRONG_STATE;
    if (!depth) s->lpVtbl->SetFillMode(s,p->mode);
    D2D1_POINT_2F last={0};
    for (UINT j=0;j<p->count;j++) {
        struct path_segment *a=&p->items[j];
        D2D1_POINT_2F pt=path_transform(a->points[0],m);
        if (a->type>=2) s->lpVtbl->SetSegmentFlags(s,a->flags);
        switch (a->type) {
        case 0:s->lpVtbl->BeginFigure(s,pt,a->flags);last=pt;break;
        case 1:s->lpVtbl->EndFigure(s,a->flags);break;
        case 2:s->lpVtbl->AddLines(s,&pt,1);last=pt;break;
        case 3:
        case 4: {
            D2D1_POINT_2F q=path_transform(a->points[1],m);
            D2D1_BEZIER_SEGMENT b={pt,q,path_transform(a->points[2],m)};
            if (a->type==4) {
                b.point1=(D2D1_POINT_2F){(last.x+2*pt.x)/3,(last.y+2*pt.y)/3};
                b.point2=(D2D1_POINT_2F){(q.x+2*pt.x)/3,(q.y+2*pt.y)/3};
                b.point3=q;
            }
            if (mode==D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES)
                path_flatten(s,last,b.point1,b.point2,b.point3,tolerance*tolerance,0);
            else s->lpVtbl->AddBeziers(s,&b,1);
            last=b.point3;
            break;
        }
        default:return E_NOTIMPL;
        }
    }
    return S_OK;
}
static HRESULT WINAPI simplify_path(ID2D1Geometry *i,D2D1_GEOMETRY_SIMPLIFICATION_OPTION mode,
        const D2D1_MATRIX_3X2_F *m,FLOAT tolerance,simple_sink *s)
{ return simplify_parts(i,mode,m,tolerance>0?tolerance:0.25f,s,0); }
