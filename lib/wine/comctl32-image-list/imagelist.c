/* Opt-in diagnostic Common Controls, never default-routed. */
#define _COMCTL32_
#define CONST_VTABLE
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <limits.h>
#include <stdint.h>

__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);

static RTL_CRITICAL_SECTION registry_lock={.LockCount=-1};
#ifdef COMCTL_RASTER
struct image_strip {
    struct image_strip *next;
    HDC dc;
    HBITMAP bitmap;
    INT first,count;
    DWORD *pixels;
    INT stride;
#ifdef COMCTL_ICON_REPLACE
    BOOL icon;
    BYTE *alpha;
#endif
#ifdef COMCTL_ALPHA_PAIR
    DWORD *private_alpha_pixels;
#endif
};
#endif
struct image_list {
    IImageList iface; /* HIMAGELIST and IImageList share this real ABI pointer. */
    struct image_list *next;
    ULONG refs;
    COLORREF background;
    BOOL win32_owned;
#ifdef COMCTL_ALPHA_PAIR
    BOOL pair_owned;
#endif
    INT width,height,count;
#ifdef COMCTL_RASTER
    DWORD owner_tid;
    struct image_strip *first,*last;
#endif
};
static struct image_list *live_lists;

static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
static const IImageListVtbl list_vtable;

static BOOL same_iid(REFIID a,REFIID b)
{
    if (a->Data1!=b->Data1 || a->Data2!=b->Data2 || a->Data3!=b->Data3) return FALSE;
    for (UINT i=0;i<8;i++) if (a->Data4[i]!=b->Data4[i]) return FALSE;
    return TRUE;
}

/* Validate public handles by typed registry membership before dereferencing
 * caller-supplied pointers. The COM ABI uses real pointers, not guessed GDI
 * IDs or handles advertised as safe forever after allocator address reuse. */
static struct image_list **find_list(const void *handle)
{
    struct image_list **link=&live_lists;
    while (*link && (const void *)&(*link)->iface!=handle) link=&(*link)->next;
    return link;
}

static BOOL callable(const struct image_list *object)
{
#ifdef COMCTL_RASTER
    /* Other guest threads cannot access or close this raster GDI plane. */
    return object && object->owner_tid==GetCurrentThreadId();
#else
    return object!=NULL;
#endif
}

static ULONG add_reference(const void *handle)
{
    ULONG refs=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(handle);
    if (callable(object) && object->refs!=MAXDWORD) refs=++object->refs;
    RtlLeaveCriticalSection(&registry_lock);
    return refs;
}

#ifdef COMCTL_RASTER
static void free_strip(struct image_strip *strip)
{
    if (strip->dc) DeleteDC(strip->dc);
    if (strip->bitmap) DeleteObject(strip->bitmap);
    HeapFree(GetProcessHeap(),0,strip);
}
#endif

static void free_list(struct image_list *list)
{
#ifdef COMCTL_RASTER
    for (struct image_strip *strip=list->first;strip;) {
        struct image_strip *next=strip->next;
        free_strip(strip);
        strip=next;
    }
#endif
    HeapFree(GetProcessHeap(),0,list);
}

static struct image_list *release_link_locked(struct image_list **link,ULONG *remaining)
{
    *remaining=--(*link)->refs;
    if (*remaining) return NULL;
    struct image_list *released=*link;
    *link=released->next;
    return released;
}

static BOOL drop_reference(const void *handle,ULONG *remaining,BOOL win32)
{
    struct image_list *released=NULL;
    BOOL valid=FALSE;
    *remaining=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list **link=find_list(handle);
    if (callable(*link) && (!win32 || (*link)->win32_owned)) {
#ifdef COMCTL_ALPHA_PAIR
        /* No borrowed operation may consume the pair's owning pin. */
        if ((*link)->pair_owned && (*link)->refs==1) {
            RtlLeaveCriticalSection(&registry_lock);
            return FALSE;
        }
#endif
        valid=TRUE;
        if (win32) (*link)->win32_owned=FALSE;
        released=release_link_locked(link,remaining);
    }
    RtlLeaveCriticalSection(&registry_lock);
    if (released) free_list(released);
    return valid;
}

static HRESULT WINAPI query_list(IImageList *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;

    const BOOL supported=same_iid(iid,&iid_unknown) || same_iid(iid,&iid_list);
    HRESULT result=E_INVALIDARG;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(iface);
    if (callable(object) && !supported) result=E_NOINTERFACE;
    else if (callable(object) && object->refs!=MAXDWORD) {
        ++object->refs;
        result=S_OK;
    }
    RtlLeaveCriticalSection(&registry_lock);
    if (result==S_OK) *out=iface;
    return result;
}

static ULONG WINAPI add_list(IImageList *iface) { return add_reference(iface); }

static ULONG WINAPI release_list(IImageList *iface)
{
    ULONG remaining;
    drop_reference(iface,&remaining,FALSE);
    return remaining;
}

static struct image_list *new_list(INT cx,INT cy,BOOL win32_owned)
{
    struct image_list *object=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*object));
    if (!object) return NULL;
    object->iface.lpVtbl=&list_vtable;
    object->refs=1;
    object->background=CLR_NONE;
    object->win32_owned=win32_owned;
#ifdef COMCTL_RASTER
    object->owner_tid=GetCurrentThreadId();
#endif
    object->width=cx;
    object->height=cy;
    return object;
}

HIMAGELIST WINAPI ImageList_Create(INT cx,INT cy,UINT flags,INT initial,INT grow)
{
    /* No mask, palette, alternate color format or eager pixel allocation. */
    if (cx<=0 || cy<=0 || flags!=ILC_COLOR32 || initial<0 || grow<0) return NULL;
    struct image_list *object=new_list(cx,cy,TRUE);
    if (!object) return NULL;
    RtlEnterCriticalSection(&registry_lock);
    object->next=live_lists;
    live_lists=object;
    RtlLeaveCriticalSection(&registry_lock);
    return (HIMAGELIST)&object->iface;
}

BOOL WINAPI ImageList_Destroy(HIMAGELIST handle)
{
    ULONG remaining;
    return drop_reference(handle,&remaining,TRUE);
}

BOOL WINAPI ImageList_GetIconSize(HIMAGELIST handle,INT *cx,INT *cy)
{
    if (!cx || !cy) return FALSE;
    INT width=0,height=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(handle);
    if (callable(object)) {width=object->width;height=object->height;}
    RtlLeaveCriticalSection(&registry_lock);
    if (!width) return FALSE;
    *cx=width;
    *cy=height;
    return TRUE;
}

static BOOL get_count(const void *handle,INT *count)
{
    if (!count) return FALSE;
    BOOL valid=FALSE;
    INT value=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(handle);
    if (callable(object)) {valid=TRUE;value=object->count;}
    RtlLeaveCriticalSection(&registry_lock);
    if (valid) *count=value;
    return valid;
}

INT WINAPI ImageList_GetImageCount(HIMAGELIST handle)
{
    INT count=0;
    get_count(handle,&count);
    return count;
}

/* Wine's ImageList_SetBkColor returns the previous color. Keep the exchange
 * under the same lock as handle validation and pair retirement. */
static HRESULT background_color(IImageList *list,const COLORREF *replacement,COLORREF *previous)
{
    if (!previous) return E_POINTER;
    HRESULT result=E_INVALIDARG;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(list);
    if (callable(object)) {
#ifdef COMCTL_ALPHA_PAIR
        if (replacement && object->pair_owned) result=E_ACCESSDENIED;
        else
#endif
        {
            *previous=object->background;
            if (replacement) object->background=*replacement;
            result=S_OK;
        }
    }
    RtlLeaveCriticalSection(&registry_lock);
    return result;
}

COLORREF WINAPI ImageList_SetBkColor(HIMAGELIST handle,COLORREF color)
{
    COLORREF previous=CLR_NONE;
    background_color((IImageList *)handle,&color,&previous);
    return previous;
}

COLORREF WINAPI ImageList_GetBkColor(HIMAGELIST handle)
{
    COLORREF color=CLR_NONE;
    background_color((IImageList *)handle,NULL,&color);
    return color;
}

HRESULT WINAPI HIMAGELIST_QueryInterface(HIMAGELIST handle,REFIID iid,void **out)
{
    return query_list((IImageList *)handle,iid,out);
}

static HRESULT WINAPI get_size_com(IImageList *iface,INT *cx,INT *cy)
{
    return ImageList_GetIconSize((HIMAGELIST)iface,cx,cy) ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI get_count_com(IImageList *iface,INT *count)
{
    return get_count(iface,count) ? S_OK : E_INVALIDARG;
}

#if defined(COMCTL_ALPHA_DRAW) && !defined(COMCTL_ALPHA_PAIR)
#error Only a private committed alpha pair may select the AlphaBlend path.
#endif
#if defined(COMCTL_ALPHA_APPEND) && (!defined(COMCTL_RASTER) || !defined(COMCTL_ALPHA_DRAW))
#error Private pair append requires the actual premultiplied raster path.
#endif
#ifdef COMCTL_RASTER
#include "raster.h"
#include "image-edit.h"
#ifdef COMCTL_ALPHA_PAIR
#include "alpha-pair-impl.h"
#endif
#endif

/* Preserve the complete IImageList vtable ABI. Unsupported methods never
 * report that a mutation or rendering completed. */
#define UNSUPPORTED(name,args) static HRESULT WINAPI name args { return E_NOTIMPL; }
#ifndef COMCTL_RASTER
UNSUPPORTED(add_com,(IImageList *list,HBITMAP image,HBITMAP mask,INT *index))
UNSUPPORTED(draw_com,(IImageList *list,IMAGELISTDRAWPARAMS *params))
#endif
#ifndef COMCTL_ICON_REPLACE
UNSUPPORTED(replace_icon_com,(IImageList *list,INT i,HICON icon,INT *index))
#endif
UNSUPPORTED(not_set_overlay,(IImageList *list,INT i,INT overlay))
UNSUPPORTED(not_replace,(IImageList *list,INT i,HBITMAP image,HBITMAP mask))
UNSUPPORTED(not_add_masked,(IImageList *list,HBITMAP image,COLORREF mask,INT *index))
#ifndef COMCTL_RASTER
UNSUPPORTED(remove_com,(IImageList *list,INT i))
UNSUPPORTED(set_size_com,(IImageList *list,INT cx,INT cy))
#endif
#ifndef COMCTL_ICON_REPLACE
UNSUPPORTED(get_icon_com,(IImageList *list,INT i,UINT flags,HICON *out))
#endif
UNSUPPORTED(not_get_info,(IImageList *list,INT i,IMAGEINFO *out))
UNSUPPORTED(not_copy,(IImageList *list,INT dst,IUnknown *src,INT src_index,UINT flags))
UNSUPPORTED(not_merge,(IImageList *list,INT i,IUnknown *other,INT j,INT dx,INT dy,REFIID iid,void **out))
UNSUPPORTED(not_clone,(IImageList *list,REFIID iid,void **out))
UNSUPPORTED(not_get_rect,(IImageList *list,INT i,RECT *out))
UNSUPPORTED(not_set_count,(IImageList *list,UINT count))
static HRESULT WINAPI set_bk(IImageList *list,COLORREF color,COLORREF *out)
{
    return background_color(list,&color,out);
}
static HRESULT WINAPI get_bk(IImageList *list,COLORREF *out)
{
    return background_color(list,NULL,out);
}
UNSUPPORTED(not_begin_drag,(IImageList *list,INT i,INT dx,INT dy))
UNSUPPORTED(not_end_drag,(IImageList *list))
UNSUPPORTED(not_drag_enter,(IImageList *list,HWND hwnd,INT x,INT y))
UNSUPPORTED(not_drag_leave,(IImageList *list,HWND hwnd))
UNSUPPORTED(not_drag_move,(IImageList *list,INT x,INT y))
UNSUPPORTED(not_set_drag_image,(IImageList *list,IUnknown *src,INT i,INT dx,INT dy))
UNSUPPORTED(not_drag_show,(IImageList *list,BOOL show))
UNSUPPORTED(not_get_drag_image,(IImageList *list,POINT *pos,POINT *hot,REFIID iid,void **out))
UNSUPPORTED(not_get_flags,(IImageList *list,INT i,DWORD *flags))
UNSUPPORTED(not_get_overlay,(IImageList *list,INT i,INT *index))
#undef UNSUPPORTED

static const IImageListVtbl list_vtable={
    .QueryInterface=query_list,.AddRef=add_list,.Release=release_list,
    .Add=add_com,.ReplaceIcon=replace_icon_com,.SetOverlayImage=not_set_overlay,
    .Replace=not_replace,.AddMasked=not_add_masked,.Draw=draw_com,.Remove=remove_com,
    .GetIcon=get_icon_com,.GetImageInfo=not_get_info,.Copy=not_copy,.Merge=not_merge,
    .Clone=not_clone,.GetImageRect=not_get_rect,.GetIconSize=get_size_com,.SetIconSize=set_size_com,
    .GetImageCount=get_count_com,.SetImageCount=not_set_count,.SetBkColor=set_bk,
    .GetBkColor=get_bk,.BeginDrag=not_begin_drag,.EndDrag=not_end_drag,.DragEnter=not_drag_enter,
    .DragLeave=not_drag_leave,.DragMove=not_drag_move,.SetDragCursorImage=not_set_drag_image,
    .DragShowNolock=not_drag_show,.GetDragImage=not_get_drag_image,.GetItemFlags=not_get_flags,
    .GetOverlayImage=not_get_overlay,
};
