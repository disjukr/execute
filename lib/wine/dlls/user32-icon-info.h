static HICON create_icon_pixels(const BYTE *dib,UINT length,UINT w,UINT h)
{
    const BYTE entry[8]={(BYTE)w,(BYTE)h,0,0,1,0,32,0};
    HICON icon=HeapAlloc(GetProcessHeap(),0,1);
    if (icon && !register_icon_pixels(dib,length,entry,icon,TRUE)) {
        HeapFree(GetProcessHeap(),0,icon);
        return NULL;
    }
    return icon;
}

/* RT_ICON contains a bottom-up color DIB followed by a monochrome AND
 * mask. Normalize both planes to the form used by CreateIconIndirect. */
static BYTE *normalize_icon_dib(const BYTE *bits,DWORD size,INT width,INT height,UINT flags,UINT *out_size)
{
    BITMAPINFOHEADER hdr;
    if (!bits || size<sizeof(hdr)) goto invalid;
    format_copy(&hdr,bits,sizeof(hdr));
    const UINT bpp=hdr.biBitCount;
    if (hdr.biSize!=sizeof(hdr) || hdr.biPlanes!=1 || hdr.biCompression!=BI_RGB ||
        hdr.biWidth<1 || hdr.biWidth>256 || hdr.biHeight<2 || hdr.biHeight>512 || (hdr.biHeight&1) ||
        (bpp!=1 && bpp!=4 && bpp!=8 && bpp!=24 && bpp!=32)) goto invalid;
    const UINT sw=hdr.biWidth,sh=hdr.biHeight/2;
    const UINT max_colors=bpp<=8 ? 1u<<bpp : 0;
    const UINT colors=hdr.biClrUsed ? hdr.biClrUsed : max_colors;
    if (colors>max_colors) goto invalid;
    const UINT stride=((sw*bpp+31)/32)*4,mask_stride=icon_mask_stride(sw);
    const UINT offset=sizeof(hdr)+colors*4,mask_offset=offset+stride*sh;
    if (size<mask_offset+mask_stride*sh && !(bpp==32 && size==mask_offset)) goto invalid;
    if (!width) width=flags&LR_DEFAULTSIZE ? 32 : sw;
    if (!height) height=flags&LR_DEFAULTSIZE ? 32 : sh;
    if (width<1 || width>256 || height<1 || height>256) goto invalid;

    const UINT w=width,h=height,bytes=w*h*4,mask_out=icon_mask_stride(w);
    const UINT length=sizeof(hdr)+bytes+mask_out*h;
    BYTE *dib=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,length);
    if (!dib) return NULL;
    *(BITMAPINFOHEADER *)dib=(BITMAPINFOHEADER){sizeof(hdr),w,h*2,1,32,BI_RGB,bytes};
    BYTE *rgba=dib+sizeof(hdr),*and_bits=rgba+bytes;
    for (UINT y=0;y<h;y++) {
        const UINT sy=sh-1-(h-1-y)*sh/h;
        const BYTE *row=bits+offset+sy*stride;
        for (UINT x=0;x<w;x++) {
            const UINT sx=x*sw/w;
            const BYTE *pixel;
            if (colors) {
                const UINT idx=(row[sx*bpp/8]>>(8-bpp-(sx*bpp%8)))&(max_colors-1);
                if (idx>=colors) {
                    HeapFree(GetProcessHeap(),0,dib);
                    goto invalid;
                }
                pixel=bits+sizeof(hdr)+idx*4;
            } else pixel=row+sx*(bpp/8);
            BYTE *out=rgba+(y*w+x)*4;
            for (UINT i=0;i<3;i++) out[i]=pixel[i];
            if (bpp==32) out[3]=pixel[3];
            if (size>mask_offset && (bits[mask_offset+sy*mask_stride+sx/8] & (0x80>>(sx&7))))
                and_bits[y*mask_out+x/8]|=0x80>>(x&7);
        }
    }
    *out_size=length;
    return dib;

invalid:
    SetLastError(ERROR_INVALID_PARAMETER);
    return NULL;
}

HICON WINAPI CreateIconFromResourceEx(BYTE *bits,DWORD size,BOOL icon,DWORD version,
                                      INT width,INT height,UINT flags)
{
#ifdef _WIN64
    if (!icon && version!=0x20000 && !(flags&~(LR_DEFAULTSIZE|LR_SHARED|LR_COLOR)))
        return cursor_resource(bits,size,width,height,flags,NULL);
#endif
    if (!icon || version==0x20000 || (flags & ~(LR_DEFAULTSIZE|LR_SHARED|LR_COLOR))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    UINT length;
    BYTE *dib=normalize_icon_dib(bits,size,width,height,flags,&length);
    if (!dib) return NULL;
    const BITMAPINFOHEADER *hdr=(const BITMAPINFOHEADER *)dib;
    HICON result=create_icon_pixels(dib,length,hdr->biWidth,hdr->biHeight/2);
    HeapFree(GetProcessHeap(),0,dib);
    return result;
}

HICON WINAPI CreateIconIndirect(ICONINFO *info)
{
#ifdef _WIN64
    if (info && !info->fIcon) return (HICON)cursor_from_bitmaps(info);
#endif
    BITMAP color,mask;
    if (!info || !info->fIcon || !info->hbmColor || !info->hbmMask ||
        !GetObjectW(info->hbmColor,sizeof(color),&color) ||
        !GetObjectW(info->hbmMask,sizeof(mask),&mask) ||
        color.bmWidth<1 || color.bmWidth>256 || color.bmHeight<1 || color.bmHeight>256 ||
        color.bmWidth!=mask.bmWidth || color.bmHeight!=mask.bmHeight || mask.bmBitsPixel!=1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const UINT w=color.bmWidth,h=color.bmHeight,bytes=w*h*4;
    const UINT length=sizeof(BITMAPINFOHEADER)+bytes+((w+31)/32)*4*h;
    BITMAPINFO rgb={.bmiHeader={sizeof(BITMAPINFOHEADER),w,h,1,32,BI_RGB,bytes}};
    struct { BITMAPINFOHEADER header; RGBQUAD palette[2]; } mono={
        .header={sizeof(BITMAPINFOHEADER),w,h,1,1,BI_RGB}};
    HICON icon=NULL;
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc) return NULL;
    BYTE *dib=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,length);
    if (dib && GetDIBits(dc,info->hbmColor,0,h,dib+40,&rgb,DIB_RGB_COLORS)==h &&
        GetDIBits(dc,info->hbmMask,0,h,dib+40+bytes,(BITMAPINFO *)&mono,DIB_RGB_COLORS)==h) {
        rgb.bmiHeader.biHeight=h*2;
        *(BITMAPINFOHEADER *)dib=rgb.bmiHeader;
        icon=create_icon_pixels(dib,length,w,h);
    }
    if (dib) HeapFree(GetProcessHeap(),0,dib);
    DeleteDC(dc);
    return icon;
}

/* Publish copies of the two planes retained by the compact ICO adapter.
 * User32 owns the original. The caller owns both GetIconInfo bitmaps. */
static BOOL copy_icon_planes(const BYTE *data,UINT length,ICONINFO *out)
{
    if (length<62) { SetLastError(ERROR_INVALID_CURSOR_HANDLE); return FALSE; }
    const UINT w=icon_dimension(data[6]),h=icon_dimension(data[7]);
    const UINT size=w*h*4,mask_bytes=icon_mask_stride(w)*h;
    BITMAPINFO color={0};
    for (unsigned i=0;i<40;i++) ((BYTE *)&color)[i]=data[22+i];
    if (color.bmiHeader.biSize!=40 || color.bmiHeader.biWidth!=(LONG)w ||
        color.bmiHeader.biHeight!=(LONG)(2*h) || color.bmiHeader.biBitCount!=32 ||
        color.bmiHeader.biCompression!=BI_RGB || length!=62+size+mask_bytes) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    color.bmiHeader.biHeight=h;
    color.bmiHeader.biSizeImage=size;
    struct { BITMAPINFOHEADER hdr; RGBQUAD palette[2]; } mask={
        {sizeof(BITMAPINFOHEADER),w,h,1,1,BI_RGB,mask_bytes,0,0,2,0},
        {{0,0,0,0},{255,255,255,0}}};
    BYTE *rgba,*bits;
    HBITMAP bitmap=CreateDIBSection(NULL,&color,DIB_RGB_COLORS,(void **)&rgba,NULL,0);
    if (!bitmap) return FALSE;
    HBITMAP mono=CreateDIBSection(NULL,(BITMAPINFO *)&mask,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    if (!mono) { DeleteObject(bitmap); return FALSE; }
    for (unsigned i=0;i<size;i++) rgba[i]=data[62+i];
    for (unsigned i=0;i<mask_bytes;i++) bits[i]=data[62+size+i];
    *out=(ICONINFO){TRUE,w/2,h/2,mono,bitmap};
    return TRUE;
}

BOOL WINAPI GetIconInfo(HICON icon,ICONINFO *out)
{
    if (!out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
#ifdef _WIN64
    if (cursor_shape((HCURSOR)icon)>0xffff) return cursor_info((HCURSOR)icon,out);
#endif
    UINT length;
    BYTE *data=copy_compact_icon(icon,&length);
    if (!data) return FALSE;
    BOOL result=copy_icon_planes(data,length,out);
    HeapFree(GetProcessHeap(),0,data);
    return result;
}

#ifdef _WIN64
__declspec(dllimport) void *WINAPI RtlImageDirectoryEntryToData(void *,BOOLEAN,USHORT,ULONG *);
#else
void *GuestImageDirectory(void *,BOOL,UINT,ULONG *);
#define RtlImageDirectoryEntryToData GuestImageDirectory
#endif
static const IMAGE_RESOURCE_DIRECTORY *icon_directory(const BYTE *base,DWORD bytes,DWORD offset)
{
    if (offset>bytes || bytes-offset<sizeof(IMAGE_RESOURCE_DIRECTORY)) return NULL;
    const IMAGE_RESOURCE_DIRECTORY *dir=(const void *)(base+offset);
    UINT count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    if (count>(bytes-offset-sizeof(*dir))/sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY)) return NULL;
    return dir;
}

/* Extract icon groups by resource ID or ordinal, using a resource image
 * mapping so no DLL entry point runs while examining the file. */
UINT WINAPI PrivateExtractIconsW(LPCWSTR path,int index,int cx,int cy,HICON *icons,UINT *ids,UINT count,UINT flags)
{
    if (!path || (icons && !count)) return 0;
    HMODULE module=LoadLibraryExW(path,NULL,LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) return UINT_MAX;
    ULONG bytes=0;
    const BYTE *base=RtlImageDirectoryEntryToData((void *)((UINT_PTR)module&~(UINT_PTR)3),
                                                 TRUE,IMAGE_DIRECTORY_ENTRY_RESOURCE,&bytes);
    const IMAGE_RESOURCE_DIRECTORY *root=base ? icon_directory(base,bytes,0) : NULL;
    UINT result=0;
    if (root) {
        const IMAGE_RESOURCE_DIRECTORY_ENTRY *entries=(const void *)(root+1);
        for (UINT i=root->NumberOfNamedEntries;i<root->NumberOfNamedEntries+root->NumberOfIdEntries;i++) {
            if (entries[i].Id!=14 || !entries[i].DataIsDirectory) continue;
            const IMAGE_RESOURCE_DIRECTORY *groups=icon_directory(base,bytes,entries[i].OffsetToDirectory);
            if (!groups) break;
            entries=(const void *)(groups+1);
            if (!icons) { result=groups->NumberOfIdEntries; break; }
            for (UINT j=0;j<groups->NumberOfIdEntries && result<count;j++) {
                const UINT id=entries[groups->NumberOfNamedEntries+j].Id;
                if (index<0 ? id!=0u-(UINT)index : j<(UINT)index) continue;
                for (unsigned large=0;large<=!!HIWORD(cx) && result<count;large++) {
                    HICON icon=LoadImageW(module,MAKEINTRESOURCEW(id),IMAGE_ICON,
                        large ? HIWORD(cx) : LOWORD(cx),large ? HIWORD(cy) : LOWORD(cy),flags&LR_DEFAULTSIZE);
                    if (!icon) break;
                    icons[result]=icon;
                    if (ids) ids[result]=id;
                    result++;
                }
                if (index<0) break;
            }
            break;
        }
    }
    FreeLibrary(module);
    return result;
}
