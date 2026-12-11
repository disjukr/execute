/* Wine win32u/cursoricon.c draws 32-bit icon images via a premultiplied
 * alpha bitmap. Use the compact GDI alpha path for owned window contexts. */
__declspec(dllimport) BOOL WINAPI ExecuteBlendImageListIcon(HDC,int,int,int,int,HDC,int,int,int,int,BLENDFUNCTION);

BOOL WINAPI DrawIconEx(HDC target,INT x,INT y,HICON icon,INT width,INT height,UINT step,HBRUSH brush,UINT flags)
{
    if (step || brush || !(flags&DI_IMAGE) || (flags&~(DI_NORMAL|DI_DEFAULTSIZE|DI_NOMIRROR))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    BYTE *ico=HeapAlloc(GetProcessHeap(),0,22+40+32*32*4+32*4);
    if (!ico) return FALSE;
    const UINT length=ExecuteReadImageListIcon(icon,ico,22+40+32*32*4+32*4);
    const UINT edge=length>62 ? ico[6] : 0;
    BITMAPINFOHEADER source;
    if (edge) for (UINT i=0;i<sizeof(source);i++) ((BYTE *)&source)[i]=ico[22+i];
    if (!edge || source.biSize!=40 || source.biBitCount!=32 || source.biPlanes!=1 ||
        source.biWidth!=(LONG)edge || source.biHeight!=(LONG)(edge*2) || source.biCompression!=BI_RGB) {
        HeapFree(GetProcessHeap(),0,ico);
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!width) width=flags&DI_DEFAULTSIZE ? 32 : edge;
    if (!height) height=flags&DI_DEFAULTSIZE ? 32 : edge;
    if (width<1 || height<1 || width>4096 || height>4096) {
        HeapFree(GetProcessHeap(),0,ico);
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    const BYTE *pixels=ico+62;
    BOOL has_alpha=FALSE;
    for (UINT i=0;i<edge*edge;i++) if (pixels[i*4+3]) { has_alpha=TRUE; break; }
    if (!has_alpha) {
        HeapFree(GetProcessHeap(),0,ico);
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE; /* Legacy AND/XOR raster operations are a different Wine path. */
    }

    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,.biHeight=-height,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    BYTE *dib;
    HDC memory=CreateCompatibleDC(target);
    HBITMAP bitmap=memory ? CreateDIBSection(memory,&info,DIB_RGB_COLORS,(void **)&dib,NULL,0) : NULL;
    HGDIOBJ previous=bitmap ? SelectObject(memory,bitmap) : NULL;
    BOOL result=FALSE;
    if (previous && previous!=HGDI_ERROR) {
        for (INT row=0;row<height;row++) for (INT col=0;col<width;col++) {
            const BYTE *in=pixels+((edge-1-row*edge/height)*edge+col*edge/width)*4;
            BYTE *out=dib+(row*width+col)*4;
            out[3]=in[3];
            for (UINT c=0;c<3;c++) out[c]=(in[c]*in[3]+127)/255;
        }
        const BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        result=ExecuteBlendImageListIcon(target,x,y,width,height,memory,0,0,width,height,blend);
        SelectObject(memory,previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    HeapFree(GetProcessHeap(),0,ico);
    if (!result) SetLastError(ERROR_NOT_SUPPORTED);
    return result;
}
