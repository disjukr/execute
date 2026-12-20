/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* File directories contain the hotspot; a group resource stores it in a
 * four-byte prefix on the individual RT_CURSOR instead. */
static WORD cursor_word(const BYTE *p)
{
    return (WORD)(p[0]|(p[1]<<8));
}
static DWORD cursor_dword(const BYTE *p)
{
    return cursor_word(p)|((DWORD)cursor_word(p+2)<<16);
}

static HCURSOR cursor_dib(const BYTE *data,DWORD size,UINT x,UINT y,INT width,INT height,
                          UINT flags,HRSRC shared)
{
    BITMAPINFOHEADER header;
    if (!data || size<sizeof(header)) goto invalid;
    format_copy(&header,data,sizeof(header));
    if (header.biSize<sizeof(header) || header.biSize>size ||
        header.biWidth<=0 || header.biHeight<2 || (header.biHeight&1) ||
        header.biCompression!=BI_RGB || header.biPlanes!=1) goto invalid;
    const UINT sw=header.biWidth,sh=header.biHeight/2,bpp=header.biBitCount;
    if ((bpp!=1 && bpp!=4 && bpp!=8 && bpp!=24 && bpp!=32) || x>=sw || y>=sh) goto invalid;
    const UINT max_colors=bpp<=8 ? (1u<<bpp) : 0;
    const UINT colors=header.biClrUsed ? header.biClrUsed : max_colors;
    if (colors>max_colors) goto invalid;
    SIZE_T base=header.biSize+(SIZE_T)colors*4;
    SIZE_T stride=(((SIZE_T)sw*bpp+31)/32)*4,mask_stride=(((SIZE_T)sw+31)/32)*4;
    if (base>size || sh>(size-base)/stride) goto invalid;
    SIZE_T mask=base+sh*stride;
    if (sh>(size-mask)/mask_stride && !(bpp==32 && mask==size)) goto invalid;
    const BYTE *palette=data+header.biSize;
    BOOL mono=bpp==1 && colors==2 && !palette[0] && !palette[1] && !palette[2] &&
              palette[4]==255 && palette[5]==255 && palette[6]==255;
    if (!width) width=(flags&LR_DEFAULTSIZE) ? GetSystemMetrics(SM_CXCURSOR) : (INT)sw;
    if (!height) height=(flags&LR_DEFAULTSIZE) ? GetSystemMetrics(SM_CYCURSOR) : (INT)sh;
    if (width<=0 || height<=0) goto invalid;
    struct cursor_image *c=alloc_cursor(width,height,(SIZE_T)x*width/sw,(SIZE_T)y*height/sh,mono);
    if (!c) return NULL;
    SIZE_T dest_stride=cursor_stride(width);
    BYTE *color=c->planes+dest_stride*height;
    for (UINT row=0;row<c->height;row++) {
        UINT sy=sh-1-(SIZE_T)row*sh/height;
        const BYTE *src=data+base+stride*sy;
        for (UINT col=0;col<c->width;col++) {
            UINT sx=(SIZE_T)col*sw/width;
            SIZE_T dst=row*dest_stride+col/8;
            BYTE bit=0x80>>(col&7);
            if (mask<size && (data[mask+sy*mask_stride+sx/8]&(0x80>>(sx&7)))) c->planes[dst]|=bit;
            if (mono) {
                if (src[sx/8]&(0x80>>(sx&7))) color[dst]|=bit;
            } else {
                const BYTE *pixel;
                if (colors) {
                    SIZE_T pos=(SIZE_T)sx*bpp;
                    UINT index=(src[pos/8]>>(8-bpp-pos%8))&(max_colors-1);
                    if (index>=colors) { HeapFree(GetProcessHeap(),0,c);goto invalid; }
                    pixel=palette+index*4;
                } else pixel=src+(SIZE_T)sx*(bpp/8);
                BYTE *out=color+4*((SIZE_T)row*width+col);
                out[0]=pixel[0];out[1]=pixel[1];out[2]=pixel[2];out[3]=bpp==32 ? pixel[3] : 0;
            }
        }
    }
    return publish_cursor(c,shared);
invalid:
    SetLastError(ERROR_INVALID_DATA);
    return NULL;
}

static HCURSOR cursor_resource(const BYTE *data,DWORD size,INT width,INT height,UINT flags,HRSRC shared)
{
    if (!data || size<4) { SetLastError(ERROR_INVALID_DATA);return NULL; }
    HCURSOR existing=share_cursor(shared);
    if (existing) return existing;
    return cursor_dib(data+4,size-4,cursor_word(data),cursor_word(data+2),width,height,flags,shared);
}

static const BYTE *cursor_entry(const BYTE *dir,UINT length,BOOL file,INT width,INT height,UINT flags)
{
    if (!dir || length<6 || cursor_word(dir) || cursor_word(dir+2)!=2) return NULL;
    const UINT count=cursor_word(dir+4),step=file ? 16 : 14;
    if (!count || count>(length-6)/step) return NULL;
    if (flags&LR_DEFAULTSIZE) {
        if (!width) width=GetSystemMetrics(SM_CXCURSOR);
        if (!height) height=GetSystemMetrics(SM_CYCURSOR);
    }
    const BYTE *best=NULL;
    UINT distance=UINT_MAX;
    for (UINT i=0;i<count;i++) {
        const BYTE *item=dir+6+i*step;
        INT w=file ? (item[0] ? item[0] : 256) : cursor_word(item);
        INT h=file ? (item[1] ? item[1] : 256) : cursor_word(item+2)/2;
        if (!w || !h) continue;
        UINT delta=(UINT)(width>w ? width-w : w-width)+(UINT)(height>h ? height-h : h-height);
        if (!best || delta<distance) { best=item;distance=delta; }
        if (!width && !height) break;
    }
    return best;
}

static HCURSOR read_cursor_file(HANDLE file,INT width,INT height,UINT flags)
{
    LARGE_INTEGER length,offset;
    BYTE head[6];
    DWORD count;
    if (!GetFileSizeEx(file,&length) || !ReadFile(file,head,sizeof(head),&count,NULL)) return NULL;
    if (count!=sizeof(head) || cursor_word(head) || cursor_word(head+2)!=2) goto invalid;
    DWORD bytes=cursor_word(head+4)*16;
    if (length.QuadPart<6+bytes) goto invalid;
    BYTE *directory=HeapAlloc(GetProcessHeap(),0,6+bytes);
    if (!directory) return NULL;
    format_copy(directory,head,6);
    const BYTE *entry=NULL;
    if (ReadFile(file,directory+6,bytes,&count,NULL) && count==bytes)
        entry=cursor_entry(directory,6+bytes,TRUE,width,height,flags);
    if (!entry) { HeapFree(GetProcessHeap(),0,directory);goto invalid; }
    UINT x=cursor_word(entry+4),y=cursor_word(entry+6);
    DWORD size=cursor_dword(entry+8);
    offset.QuadPart=cursor_dword(entry+12);
    HeapFree(GetProcessHeap(),0,directory);
    if (offset.QuadPart<6+bytes || size<sizeof(BITMAPINFOHEADER) ||
        offset.QuadPart+size>length.QuadPart) goto invalid;
    if (!SetFilePointerEx(file,offset,NULL,FILE_BEGIN)) return NULL;
    BYTE *data=HeapAlloc(GetProcessHeap(),0,size);
    if (!data) return NULL;
    HCURSOR result=NULL;
    if (ReadFile(file,data,size,&count,NULL) && count==size)
        result=cursor_dib(data,size,x,y,width,height,flags,NULL);
    HeapFree(GetProcessHeap(),0,data);
    return result;
invalid:
    SetLastError(ERROR_INVALID_DATA);
    return NULL;
}

static HCURSOR load_cursor_image(HINSTANCE module,LPCWSTR name,INT width,INT height,UINT flags)
{
    if (width<0 || height<0 || (flags&~(LR_DEFAULTSIZE|LR_SHARED|LR_LOADFROMFILE|LR_COLOR))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (flags&LR_LOADFROMFILE) {
        if (IS_INTRESOURCE(name)) { SetLastError(ERROR_INVALID_PARAMETER);return NULL; }
        HANDLE file=CreateFileW(name,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if (file==INVALID_HANDLE_VALUE) return NULL;
        HCURSOR result=read_cursor_file(file,width,height,flags);
        DWORD error=GetLastError();
        CloseHandle(file);
        SetLastError(error);
        return result;
    }
    if (!module) return LoadCursorW(NULL,name);
    HRSRC group=FindResourceW(module,name,MAKEINTRESOURCEW(12));
    if (!group) return NULL;
    const BYTE *dir=LockResource(LoadResource(module,group));
    const BYTE *entry=cursor_entry(dir,SizeofResource(module,group),FALSE,width,height,flags);
    if (!entry) { SetLastError(ERROR_INVALID_DATA);return NULL; }
    HRSRC res=FindResourceW(module,MAKEINTRESOURCEW(cursor_word(entry+12)),MAKEINTRESOURCEW(1));
    if (!res) return NULL;
    return cursor_resource(LockResource(LoadResource(module,res)),SizeofResource(module,res),
                           width,height,flags,(flags&LR_SHARED) ? res : NULL);
}

HCURSOR WINAPI LoadCursorFromFileW(LPCWSTR path)
{
    return LoadImageW(NULL,path,IMAGE_CURSOR,0,0,LR_LOADFROMFILE|LR_DEFAULTSIZE);
}

HCURSOR WINAPI LoadCursorFromFileA(LPCSTR path)
{
    return LoadImageA(NULL,path,IMAGE_CURSOR,0,0,LR_LOADFROMFILE|LR_DEFAULTSIZE);
}
