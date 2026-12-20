/* Wine win32u/cursoricon.c draws 32-bit icon images via a premultiplied
 * alpha bitmap. Use the shared GDI path for both window and memory DCs. */
BOOL WINAPI DrawIconEx(HDC target,INT x,INT y,HICON icon,INT width,INT height,UINT step,HBRUSH brush,UINT flags)
{
    if (step || brush || !(flags&DI_IMAGE) || (flags&~(DI_NORMAL|DI_DEFAULTSIZE|DI_NOMIRROR))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    UINT length;
    BYTE *ico=copy_compact_icon(icon,&length);
    if (!ico) return FALSE;
    const UINT w=icon_dimension(ico[6]),h=icon_dimension(ico[7]);
    BITMAPINFOHEADER source;
    for (UINT i=0;i<sizeof(source);i++) ((BYTE *)&source)[i]=ico[22+i];
    if (length!=62+(w*4+icon_mask_stride(w))*h || source.biSize!=40 || source.biBitCount!=32 || source.biPlanes!=1 ||
        source.biWidth!=(LONG)w || source.biHeight!=(LONG)(h*2) || source.biCompression!=BI_RGB) {
        HeapFree(GetProcessHeap(),0,ico);
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!width) width=flags&DI_DEFAULTSIZE ? 32 : w;
    if (!height) height=flags&DI_DEFAULTSIZE ? 32 : h;
    /* GDI stores the DIB stride as a signed int and its size as a DWORD. */
    if (width<1 || height<1 || width>INT_MAX/4 || (UINT64)width*height>MAXDWORD/4) {
        HeapFree(GetProcessHeap(),0,ico);
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    const BYTE *pixels=ico+62;
    BOOL has_alpha=FALSE;
    for (UINT i=0;i<w*h;i++) if (pixels[i*4+3]) { has_alpha=TRUE; break; }
    const BYTE *mask=pixels+w*h*4;

    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,.biHeight=-height,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    BYTE *dib;
    HDC memory=CreateCompatibleDC(target);
    HBITMAP bitmap=memory ? CreateDIBSection(memory,&info,DIB_RGB_COLORS,(void **)&dib,NULL,0) : NULL;
    HGDIOBJ previous=bitmap ? SelectObject(memory,bitmap) : NULL;
    BOOL result=FALSE;
    if (previous && previous!=HGDI_ERROR) {
        for (INT row=0;row<height;row++) for (INT col=0;col<width;col++) {
            UINT sx=(UINT64)col*w/width,sy=h-1-(UINT64)row*h/height;
            const BYTE *in=pixels+(sy*w+sx)*4;
            BYTE *out=dib+((SIZE_T)row*width+col)*4;
            out[3]=has_alpha ? in[3] : mask[sy*icon_mask_stride(w)+sx/8]&(0x80>>(sx&7)) ? 0 : 255;
            for (UINT c=0;c<3;c++) out[c]=(in[c]*out[3]+127)/255;
        }
        const BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        result=GdiAlphaBlend(target,x,y,width,height,memory,0,0,width,height,blend);
        SelectObject(memory,previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    HeapFree(GetProcessHeap(),0,ico);
    if (!result) SetLastError(ERROR_NOT_SUPPORTED);
    return result;
}
