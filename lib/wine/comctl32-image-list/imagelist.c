/* Opt-in diagnostic: a real empty same-process image list and its Win32/COM
 * metadata and ownership. It intentionally does not create an icon, surface,
 * mask or atlas, and is not part of the standard Execute DLL routing. */
#define _COMCTL32_
#define CONST_VTABLE
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>

__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);

static RTL_CRITICAL_SECTION registry_lock={.LockCount=-1};
struct image_list {
    IImageList iface; /* HIMAGELIST and IImageList share this real ABI pointer. */
    struct image_list *next;
    ULONG refs;
    INT width,height,count;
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

static ULONG add_reference(const void *handle)
{
    ULONG refs=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(handle);
    if (object && object->refs!=MAXDWORD) refs=++object->refs;
    RtlLeaveCriticalSection(&registry_lock);
    return refs;
}

static BOOL drop_reference(const void *handle,ULONG *remaining)
{
    struct image_list *released=NULL;
    BOOL valid=FALSE;
    *remaining=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list **link=find_list(handle);
    if (*link) {
        valid=TRUE;
        *remaining=--(*link)->refs;
        if (!*remaining) {
            released=*link;
            *link=released->next;
        }
    }
    RtlLeaveCriticalSection(&registry_lock);
    if (released) HeapFree(GetProcessHeap(),0,released);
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
    if (object && !supported) result=E_NOINTERFACE;
    else if (object && object->refs!=MAXDWORD) {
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
    drop_reference(iface,&remaining);
    return remaining;
}

HIMAGELIST WINAPI ImageList_Create(INT cx,INT cy,UINT flags,INT initial,INT grow)
{
    /* Empty 32-bit list only. There is no placeholder mask/backing and no
     * misleading success for a different storage/flags family. */
    if (cx<=0 || cy<=0 || flags!=ILC_COLOR32 || initial<0 || grow<0) return NULL;
    struct image_list *object=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*object));
    if (!object) return NULL;
    object->iface.lpVtbl=&list_vtable;
    object->refs=1;
    object->width=cx;
    object->height=cy;
    RtlEnterCriticalSection(&registry_lock);
    object->next=live_lists;
    live_lists=object;
    RtlLeaveCriticalSection(&registry_lock);
    return (HIMAGELIST)&object->iface;
}

BOOL WINAPI ImageList_Destroy(HIMAGELIST handle)
{
    ULONG remaining;
    return drop_reference(handle,&remaining);
}

BOOL WINAPI ImageList_GetIconSize(HIMAGELIST handle,INT *cx,INT *cy)
{
    if (!cx || !cy) return FALSE;
    INT width=0,height=0;
    RtlEnterCriticalSection(&registry_lock);
    struct image_list *object=*find_list(handle);
    if (object) {width=object->width;height=object->height;}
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
    if (object) {valid=TRUE;value=object->count;}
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

/* Preserve the exact IImageList vtable shape, even though only the two
 * getters are provided in this diagnostic. No mutation/draw claims. */
#define UNSUPPORTED(name,args) static HRESULT WINAPI name args { return E_NOTIMPL; }
UNSUPPORTED(not_add,(IImageList *list,HBITMAP image,HBITMAP mask,INT *index))
UNSUPPORTED(not_replace_icon,(IImageList *list,INT i,HICON icon,INT *index))
UNSUPPORTED(not_set_overlay,(IImageList *list,INT i,INT overlay))
UNSUPPORTED(not_replace,(IImageList *list,INT i,HBITMAP image,HBITMAP mask))
UNSUPPORTED(not_add_masked,(IImageList *list,HBITMAP image,COLORREF mask,INT *index))
UNSUPPORTED(not_draw,(IImageList *list,IMAGELISTDRAWPARAMS *params))
UNSUPPORTED(not_remove,(IImageList *list,INT i))
UNSUPPORTED(not_get_icon,(IImageList *list,INT i,UINT flags,HICON *out))
UNSUPPORTED(not_get_info,(IImageList *list,INT i,IMAGEINFO *out))
UNSUPPORTED(not_copy,(IImageList *list,INT dst,IUnknown *src,INT src_index,UINT flags))
UNSUPPORTED(not_merge,(IImageList *list,INT i,IUnknown *other,INT j,INT dx,INT dy,REFIID iid,void **out))
UNSUPPORTED(not_clone,(IImageList *list,REFIID iid,void **out))
UNSUPPORTED(not_get_rect,(IImageList *list,INT i,RECT *out))
UNSUPPORTED(not_set_size,(IImageList *list,INT cx,INT cy))
UNSUPPORTED(not_set_count,(IImageList *list,UINT count))
UNSUPPORTED(not_set_bk,(IImageList *list,COLORREF color,COLORREF *out))
UNSUPPORTED(not_get_bk,(IImageList *list,COLORREF *out))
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
    .Add=not_add,.ReplaceIcon=not_replace_icon,.SetOverlayImage=not_set_overlay,
    .Replace=not_replace,.AddMasked=not_add_masked,.Draw=not_draw,.Remove=not_remove,
    .GetIcon=not_get_icon,.GetImageInfo=not_get_info,.Copy=not_copy,.Merge=not_merge,
    .Clone=not_clone,.GetImageRect=not_get_rect,.GetIconSize=get_size_com,.SetIconSize=not_set_size,
    .GetImageCount=get_count_com,.SetImageCount=not_set_count,.SetBkColor=not_set_bk,
    .GetBkColor=not_get_bk,.BeginDrag=not_begin_drag,.EndDrag=not_end_drag,.DragEnter=not_drag_enter,
    .DragLeave=not_drag_leave,.DragMove=not_drag_move,.SetDragCursorImage=not_set_drag_image,
    .DragShowNolock=not_drag_show,.GetDragImage=not_get_drag_image,.GetItemFlags=not_get_flags,
    .GetOverlayImage=not_get_overlay,
};
