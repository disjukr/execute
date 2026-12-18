/* Wine's palette mapping and public LoadBitmap wrappers share a bounded
 * resource reader with LR_LOADFROMFILE. GDI handles conversion and scaling. */
#define WARN_(channel) WARN
#include "wine-user32-bitmap.inc"
#undef WARN_

static HBITMAP bitmap_from_dib(const BITMAPINFO *src,UINT length,UINT offset,int width,int height,UINT flags)
{
    if (length<sizeof(BITMAPINFOHEADER)) goto invalid;
    const BITMAPINFOHEADER *hdr=&src->bmiHeader;
    LONG w,h;
    WORD depth;
    DWORD compression;
    if (DIB_GetBitmapInfo(hdr,&w,&h,&depth,&compression)!=1 || hdr->biSize>length ||
        hdr->biPlanes!=1 || w<1 || w>16384 || !h || h< -16384 || h>16384 ||
        width<0 || width>16384 || height<0 || height>16384 ||
        (depth!=1 && depth!=4 && depth!=8 && depth!=16 && depth!=24 && depth!=32) ||
        (compression!=BI_RGB && !(compression==BI_BITFIELDS && (depth==16 || depth==32))))
        goto invalid;
    UINT colors=hdr->biClrUsed;
    if (depth<=8) {
        if (!colors) colors=1u<<depth;
        if (colors>1u<<depth) goto invalid;
    }
    if (colors>256) goto invalid;
    UINT info_size=hdr->biSize+colors*sizeof(RGBQUAD);
    if (compression==BI_BITFIELDS && hdr->biSize==40) info_size+=3*sizeof(DWORD);
    if (!offset) offset=info_size;
    UINT stride=((w*depth+31)/32)*4,rows=h<0 ? -h : h;
    if (offset<info_size || offset>length || rows>(length-offset)/stride) goto invalid;
    if (!width) width=w;
    if (!height) height=rows;
    const BYTE *pixels=(const BYTE *)src+offset;
    BITMAPINFO *info=HeapAlloc(GetProcessHeap(),0,info_size);
    if (!info) return NULL;
    for (UINT i=0;i<info_size;i++) ((BYTE *)info)[i]=((const BYTE *)src)[i];
    if (flags&(LR_LOADTRANSPARENT|LR_LOADMAP3DCOLORS)) DIB_FixColorsToLoadflags(info,flags,*pixels);
    HBITMAP bitmap=NULL;
    BOOL mono=depth==1 && colors==2 && is_dib_monochrome(info);
    if ((flags&LR_CREATEDIBSECTION) && hdr->biSize==40 && compression==BI_RGB &&
        (depth==32 || depth==8 || depth==1) && width==w && height==rows) {
        BYTE *bits;
        bitmap=CreateDIBSection(NULL,info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
        if (bitmap) for (UINT i=0;i<rows*stride;i++) bits[i]=pixels[i];
    } else if (mono && width==w && height==rows) {
        UINT pitch=((w+15)/16)*2;
        BYTE *data=HeapAlloc(GetProcessHeap(),0,pitch*rows);
        if (data) {
            for (UINT y=0;y<rows;y++) {
                const BYTE *row=pixels+(h<0 ? y : rows-y-1)*stride;
                for (UINT i=0;i<pitch;i++) data[y*pitch+i]=row[i];
            }
            bitmap=CreateBitmap(w,rows,1,1,data);
            HeapFree(GetProcessHeap(),0,data);
        }
    } else {
        HDC dc=CreateCompatibleDC(NULL);
        if (dc) {
            if (flags&LR_CREATEDIBSECTION) {
                BITMAPINFO scaled={.bmiHeader={sizeof(BITMAPINFOHEADER),width,h<0 ? -height : height,1,32,BI_RGB}};
                bitmap=CreateDIBSection(dc,&scaled,DIB_RGB_COLORS,NULL,NULL,0);
            } else bitmap=CreateBitmap(width,height,1,32,NULL);
            HGDIOBJ old=bitmap ? SelectObject(dc,bitmap) : NULL;
            int copied=0;
            if (old && old!=HGDI_ERROR) {
                if (width!=w || height!=rows) SetStretchBltMode(dc,HALFTONE);
                copied=StretchDIBits(dc,0,0,width,height,0,0,w,rows,pixels,info,DIB_RGB_COLORS,SRCCOPY);
                SelectObject(dc,old);
            }
            if (bitmap && (!copied || copied==GDI_ERROR)) { DeleteObject(bitmap); bitmap=NULL; }
            DeleteDC(dc);
        }
    }
    HeapFree(GetProcessHeap(),0,info);
    return bitmap;
invalid:
    SetLastError(ERROR_INVALID_DATA);
    return NULL;
}

static HBITMAP load_bitmap(HINSTANCE module,LPCWSTR name,INT width,INT height,UINT flags)
{
    if (flags&LR_LOADFROMFILE) {
        if (IS_INTRESOURCE(name)) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
        HANDLE file=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if (file==INVALID_HANDLE_VALUE) return NULL;
        HBITMAP result=NULL;
        LARGE_INTEGER length;
        if (GetFileSizeEx(file,&length) && length.QuadPart>sizeof(BITMAPFILEHEADER) &&
            length.QuadPart<=0x40000000) {
            BYTE *data=HeapAlloc(GetProcessHeap(),0,length.LowPart);
            DWORD count;
            if (data && ReadFile(file,data,length.LowPart,&count,NULL) && count==length.LowPart) {
                const BITMAPFILEHEADER *hdr=(const BITMAPFILEHEADER *)data;
                if (hdr->bfType==0x4d42 && (!hdr->bfOffBits || hdr->bfOffBits>=sizeof(*hdr)))
                    result=bitmap_from_dib((const BITMAPINFO *)(data+sizeof(*hdr)),count-sizeof(*hdr),
                        hdr->bfOffBits ? hdr->bfOffBits-sizeof(*hdr) : 0,width,height,flags);
                else SetLastError(ERROR_INVALID_DATA);
            }
            if (data) HeapFree(GetProcessHeap(),0,data);
        }
        CloseHandle(file);
        return result;
    }
    if (!module) module=GetModuleHandleW(L"user32.dll");
    HRSRC resource=FindResourceW(module,name,MAKEINTRESOURCEW(2));
    if (!resource) return NULL;
    const BITMAPINFO *info=LockResource(LoadResource(module,resource));
    return info ? bitmap_from_dib(info,SizeofResource(module,resource),0,width,height,flags) : NULL;
}

HANDLE WINAPI LoadImageA(HINSTANCE module,LPCSTR name,UINT type,INT width,INT height,UINT flags)
{
    if (IS_INTRESOURCE(name)) return LoadImageW(module,(LPCWSTR)name,type,width,height,flags);
    int count=MultiByteToWideChar(CP_ACP,0,name,-1,NULL,0);
    if (!count) return NULL;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,(SIZE_T)count*sizeof(*wide));
    if (!wide) return NULL;
    HANDLE result=MultiByteToWideChar(CP_ACP,0,name,-1,wide,count) ?
        LoadImageW(module,wide,type,width,height,flags) : NULL;
    HeapFree(GetProcessHeap(),0,wide);
    return result;
}
