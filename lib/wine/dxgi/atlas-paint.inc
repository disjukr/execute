/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Retain the source coverage for the native composition channel. Its scene
 * encoder extracts small A8 tiles for the WebGPU nine-grid shader, without
 * reading back an entire GPU atlas. */
static BYTE channel_byte(float v) {return v>=1?255:v>0?(BYTE)(255*v+0.5f):0;}
static HRESULT atlas_paint(struct browser_surface *s,const void *bytes,UINT size,UINT command)
{
    const float *p=bytes;
    BOOL clear=size==16;
    if (!clear && (size<32 || command==23)) return E_NOTIMPL;
    UINT stride=s->desc.Width,bpp=s->desc.Format==DXGI_FORMAT_A8_UNORM?1:4;
    RECT r={0,0,stride,s->desc.Height};
    if (s->guarded) {
        r.left=max(0,s->guard.left); r.top=max(0,s->guard.top);
        r.right=min(r.right,s->guard.right); r.bottom=min(r.bottom,s->guard.bottom);
    }
    INT x=0,y=0,w=0,h=0;
    if (!clear) {
        if (!(p[0]>=-65536 && p[0]<=65536 && p[1]>=-65536 && p[1]<=65536 &&
              p[2]>0 && p[2]<=65536 && p[3]>0 && p[3]<=65536)) return E_INVALIDARG;
        x=p[0];y=p[1];w=p[2];h=p[3];
        if (size>32 && (UINT64)w*h!=size-32) return E_INVALIDARG;
        r.left=max(r.left,x);r.top=max(r.top,y);
        r.right=min(r.right,x+w);r.bottom=min(r.bottom,y+h);
        p+=4;
    }
    if (r.left>=r.right || r.top>=r.bottom) return S_OK;
    BYTE alpha=channel_byte(p[3]),rgb[3]={channel_byte(p[0]),channel_byte(p[1]),channel_byte(p[2])};
    if (s->desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM) {BYTE tmp=rgb[0];rgb[0]=rgb[2];rgb[2]=tmp;}
    const BYTE *mask=(const BYTE *)bytes+32;
    for (INT j=r.top;j<r.bottom;j++) {
        BYTE *q=(s->atlas?s->atlas:s->scratch)+(j*stride+r.left)*bpp;
        if (bpp==1 && clear) {memset(q,alpha,r.right-r.left);continue;}
        for (INT i=r.left;i<r.right;i++,q+=bpp) {
            UINT a=size<=32?alpha:(alpha*mask[(j-y)*w+i-x]+127)/255;
            UINT inv=clear?0:255-a;
            if (bpp==4) for (UINT k=0;k<3;k++)
                q[k]=clear?rgb[k]:(rgb[k]*a+q[k]*inv+127)/255;
            q[bpp-1]=a+(q[bpp-1]*inv+127)/255;
        }
    }
    return S_OK;
}
