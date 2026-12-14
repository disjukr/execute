/* A bound HDC can be a window or an offscreen bitmap. Copy just the
 * affected region through a top-down DIB and respect the DC's own clip. */
static HRESULT WINAPI bind_dc(ID2D1DCRenderTarget *iface,HDC dc,const RECT *rect)
{
    struct context *c=(void *)iface;
    if (!dc || !rect || rect->right<=rect->left || rect->bottom<=rect->top) return E_INVALIDARG;
    if (c->drawing) return D2DERR_WRONG_STATE;
    c->dc=dc;
    c->bounds=*rect;
    return S_OK;
}

static HRESULT WINAPI make_dc(ID2D1Factory *factory,const D2D1_RENDER_TARGET_PROPERTIES *props,
                              ID2D1DCRenderTarget **out)
{
    if (!out || !props) return E_INVALIDARG;
    *out=NULL;
    if (props->pixelFormat.format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        (props->pixelFormat.alphaMode!=D2D1_ALPHA_MODE_IGNORE &&
         props->pixelFormat.alphaMode!=D2D1_ALPHA_MODE_PREMULTIPLIED)) return D2DERR_UNSUPPORTED_PIXEL_FORMAT;
    struct context *c=allocate(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->iface.lpVtbl=(const ID2D1DeviceContextVtbl *)&dc_vt;
    c->renderer.lpVtbl=&renderer_vt;
    c->refs=1;
    c->identity._11=c->identity._22=1;
    c->dpi_x=props->dpiX ? props->dpiX : 96;
    c->dpi_y=props->dpiY ? props->dpiY : 96;
    c->dc_alpha=props->pixelFormat.alphaMode;
    *out=(ID2D1DCRenderTarget *)c;
    return S_OK;
}

static BYTE dc_byte(float value)
{
    return !(value>0) ? 0 : value>=1 ? 255 : (BYTE)(value*255+.5f);
}

BOOL WINAPI ExecuteDxgiPaintDib(BYTE *,UINT,UINT,const void *,UINT);

/* The graphics bridge accepts packed uploads up to 128x128. Reuse the
 * original coverage packet and move its origin for each clipped tile. */
static BOOL dc_glyph_tile(BYTE *bits,LONG stride,LONG w,LONG h,BOOL opaque,
                          struct packet *p,UINT n,LONG x,LONG y)
{
    BYTE *tile=allocate(w*h*4);
    if (!tile) return FALSE;
    for (LONG j=0;j<h;j++) {
        memcpy(tile+j*w*4,bits+j*stride*4,w*4);
        if (opaque) for (LONG i=0;i<w;i++) tile[(j*w+i)*4+3]=255;
    }
    FLOAT px=p->x,py=p->y;
    p->x=x;
    p->y=y;
    BOOL ok=ExecuteDxgiPaintDib(tile,w,h,p,sizeof(*p)+n);
    p->x=px;
    p->y=py;
    if (ok) for (LONG j=0;j<h;j++) memcpy(bits+j*stride*4,tile+j*w*4,w*4);
    dispose(tile);
    return ok;
}

#include "../../process/raster.h"
unsigned GuiRequest(HWND,unsigned,unsigned,const void *);

static HRESULT dc_paint(struct context *c,struct packet *p,UINT n,BOOL replace)
{
    if (!c->dc) return D2DERR_WRONG_STATE;
    if (!(p->x>=-65536 && p->x<=65536 && p->y>=-65536 && p->y<=65536 &&
        p->w>=0 && p->w<=65536 && p->h>=0 && p->h<=65536)) return E_INVALIDARG;
    int x=(int)p->x,y=(int)p->y,pitch=(int)p->w;
    if (n && (UINT64)pitch*(UINT)p->h!=n) return E_INVALIDARG;
    LONG left=max(0,x),top=max(0,y);
    LONG w=min((LONGLONG)c->bounds.right-c->bounds.left,x+pitch)-left;
    LONG h=min((LONGLONG)c->bounds.bottom-c->bounds.top,y+(int)p->h)-top;
    if (w<=0 || h<=0) return S_OK;
    if ((UINT64)w*h>16777216) return E_OUTOFMEMORY;
    HDC tmp=CreateCompatibleDC(c->dc);
    if (!tmp) return E_FAIL;
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB}};
    BYTE *bits=NULL;
    HBITMAP bmp=CreateDIBSection(tmp,&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    HGDIOBJ old=bmp ? SelectObject(tmp,bmp) : NULL;
    HRESULT hr=E_FAIL;
    LONG dx=c->bounds.left+left,dy=c->bounds.top+top;
    if (old && old!=HGDI_ERROR) {
        BYTE color[]={dc_byte(p->color.b),dc_byte(p->color.g),dc_byte(p->color.r),255};
        UINT alpha=dc_byte(p->color.a);
        if (replace || (!n && alpha==255) || BitBlt(tmp,0,0,w,h,c->dc,dx,dy,SRCCOPY)) {
            struct raster_solid solid={bits,(UINT)w*h,{color[0],color[1],color[2],255},
                alpha,replace,c->dc_alpha==D2D1_ALPHA_MODE_IGNORE};
            if (n || !GuiRequest(NULL,EXECUTE_RASTER_REQUEST,RASTER_SOLID,&solid)) {
                for (LONG ty=0;ty<h;ty+=128) for (LONG tx=0;tx<w;tx+=128) {
                    LONG tw=min(128,w-tx),th=min(128,h-ty);
                    if (n && dc_glyph_tile(bits+4*(ty*w+tx),w,tw,th,c->dc_alpha==D2D1_ALPHA_MODE_IGNORE,
                                           p,n,x-left-tx,y-top-ty)) continue;
                    for (LONG j=ty;j<ty+th;j++) for (LONG i=tx;i<tx+tw;i++) {
                        BYTE *dst=bits+4*(j*w+i);
                        UINT a=n ? (alpha*p->mask[(j+top-y)*pitch+i+left-x]+127)/255 : alpha;
                        for (int k=0;k<4;k++)
                            dst[k]=(color[k]*a+(replace ? 0 : dst[k]*(255-a))+127)/255;
                        if (c->dc_alpha==D2D1_ALPHA_MODE_IGNORE) dst[3]=255;
                    }
                }
            }
            if (BitBlt(c->dc,dx,dy,w,h,tmp,0,0,SRCCOPY)) hr=S_OK;
        }
        SelectObject(tmp,old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(tmp);
    return hr;
}
