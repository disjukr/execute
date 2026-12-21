/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest DC evaluates the world matrix together with the current
 * window/viewport mapping in map_point, including after a RestoreDC. */
#ifndef MWT_SET
#define MWT_SET 4
#endif
#include "wine-world-transform.inc"

BOOL WINAPI ModifyWorldTransform(HDC hdc,const XFORM *xf,DWORD mode)
{
    return NtGdiModifyWorldTransform(hdc,xf,mode);
}
BOOL WINAPI SetWorldTransform(HDC hdc,const XFORM *xf)
{
    return NtGdiModifyWorldTransform(hdc,xf,MWT_SET);
}
BOOL WINAPI GetWorldTransform(HDC hdc,XFORM *xf)
{
    if (!xf) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    *xf=dc->xformWorld2Wnd;
    release_dc_ptr(dc);
    return TRUE;
}
BOOL WINAPI CombineTransform(XFORM *out,const XFORM *a,const XFORM *b)
{
    if (!out || !a || !b) return FALSE;
    combine_transform(out,a,b);
    return TRUE;
}
INT WINAPI SetGraphicsMode(HDC hdc,INT mode)
{
    if (mode!=GM_ADVANCED && mode!=GM_COMPATIBLE) return 0;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT previous=dc->attr->graphics_mode;
    dc->attr->graphics_mode=mode;
    release_dc_ptr(dc);
    return previous;
}

static BOOL world_identity(const XFORM *x)
{
    return x->eM11==1 && x->eM22==1 && !x->eM12 && !x->eM21 && !x->eDx && !x->eDy;
}
static BOOL world_round(double value,LONG *output)
{
    value+=0.5;
    if (!(value>=INT_MIN && value<(double)INT_MAX+1)) return FALSE;
    LONG rounded=(LONG)value;
    *output=rounded-(rounded>value);
    return TRUE;
}
static BOOL world_coordinates(const DC *dc,double x,double y,POINT *output,BOOL inverse)
{
    const DC_ATTR *a=dc->attr;
    const XFORM *xf=&dc->xformWorld2Wnd;
    double sx=(double)a->vport_ext.cx/a->wnd_ext.cx;
    double sy=(double)a->vport_ext.cy/a->wnd_ext.cy;
    double u,v;
    if (inverse) {
        double det=(double)xf->eM11*xf->eM22-(double)xf->eM12*xf->eM21;
        if (!det || !sx || !sy) return FALSE;
        x=(x-a->vport_org.x)/sx+a->wnd_org.x-xf->eDx;
        y=(y-a->vport_org.y)/sy+a->wnd_org.y-xf->eDy;
        u=(x*xf->eM22-y*xf->eM21)/det;
        v=(y*xf->eM11-x*xf->eM12)/det;
    } else {
        u=(x*xf->eM11+y*xf->eM21+xf->eDx-a->wnd_org.x)*sx+a->vport_org.x;
        v=(x*xf->eM12+y*xf->eM22+xf->eDy-a->wnd_org.y)*sy+a->vport_org.y;
    }
    return world_round(u,&output->x) && world_round(v,&output->y);
}
static BOOL world_point(const DC *dc,POINT input,POINT *output,BOOL inverse)
{
    return world_coordinates(dc,input.x,input.y,output,inverse);
}

COLORREF WINAPI SetDCBrushColor(HDC hdc,COLORREF color)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF prev=dc->attr->brush_color;
    if (color!=CLR_INVALID) dc->attr->brush_color=color;
    release_dc_ptr(dc);
    return prev;
}
COLORREF WINAPI GetDCBrushColor(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF result=dc->attr->brush_color;
    release_dc_ptr(dc);
    return result;
}
