/* SPDX-License-Identifier: LGPL-2.1-or-later */
static int push_position(unsigned left,unsigned right)
{
    if (left>=push_edge && right>=push_edge) return push_edge;
    return left<=right ? (int)left : (int)(2*push_edge-right);
}

static DWORD premultiply(DWORD pixel)
{
    DWORD a=pixel>>24;
    if (!a || a==255) return pixel;
    return (a<<24) | ((((pixel>>16 & 255)*a+127)/255)<<16) |
           ((((pixel>>8 & 255)*a+127)/255)<<8) | (((pixel & 255)*a+127)/255);
}

HRESULT WINAPI DrawThemeBackgroundEx(HTHEME theme,HDC dc,int part,int state,const RECT *bounds,
                                     const DTBGOPTS *options)
{
    HRESULT hr=button_part(theme,part,E_FAIL);
    if (FAILED(hr)) return hr;
    if (!dc) return E_HANDLE;
    if (!bounds) return E_POINTER;
    if (options && options->dwSize<sizeof(*options)) return E_INVALIDARG;
    DWORD flags=options ? options->dwFlags : 0;
    RECT area;
    if (GetClipBox(dc,&area)==ERROR) return E_HANDLE;
    if (!IntersectRect(&area,&area,bounds) ||
        ((flags&DTBG_CLIPRECT) && !IntersectRect(&area,&area,&options->rcClip))) return S_OK;

    /* Do not allocate an offscreen bitmap for the entire logical extent
     * when the caller only invalidated a few pixels of a large window. */
    UINT width=(UINT)area.right-area.left, height=(UINT)area.bottom-area.top;
    if (width>INT_MAX/4 || (UINT64)width*height>MAXDWORD/4) return E_OUTOFMEMORY;
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
                     .biHeight=-(INT)height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *bits;
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    if (!dib) return E_OUTOFMEMORY;
    const DWORD *frame=push_frames[push_index(state)];
    for (int y=area.top;y<area.bottom;y++) {
        unsigned top=(UINT)y-bounds->top, bottom=(UINT)bounds->bottom-1-y;
        unsigned row=push_position(top,bottom);
        for (int x=area.left;x<area.right;x++) {
            unsigned left=(UINT)x-bounds->left, right=(UINT)bounds->right-1-x;
            unsigned column=push_position(left,right);
            if (flags&DTBG_MIRRORDC) column=push_span-1-column;
            DWORD pixel=frame[row*push_span+column];
            BOOL inside=min(min(top,bottom),min(left,right))>=push_inset;
            if (flags&(inside ? DTBG_OMITCONTENT : DTBG_OMITBORDER)) pixel=0;
            *bits++=premultiply(pixel);
        }
    }

    HDC memory=CreateCompatibleDC(dc);
    HBITMAP old=memory ? SelectObject(memory,dib) : NULL;
    BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    BOOL painted=old && GdiAlphaBlend(dc,area.left,area.top,width,height,memory,0,0,width,height,blend);
    if (old) SelectObject(memory,old);
    if (memory) DeleteDC(memory);
    DeleteObject(dib);
    return painted ? S_OK : E_FAIL;
}

HRESULT WINAPI DrawThemeBackground(HTHEME theme,HDC dc,int part,int state,const RECT *bounds,const RECT *clip)
{
    DTBGOPTS options={.dwSize=sizeof(options)};
    if (clip) {
        options.dwFlags=DTBG_CLIPRECT;
        options.rcClip=*clip;
    }
    return DrawThemeBackgroundEx(theme,dc,part,state,bounds,&options);
}

HRESULT WINAPI DrawThemeTextEx(HTHEME theme,HDC dc,int part,int state,LPCWSTR text,int count,DWORD flags,
                              RECT *bounds,const DTTOPTS *options)
{
    HRESULT hr=button_part(theme,part,E_FAIL);
    if (FAILED(hr)) return hr;
    if (!dc) return E_HANDLE;
    if (!bounds || !text) return E_POINTER;
    if (options && options->dwSize<sizeof(*options)) return E_INVALIDARG;
    DWORD opts=options ? options->dwFlags : 0;
    if (opts&DTT_STATEID) state=options->iStateId;
    if (opts&DTT_CALCRECT) flags|=DT_CALCRECT;
    COLORREF color=push_text[push_index(state)];
    if (opts&DTT_TEXTCOLOR) color=options->crText;
    else if (opts&DTT_COLORPROP) GetThemeColor(theme,part,state,options->iColorPropId,&color);

    int saved=SaveDC(dc);
    if (!saved) return E_HANDLE;
    SetTextColor(dc,color);
    SetBkMode(dc,TRANSPARENT);
    if ((opts&DTT_CALLBACK) && options->pfnDrawTextCallback)
        options->pfnDrawTextCallback(dc,(LPWSTR)text,count,bounds,flags,options->lParam);
    else
        DrawTextW(dc,text,count,bounds,flags);
    RestoreDC(dc,saved);
    return S_OK;
}

HRESULT WINAPI GetThemeTextExtent(HTHEME theme,HDC dc,int part,int state,LPCWSTR text,int count,
                                  DWORD flags,const RECT *bounds,RECT *out)
{
    RECT rect=bounds ? *bounds : (RECT){0};
    HRESULT hr=DrawThemeTextEx(theme,dc,part,state,text,count,flags|DT_CALCRECT,&rect,NULL);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    *out=rect;
    return S_OK;
}

HRESULT WINAPI GetThemeTextMetrics(HTHEME theme,HDC dc,int part,int state,TEXTMETRICW *out)
{
    HRESULT hr=button_part(theme,part,E_FAIL);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    return GetTextMetricsW(dc,out) ? S_OK : E_HANDLE;
}
