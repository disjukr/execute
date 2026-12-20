/* The public raster list owns its strips. Shell pairs have a separate
 * commit/retire protocol and cannot be resized by a borrower. */
static BOOL edit_images(HIMAGELIST handle,INT index,INT width,INT height)
{
    struct image_list *list=hold_list(handle);
    if (!list) return FALSE;
    BOOL ok=FALSE;
    struct image_strip *removed=NULL;
    RtlEnterCriticalSection(&registry_lock);
#ifdef COMCTL_ALPHA_PAIR
    if (list->pair_owned) goto done;
#endif
    if (index < -1 || index>=list->count) goto done;
    if (index==-1) {
        removed=list->first;
        list->first=list->last=NULL;
        list->count=0;
        if (width) {
            list->width=width;
            list->height=height;
        }
    } else {
        /* A replacement icon shadows the corresponding bitmap index.
         * Compact both layers so that the old pixels cannot reappear. */
        struct image_strip **link=&list->first;
        list->last=NULL;
        while (*link) {
            struct image_strip *strip=*link;
            if (strip->first>index) --strip->first;
            else if (index-strip->first<strip->count) {
                if (!--strip->count) {
                    *link=strip->next;
                    strip->next=removed;
                    removed=strip;
                    continue;
                }
                INT first=(index-strip->first)*list->width;
                INT end=strip->count*list->width;
#ifdef COMCTL_ICON_REPLACE
                if (strip->alpha)
                    for (INT i=index-strip->first;i<strip->count;++i)
                        strip->alpha[i]=strip->alpha[i+1];
#endif
                for (INT y=0;y<list->height;++y) {
                    DWORD *row=strip->pixels+(SIZE_T)y*strip->stride;
                    for (INT x=first;x<end;++x) row[x]=row[x+list->width];
                }
            }
            list->last=strip;
            link=&strip->next;
        }
        --list->count;
    }
    ok=TRUE;
done:
    RtlLeaveCriticalSection(&registry_lock);
    while (removed) {
        struct image_strip *next=removed->next;
        free_strip(removed);
        removed=next;
    }
    release_held(list);
    return ok;
}

BOOL WINAPI ImageList_Remove(HIMAGELIST list,INT index)
{
    return edit_images(list,index,0,0);
}

BOOL WINAPI ImageList_SetIconSize(HIMAGELIST list,INT width,INT height)
{
    return width>0 && height>0 && edit_images(list,-1,width,height);
}

static HRESULT WINAPI remove_com(IImageList *list,INT index)
{
    return ImageList_Remove((HIMAGELIST)list,index) ? S_OK : E_FAIL;
}

static HRESULT WINAPI set_size_com(IImageList *list,INT width,INT height)
{
    return ImageList_SetIconSize((HIMAGELIST)list,width,height) ? S_OK : E_FAIL;
}

#ifdef COMCTL_ICON_REPLACE
HICON WINAPI ImageList_GetIcon(HIMAGELIST handle,INT index,UINT flags)
{
    if (index<0 || (flags&~ILD_TRANSPARENT)) return NULL;
    struct image_list *list=hold_list(handle);
    if (!list) return NULL;
    HICON icon=NULL;
    /* USER32's ICO decoder accepts dimensions representable in an ICO entry. */
    UINT w=list->width,h=list->height;
    if (index>=list->count || w>256 || h>256) goto done;
    struct image_strip *strip=list->first;
    while (strip && (index<strip->first || index-strip->first>=strip->count)) strip=strip->next;
    if (!strip) goto done;
    UINT stride=((w+31)/32)*4;
    UINT size=sizeof(BITMAPINFOHEADER)+(w*4+stride)*h;
    BYTE *dib=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size);
    if (!dib) goto done;
    *(BITMAPINFOHEADER *)dib=(BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER),w,h*2,1,32,BI_RGB,w*h*4};
    BYTE *color=dib+sizeof(BITMAPINFOHEADER), *mask=color+w*h*4;
    BOOL alpha=has_alpha(strip,index);
#ifdef COMCTL_ALPHA_PAIR
    alpha|=strip->private_alpha_pixels!=NULL;
#endif
    for (UINT y=0;y<h;++y) {
        const BYTE *row=(const BYTE *)(strip->pixels+(SIZE_T)(h-1-y)*strip->stride+(index-strip->first)*w);
        for (UINT x=0;x<w;++x) {
            BYTE *dst=color+(y*w+x)*4;
            const BYTE *src=row+x*4;
            UINT a=alpha ? src[3] : 255;
            dst[3]=a;
            if (!a) mask[y*stride+x/8]|=0x80>>(x&7);
            else for (UINT c=0;c<3;++c) {
                UINT value=(src[c]*255+a/2)/a;
                dst[c]=value>255 ? 255 : value;
            }
        }
    }
    icon=CreateIconFromResourceEx(dib,size,TRUE,0x30000,w,h,0);
    HeapFree(GetProcessHeap(),0,dib);
done:
    release_held(list);
    return icon;
}

static HRESULT WINAPI get_icon_com(IImageList *list,INT index,UINT flags,HICON *out)
{
    if (!out) return E_POINTER;
    *out=ImageList_GetIcon((HIMAGELIST)list,index,flags);
    return *out ? S_OK : E_FAIL;
}
#endif
