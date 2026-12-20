#include "alpha-pair.h"

#ifdef COMCTL_ALPHA_APPEND
struct staged_alpha_append;
#endif

struct image_pair {
    struct image_pair *next;
    UINT_PTR cookie;
    DWORD owner_tid;
    BOOL committed;
    struct image_list *lists[2];
    size_t written[2],total[2];
#ifdef COMCTL_ALPHA_APPEND
    struct staged_alpha_append *pending;
#endif
};
static struct image_pair *live_pairs;
static UINT_PTR last_cookie;

static struct image_pair **find_pair(UINT_PTR cookie)
{
    struct image_pair **at=&live_pairs;
    while (*at && (*at)->cookie!=cookie) at=&(*at)->next;
    return at;
}
static struct image_pair *owned_pair(UINT_PTR cookie,DWORD tid)
{
    struct image_pair *pair=*find_pair(cookie);
    return pair && pair->owner_tid==tid ? pair : NULL;
}

static struct image_strip *allocate_owned_alpha_strip(UINT edge,UINT count)
{
    struct image_strip *strip=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*strip));
    if (!strip) return NULL;
    strip->count=count;
    strip->dc=CreateCompatibleDC(NULL);
    if (!strip->dc) {free_strip(strip);return NULL;}
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
        .biWidth=(LONG)(edge*count),.biHeight=-(LONG)edge,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *pixels=NULL;
    strip->bitmap=CreateDIBSection(strip->dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    if (!strip->bitmap || !pixels) {free_strip(strip);return NULL;}
    HGDIOBJ previous=SelectObject(strip->dc,strip->bitmap);
    if (!previous || previous==HGDI_ERROR) {free_strip(strip);return NULL;}
    strip->private_alpha_pixels=pixels;
    strip->pixels=pixels;
    strip->stride=edge*count;
    return strip;
}

static struct image_list *allocate_alpha_strip(UINT edge,UINT count)
{
    struct image_list *list=new_list(edge,edge,FALSE);
    if (!list) return NULL;
    struct image_strip *strip=allocate_owned_alpha_strip(edge,count);
    if (!strip) {free_list(list);return NULL;}
    list->first=list->last=strip;
    list->count=count;
    return list;
}

UINT_PTR WINAPI ExecuteBeginOwnedImageListPair(UINT small_edge,UINT large_edge,UINT count)
{
    /* Bounded prototype sizes cannot overflow the width or pixel counts. */
    if (!small_edge || small_edge>=large_edge || large_edge>256 || !count || count>256) return 0;
    struct image_pair *pair=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*pair));
    if (!pair) return 0;
    pair->owner_tid=GetCurrentThreadId();
    pair->total[0]=(size_t)small_edge*small_edge*count;
    pair->total[1]=(size_t)large_edge*large_edge*count;
    pair->lists[0]=allocate_alpha_strip(small_edge,count);
    if (pair->lists[0]) pair->lists[1]=allocate_alpha_strip(large_edge,count);
    UINT_PTR cookie=0;
    if (pair->lists[1]) {
        RtlEnterCriticalSection(&registry_lock);
        if (last_cookie!=UINTPTR_MAX) {
            cookie=pair->cookie=++last_cookie;
            pair->next=live_pairs;
            live_pairs=pair;
        }
        RtlLeaveCriticalSection(&registry_lock);
    }
    if (!cookie) {
        if (pair->lists[0]) free_list(pair->lists[0]);
        if (pair->lists[1]) free_list(pair->lists[1]);
        HeapFree(GetProcessHeap(),0,pair);
    }
    return cookie;
}

static BOOL premultiplied(DWORD pixel)
{
    const DWORD alpha=pixel>>24;
    return (pixel&255u)<=alpha && ((pixel>>8)&255u)<=alpha && ((pixel>>16)&255u)<=alpha;
}

BOOL WINAPI ExecuteAppendOwnedImageListPixels(UINT_PTR owner,UINT which,UINT count,UINT64 low,UINT64 high)
{
    if (which>EXECUTE_PAIR_LARGE || !count || count>4) return FALSE;
    const DWORD pixel[]={ (DWORD)low,(DWORD)(low>>32),(DWORD)high,(DWORD)(high>>32) };
    for (UINT i=0;i<count;++i) if (!premultiplied(pixel[i])) return FALSE;
    BOOL accepted=FALSE;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct image_pair *pair=owned_pair(owner,tid);
    if (pair && !pair->committed && count<=pair->total[which]-pair->written[which]) {
        DWORD *const dst=pair->lists[which]->first->private_alpha_pixels+pair->written[which];
        for (UINT i=0;i<count;++i) dst[i]=pixel[i];
        pair->written[which]+=count;
        accepted=TRUE;
    }
    RtlLeaveCriticalSection(&registry_lock);
    return accepted;
}

BOOL WINAPI ExecuteCommitOwnedImageListPair(UINT_PTR owner)
{
    BOOL accepted=FALSE;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct image_pair *pair=owned_pair(owner,tid);
    if (pair && !pair->committed && pair->written[0]==pair->total[0] && pair->written[1]==pair->total[1]) {
        for (UINT i=0;i<2;++i) {
            struct image_list *list=pair->lists[i];
            list->pair_owned=TRUE;
            list->next=live_lists;
            live_lists=list;
        }
        pair->committed=TRUE;
        accepted=TRUE;
    }
    RtlLeaveCriticalSection(&registry_lock);
    return accepted;
}

HIMAGELIST WINAPI ExecuteBorrowOwnedImageListPair(UINT_PTR owner,UINT which)
{
    if (which>EXECUTE_PAIR_LARGE) return NULL;
    HIMAGELIST result=NULL;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    const struct image_pair *pair=owned_pair(owner,tid);
    if (pair && pair->committed) result=(HIMAGELIST)&pair->lists[which]->iface;
    RtlLeaveCriticalSection(&registry_lock);
    return result;
}

#ifdef COMCTL_ALPHA_APPEND
#include "alpha-append-impl.h"
#endif

BOOL WINAPI ExecuteRetireOwnedImageListPair(UINT_PTR owner)
{
    struct image_list *released[2]={NULL,NULL};
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    struct image_pair **const link=find_pair(owner),*pair=*link;
    if (!pair || pair->owner_tid!=tid) {
        RtlLeaveCriticalSection(&registry_lock);
        return FALSE;
    }
    *link=pair->next;
    for (UINT i=0;i<2;++i) {
        struct image_list *list=pair->lists[i];
        if (pair->committed) {
            ULONG unused;
            list->pair_owned=FALSE;
            released[i]=release_link_locked(find_list(list),&unused);
        } else released[i]=list;
    }
    RtlLeaveCriticalSection(&registry_lock);
    for (UINT i=0;i<2;++i) if (released[i]) free_list(released[i]);
#ifdef COMCTL_ALPHA_APPEND
    free_alpha_append(pair->pending);
#endif
    HeapFree(GetProcessHeap(),0,pair);
    return TRUE;
}

UINT64 WINAPI ExecuteTestReadOwnedImagePixel(UINT_PTR owner,UINT which,UINT index,UINT x,UINT y)
{
    if (which>EXECUTE_PAIR_LARGE) return 0;
    UINT64 sample=0;
    const DWORD tid=GetCurrentThreadId();
    RtlEnterCriticalSection(&registry_lock);
    const struct image_pair *pair=owned_pair(owner,tid);
    if (pair && pair->committed) {
        const struct image_list *list=pair->lists[which];
        const size_t width=list->width;
        if (index<(UINT)list->count && x<width && y<(UINT)list->height) {
            for (const struct image_strip *strip=list->first;strip;strip=strip->next) {
                if (index<(UINT)strip->first || index-(UINT)strip->first>=(UINT)strip->count) continue;
                const size_t column=index-(UINT)strip->first;
                sample=(UINT64_C(1)<<32)|strip->private_alpha_pixels[((size_t)y*strip->count+column)*width+x];
                break;
            }
        }
    }
    RtlLeaveCriticalSection(&registry_lock);
    return sample;
}
