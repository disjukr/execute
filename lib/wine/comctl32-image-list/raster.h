/* Pin the list across GDI calls without keeping the registry lock held. */
static struct image_list *hold_list(const void *handle)
{
    return add_reference(handle) ? (struct image_list *)handle : NULL;
}

static void release_held(struct image_list *list)
{
    ULONG unused;
    drop_reference(list,&unused,FALSE);
}

#ifdef COMCTL_ICON_REPLACE
#include "replace-icon.h"

/* Like Wine's imagelist.c, detect alpha on each image independently.
 * Preserve legacy all-zero XRGB tiles. The compact compositor takes
 * premultiplied colors, so convert the owned copy once, after BitBlt. */
static BOOL prepare_alpha(DWORD *pixels,INT stride,INT width,INT height)
{
    BOOL alpha=FALSE;
    for (INT y=0;y<height && !alpha;++y)
        for (INT x=0;x<width;++x)
            if (pixels[(SIZE_T)y*stride+x]>>24) { alpha=TRUE; break; }
    if (!alpha) return FALSE;
    for (INT y=0;y<height;++y) {
        BYTE *row=(BYTE *)(pixels+(SIZE_T)y*stride);
        for (INT x=0;x<width;++x,row+=4)
            for (UINT c=0;c<3;++c) row[c]=row[c]*row[3]/255;
    }
    return TRUE;
}

static BOOL has_alpha(const struct image_strip *strip,INT index)
{
    return strip->icon || (strip->alpha && strip->alpha[index-strip->first]);
}
#endif

static BOOL valid_source(const struct image_list *list,HBITMAP image,DIBSECTION *section)
{
    if (GetObjectW(image,sizeof(*section),section)!=sizeof(*section)) return FALSE;
    const BITMAP *bm=&section->dsBm;
    return bm->bmWidth>0 && bm->bmWidth%list->width==0 && bm->bmHeight==list->height &&
        bm->bmPlanes==1 && bm->bmBitsPixel==32 && section->dsBmih.biCompression==BI_RGB;
}

INT WINAPI ImageList_Add(HIMAGELIST handle,HBITMAP image,HBITMAP mask)
{
    if (!image || mask) return -1;
    struct image_list *list=hold_list(handle);
    if (!list) return -1;
#ifdef COMCTL_ALPHA_PAIR
    if (list->first && list->first->private_alpha_pixels) {release_held(list);return -1;}
#endif
    DIBSECTION section;
    HDC input=NULL;
    struct image_strip *strip=NULL;
    INT index=-1;
    if (!valid_source(list,image,&section)) goto done;
    const INT width=section.dsBm.bmWidth;
    const size_t texels=(size_t)(UINT)width*(UINT)list->height;
    if (texels>SIZE_MAX/sizeof(DWORD)) goto done;
    const INT count=width/list->width;
    input=CreateCompatibleDC(NULL);
    /* The caller's BITMAP::bmBits is borrowed and never dereferenced. */
    if (!input || !SelectObject(input,image)) goto done;
    SIZE_T bytes=sizeof(*strip);
#ifdef COMCTL_ICON_REPLACE
    bytes+=count;
#endif
    strip=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);
    if (!strip) goto done;
    strip->dc=CreateCompatibleDC(NULL);
    if (!strip->dc) goto done;
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
        .biWidth=width,.biHeight=-list->height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *owned_pixels=NULL;
    strip->bitmap=CreateDIBSection(strip->dc,&info,DIB_RGB_COLORS,(void **)&owned_pixels,NULL,0);
    if (!strip->bitmap || !owned_pixels || !SelectObject(strip->dc,strip->bitmap) ||
        !BitBlt(strip->dc,0,0,width,list->height,input,0,0,SRCCOPY)) goto done;
#ifdef COMCTL_ICON_REPLACE
    strip->alpha=(BYTE *)(strip+1);
    for (INT i=0;i<count;++i)
        strip->alpha[i]=prepare_alpha(owned_pixels+i*list->width,width,list->width,list->height);
#else
    for (size_t i=0;i<texels;++i) if (owned_pixels[i]&0xff000000u) goto done;
#endif
    strip->pixels=owned_pixels;
    strip->stride=width;

    RtlEnterCriticalSection(&registry_lock);
    if (count<=INT_MAX-list->count) {
        index=strip->first=list->count;
        strip->count=count;
        if (list->last) list->last->next=strip;
        else list->first=strip;
        list->last=strip;
        list->count+=count;
        strip=NULL;
    }
    RtlLeaveCriticalSection(&registry_lock);
done:
    if (input) DeleteDC(input);
    if (strip) free_strip(strip);
    release_held(list);
    return index;
}

static BOOL draw_image(HIMAGELIST handle,INT index,HDC destination,INT x,INT y,INT cx,INT cy,UINT style)
{
    if (index<0 || !destination || style!=ILD_NORMAL) return FALSE;
    struct image_list *list=hold_list(handle);
    if (!list) return FALSE;
    HDC source=NULL;
    INT image_x=0;
#if defined(COMCTL_ALPHA_DRAW) || defined(COMCTL_ICON_REPLACE)
    BOOL alpha=FALSE;
#endif
    RtlEnterCriticalSection(&registry_lock);
    if ((!cx || cx==list->width) && (!cy || cy==list->height) && index<list->count) {
        for (const struct image_strip *strip=list->first;strip;strip=strip->next) {
            if (index>=strip->first && index-strip->first<strip->count) {
#ifdef COMCTL_ALPHA_DRAW
                alpha=strip->private_alpha_pixels!=NULL;
#elif defined(COMCTL_ALPHA_PAIR)
                if (strip->private_alpha_pixels) break;
#endif
#ifdef COMCTL_ICON_REPLACE
                alpha |= has_alpha(strip,index);
#endif
                source=strip->dc;
                image_x=(index-strip->first)*list->width;
                break;
            }
        }
    }
    RtlLeaveCriticalSection(&registry_lock);
    /* Holding the list pins the strip; GDI resolves and clips typed DCs. */
    BOOL result=FALSE;
#if defined(COMCTL_ALPHA_DRAW) || defined(COMCTL_ICON_REPLACE)
    if (source && alpha) {
        const BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
#ifdef COMCTL_ICON_REPLACE
        result=ExecuteBlendImageListIcon(destination,x,y,list->width,list->height,
#else
        result=GdiAlphaBlend(destination,x,y,list->width,list->height,
#endif
            source,image_x,0,list->width,list->height,blend);
    } else
#endif
    if (source)
        result=BitBlt(destination,x,y,list->width,list->height,source,image_x,0,SRCCOPY);
    release_held(list);
    return result;
}

BOOL WINAPI ImageList_Draw(HIMAGELIST handle,INT index,HDC destination,INT x,INT y,UINT style)
{
    return draw_image(handle,index,destination,x,y,0,0,style);
}

static HRESULT WINAPI add_com(IImageList *list,HBITMAP image,HBITMAP mask,INT *index)
{
    if (!index) return E_FAIL;
    const INT result=ImageList_Add((HIMAGELIST)list,image,mask);
    if (result<0) return E_FAIL;
    *index=result;
    return S_OK;
}

static HRESULT WINAPI draw_com(IImageList *list,IMAGELISTDRAWPARAMS *params)
{
    if (!params || (params->cbSize!=IMAGELISTDRAWPARAMS_V3_SIZE && params->cbSize!=sizeof(*params)) ||
        params->xBitmap || params->yBitmap || params->rgbBk!=CLR_DEFAULT || params->rgbFg!=CLR_DEFAULT ||
        (params->cbSize==sizeof(*params) && params->fState!=ILS_NORMAL))
        return E_INVALIDARG;
    return draw_image((HIMAGELIST)list,params->i,params->hdcDst,params->x,params->y,
        params->cx,params->cy,params->fStyle) ? S_OK : E_INVALIDARG;
}
