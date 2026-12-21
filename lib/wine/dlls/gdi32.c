#define _GDI32_
#include <windows.h>
#include <winspool.h>
#include <limits.h>
#include <stdint.h>
#include "wine/list.h"
#include "wine-gdi-types.h"
#include "../../process/process-services.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

/* Wine's Unix mutex is recursive. Use the existing guest NTDLL lock so it
 * remains recursive across GDI_GetObjPtr / GDI_inc_ref_count. */
static RTL_CRITICAL_SECTION gdi_lock={.LockCount=-1};
__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
#define pthread_mutex_lock RtlEnterCriticalSection
#define pthread_mutex_unlock RtlLeaveCriticalSection
#define TRACE(...)
#define WARN(...)
#define ERR(...)
#define FIXME(...)
#define TRACE_ON(channel) 0
#define dump_gdi_objects() ((void)0)
#define assert(x) ((void)0)
#define RtlSetLastWin32Error(code) __writegsdword(0x68,(code)) /* AMD64 TEB.LastErrorValue */

static GDI_SHARED_MEMORY shared_handles;
static GDI_SHARED_MEMORY *const gdi_shared=&shared_handles;
static GDI_HANDLE_ENTRY *next_free,*next_unused=shared_handles.Handles+32;
static const struct gdi_obj_funcs dc_funcs,brush_funcs;

#define malloc(n) HeapAlloc(GetProcessHeap(),0,n)
#define calloc(c,n) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(c)*(n))
#define free(p) HeapFree(GetProcessHeap(),0,p)
#define alloc_dc_attr() calloc(1,sizeof(DC_ATTR))
#define free_dc_attr free
static void free_dc_ptr(DC *);
static void EMFDC_DeleteDC(DC_ATTR *);
static BOOL NtGdiDeleteObjectApp(HGDIOBJ);
static DWORD get_object_type(HGDIOBJ);
static HANDLE NtGdiGetDCObject(HDC, UINT);

struct gdi_dc_funcs {
    HBRUSH (*pSelectBrush)(PHYSDEV,HBRUSH,const struct brush_pattern *);
    BOOL (*pCreateDC)(PHYSDEV *,void *,void *,void *);
};
static HBRUSH select_brush(PHYSDEV dev,HBRUSH brush,const struct brush_pattern *pattern)
{
    return brush;
}
static BOOL attach_display(PHYSDEV *dev,void *a,void *b,void *c) { return TRUE; }
static const struct gdi_dc_funcs null_driver={.pSelectBrush=select_brush};
static const struct gdi_dc_funcs font_driver={.pCreateDC=attach_display};
#define GET_DC_PHYSDEV(dc,fn) ((dc)->physDev)
static BOOL store_brush_pattern(const LOGBRUSH *,struct brush_pattern *);
static void free_brush_pattern(struct brush_pattern *pattern) { free(pattern->info); }
static HBRUSH white_brush,black_brush,hollow_brush,dc_brush;
static HBRUSH create_hollow_brush(void);
static HPEN black_pen,white_pen,null_pen,dc_pen;
static HFONT system_font,default_gui_font;
static HPALETTE default_palette;
static HPALETTE get_default_palette(void);
static HFONT get_stock_font(BOOL gui);
static HFONT get_system_font(void) { return get_stock_font(FALSE); }
HGDIOBJ WINAPI GetStockObject(int index)
{
    if (index==DEFAULT_PALETTE) return get_default_palette();
    if (index==SYSTEM_FONT) return get_system_font();
    if (index==DEFAULT_GUI_FONT) return get_stock_font(TRUE);
    if (index==WHITE_BRUSH || index==BLACK_BRUSH || index==HOLLOW_BRUSH || index==DC_BRUSH) {
        pthread_mutex_lock(&gdi_lock);
        HBRUSH *slot=index==WHITE_BRUSH ? &white_brush : index==BLACK_BRUSH ? &black_brush :
            index==DC_BRUSH ? &dc_brush : &hollow_brush;
        if (!*slot) *slot=index==HOLLOW_BRUSH ? create_hollow_brush() :
            CreateSolidBrush(index==WHITE_BRUSH ? RGB(255,255,255) : RGB(0,0,0));
        HBRUSH result=*slot;
        pthread_mutex_unlock(&gdi_lock);
        return result;
    }
    HPEN *stock;
    COLORREF color=RGB(0,0,0);
    switch (index) {
    case BLACK_PEN: stock=&black_pen; break;
    case DC_PEN: stock=&dc_pen; break;
    case WHITE_PEN: stock=&white_pen; color=RGB(255,255,255); break;
    case NULL_PEN: stock=&null_pen; break;
    default: return NULL;
    }
    pthread_mutex_lock(&gdi_lock);
    if (!*stock) *stock=CreatePen(index==NULL_PEN ? PS_NULL : PS_SOLID,1,color);
    HPEN result=*stock;
    pthread_mutex_unlock(&gdi_lock);
    return result;
}

typedef struct {
    RECT rect;
    int stride, bit_count, color_table_size;
    struct { void *ptr; } bits;
    const RGBQUAD *color_table;
} dib_info;
struct cosmetic_pen {
    struct gdi_obj_header header;
    COLORREF color;
    BOOL invisible;
    BOOL alternate;
    BOOL geometric;
};
struct dib_bitmap {
    struct gdi_obj_header header;
    LONG width,height;
    UINT stride,bpp,colors_used,colors_important;
    DWORD compression;
    BOOL dib_section;
    BYTE *external_bits;
    HANDLE section;
    DWORD offset;
    HDC memory_dc;
    RGBQUAD colors[256];
    BYTE bits[];
};
_Static_assert(offsetof(struct dib_bitmap,bits)%4==0, "DIB pixel alignment");
static HBITMAP stock_bitmap;
static inline const RGBQUAD *get_dib_color_table(const dib_info *dib) { return dib->color_table; }
/* Freestanding implementation for Wine's indexed solid-rectangle primitive. */
static void *gdi_memset(void *dst,int value,SIZE_T size)
{
    __stosb(dst,value,size);
    return dst;
}
struct registered_font_resource;
/* Independent 16.16 pixel scales per design unit. */
struct sfnt_scale { UINT x,y; };
struct window_dc_raster {
    LONG refs;
    INT width,height;
    DWORD pixels[];
};
struct window_dc_backing {
    LONG refs;
    volatile LONG glass_child;
    volatile LONG upload_serial;
    struct window_dc_raster *current;
};
typedef struct browser_device {
    struct gdi_physdev dev;
    volatile LONG cancel_epoch;
    dib_info dib;
    HBITMAP bitmap;
    INT dpi_scale;
    BOOL display_metrics_only;
    TEXTMETRICW selected_metrics;
    struct registered_font_resource *selected_face;
    struct sfnt_scale selected_scale;
    BYTE selected_quality;
    HWND hwnd;
    HMENU menu;
    DWORD tid;
    struct window_dc_backing *window_backing;
    struct window_dc_raster *borrowed_raster;
    BOOL borrowed_window_dc;
    INT pixel_format;
    struct browser_device *next;
} browser_device;
static browser_device *devices;

static void release_window_raster(struct window_dc_raster *raster)
{
    if (raster && !InterlockedDecrement(&raster->refs)) free(raster);
}

/* The shared backing holds the current raster. A common DC pins its own
 * reference so a resize on the window thread cannot invalidate pixels
 * during a GDI operation or presentation on another thread. Wine acquires
 * the outermost DC reference under gdi_lock. Refresh only at that point,
 * leaving the DC's selected objects, mapping and application clip intact. */
static void refresh_window_dc(DC *dc)
{
    if (dc->physDev==&dc->nulldrv) return;
    browser_device *view=(browser_device *)dc->physDev;
    if (!view->window_backing) return;
    struct window_dc_raster *raster=view->window_backing->current;
    if (view->borrowed_window_dc) {
        if (view->borrowed_raster==raster) return;
        InterlockedIncrement(&raster->refs);
        release_window_raster(view->borrowed_raster);
        view->borrowed_raster=raster;
    } else if (view->dib.bits.ptr==raster->pixels) return;
    view->dib.bits.ptr=raster->pixels;
    view->dib.stride=raster->width*4;
    dc->attr->vis_rect=dc->device_rect=(RECT){0,0,raster->width,raster->height};
}

/* Window ownership stays on the GUI thread. Only common DCs may
 * borrow a backing store from another thread in the same process. */
static HDC find_window_dc(HWND hwnd,BOOL own_thread)
{
    HDC hdc=NULL;
    pthread_mutex_lock(&gdi_lock);
    for (browser_device *p=devices;p;p=p->next)
        if (p->hwnd==hwnd && (!own_thread || p->tid==GetCurrentThreadId())) { hdc=p->dev.hdc; break; }
    pthread_mutex_unlock(&gdi_lock);
    return hdc;
}
HDC DisplayWindowDC(HWND hwnd) { return find_window_dc(hwnd,TRUE); }

DWORD WINAPI ExecuteGdiHandleCount(void)
{
    DWORD count=0;
    pthread_mutex_lock(&gdi_lock);
    for (GDI_HANDLE_ENTRY *entry=shared_handles.Handles+32;entry<next_unused;entry++)
        if (entry->Type) count++;
    pthread_mutex_unlock(&gdi_lock);
    return count;
}
#define memset gdi_memset
#include "wine-functions.inc"
#undef memset
#include "wine-gdi-charset.inc"

/* Wine gdi32/dc.c stores the callback on the DC's shared attributes. */
INT WINAPI SetAbortProc(HDC hdc, ABORTPROC callback)
{
    DC *dc = get_dc_ptr(hdc);
    if (!dc) return FALSE;
    dc->attr->abort_proc = (UINT_PTR)callback;
    release_dc_ptr(dc);
    return TRUE;
}

static DWORD get_object_type(HGDIOBJ object)
{
    pthread_mutex_lock(&gdi_lock);
    GDI_HANDLE_ENTRY *entry = handle_entry(object);
    DWORD type = entry ? entry->ExtType << NTGDI_HANDLE_TYPE_SHIFT : 0;
    if (type == NTGDI_OBJ_DC) {
        DC *dc = (DC *)entry_obj(entry);
        if (dc->attr->emf) type = NTGDI_OBJ_ENHMETADC;
        else if (dc->physDev != &dc->nulldrv && ((browser_device *)dc->physDev)->bitmap)
            type = NTGDI_OBJ_MEMDC;
    }
    pthread_mutex_unlock(&gdi_lock);
    return type;
}

static HANDLE NtGdiGetDCObject(HDC handle, UINT type)
{
    DC *dc = get_dc_ptr(handle);
    HGDIOBJ object = NULL;
    if (!dc) return NULL;
    switch (type) {
    case NTGDI_OBJ_EXTPEN:
    case NTGDI_OBJ_PEN: object = dc->hPen; break;
    case NTGDI_OBJ_BRUSH: object = dc->hBrush; break;
    case NTGDI_OBJ_PAL: object = dc->hPalette; break;
    case NTGDI_OBJ_FONT: object = dc->hFont; break;
    case NTGDI_OBJ_SURF:
        if (dc->physDev != &dc->nulldrv) object = ((browser_device *)dc->physDev)->bitmap;
        break;
    }
    release_dc_ptr(dc);
    return object;
}

/* Wine's win32u region algorithms run in the same guest heap/handle table as
 * our brushes and DCs. No Windows host region or HGDIOBJ crosses this boundary. */
static void *region_memcpy(void *dst, const void *src, SIZE_T size)
{
    __movsb(dst, src, size);
    return dst;
}
#include "gdi-palette.h"

/* Logical HFONT objects are independent of physical font discovery. Adapted
 * from Wine gdi32/text.c and win32u/font.c (NtGdiHfontCreate/FONT_GetObjectW).
 * Do not perform a font lookup here: even an absent face is a valid request. */
struct logical_font {
    struct gdi_obj_header header;
    LOGFONTW logfont;
};
HFONT WINAPI CreateFontIndirectW(const LOGFONTW *request)
{
    if (!request) return NULL;
    struct logical_font *font=malloc(sizeof(*font));
    if (!font) return NULL;
    region_memcpy(&font->logfont,request,sizeof(*request));
    HFONT handle=alloc_gdi_handle(&font->header,NTGDI_OBJ_FONT,NULL);
    if (!handle) free(font);
    return handle;
}
static HFONT get_stock_font(BOOL gui)
{
    /* Wine win32u/gdiobj.c's ANSI, 96-DPI stock descriptors. Use the
     * character height of the GUI font for non-client text metrics. */
    static const LOGFONTW request={
        .lfHeight=16,.lfWidth=7,.lfWeight=FW_BOLD,.lfCharSet=ANSI_CHARSET,
        .lfPitchAndFamily=VARIABLE_PITCH|FF_SWISS,.lfFaceName=L"System",
    };
    static const LOGFONTW ui={
        .lfHeight=-11,.lfWeight=FW_NORMAL,.lfCharSet=ANSI_CHARSET,
        .lfPitchAndFamily=VARIABLE_PITCH|FF_SWISS,.lfFaceName=L"MS Shell Dlg",
    };
    HFONT *slot=gui ? &default_gui_font : &system_font;
    pthread_mutex_lock(&gdi_lock);
    if (!*slot) {
        HFONT handle=CreateFontIndirectW(gui ? &ui : &request);
        struct logical_font *font=GDI_GetObjPtr(handle,NTGDI_OBJ_FONT);
        if (font) {
            font->header.system=TRUE;
            *slot=handle;
            GDI_ReleaseObj(handle);
        }
    }
    HFONT handle=*slot;
    pthread_mutex_unlock(&gdi_lock);
    return handle;
}
#include "gdi-sfnt-metrics.h"
#include "../../process/font.h"
#include "gdi-sfnt-outline.h"
__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(LPCWCH,SIZE_T,LPCWCH,SIZE_T,BOOLEAN);
struct registered_font_resource {
    struct registered_font_resource *next;
    HANDLE token;
    WCHAR *path; /* NULL for private, never-enumerable memory registrations. */
    UINT path_length;
    DWORD flags;
    DWORD byte_size;
    SIZE_T references;
    struct gdi_face_design face;
    struct dwrite_font_snapshot snapshot;
    BYTE bytes[];
};
static struct registered_font_resource *registered_fonts;
/* Immutable rows shared by DirectWrite sets. The registry owns one reference
 * until the next enumerable file registration change. Existing faces keep
 * the old rows alive independently of the registration. */
struct font_collection {
    LONG references;
    UINT count;
    struct dwrite_font_entry rows[];
};
static struct font_collection *current_collection;
static void release_collection(struct font_collection *collection);
static DWORD next_memory_font;

static BOOL read_font_design(struct registered_font_resource *font,DWORD size)
{
    struct font_design_request q={(uintptr_t)font->bytes,(uintptr_t)&font->face,
                                  (uintptr_t)&font->snapshot,size};
    unsigned status=GuiRequest(NULL,EXECUTE_FONT_DESIGN,0,(unsigned *)&q);
    if (status) return status==2;
    if (!sfnt_read_face((struct sfnt_view){font->bytes,size},&font->face)) return FALSE;
    font->snapshot=(struct dwrite_font_snapshot){0};
    sfnt_snapshot(&font->face,&font->snapshot);
    return TRUE;
}

HANDLE WINAPI AddFontMemResourceEx(PVOID bytes,DWORD size,PVOID reserved,DWORD *count)
{
    if (!bytes || !size || reserved || !count) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    SIZE_T allocation=sizeof(struct registered_font_resource)+(SIZE_T)size;
    if (allocation<sizeof(struct registered_font_resource)) return NULL;
    struct registered_font_resource *font=malloc(allocation);
    if (!font) return NULL;
    /* Preserve a real selected face even after the caller reuses its
     * input bytes or unregisters it; only outstanding DCs retain it. */
    region_memcpy(font->bytes,bytes,size);
    if (!read_font_design(font,size)) {
        free(font);
        return NULL;
    }
    pthread_mutex_lock(&gdi_lock);
    if (next_memory_font==MAXDWORD) {
        pthread_mutex_unlock(&gdi_lock);
        free(font);
        return NULL;
    }
    /* Opaque process-local cookie, never passed to CloseHandle. */
    font->token=(HANDLE)(ULONG_PTR)(0x4d46000000000000ull | ++next_memory_font);
    font->path=NULL;
    font->path_length=0;
    font->flags=FR_PRIVATE|FR_NOT_ENUM;
    font->byte_size=size;
    font->references=1;
    font->next=registered_fonts;
    registered_fonts=font;
    HANDLE token=font->token;
    pthread_mutex_unlock(&gdi_lock);
    *count=1;
    return token;
}

static void release_gdi_face(struct registered_font_resource *face)
{
    if (!face) return;
    pthread_mutex_lock(&gdi_lock);
    BOOL destroy=!--face->references;
    pthread_mutex_unlock(&gdi_lock);
    if (destroy) {
        if (face->path) free(face->path);
        free(face);
    }
}

BOOL WINAPI RemoveFontMemResourceEx(HANDLE token)
{
    if (!token) return FALSE;
    pthread_mutex_lock(&gdi_lock);
    struct registered_font_resource **cursor=&registered_fonts;
    while (*cursor && (*cursor)->token!=token) cursor=&(*cursor)->next;
    struct registered_font_resource *removed=*cursor;
    if (removed) *cursor=removed->next;
    pthread_mutex_unlock(&gdi_lock);
    if (!removed) return FALSE;
    release_gdi_face(removed);
    return TRUE;
}

/* Compact registration deliberately supports explicit drive-absolute guest
 * paths only, and process-private records only. No host discovery, relative
 * search, aliases, registered Windows Fonts directory, or global installation. */
static UINT private_font_path_length(const WCHAR *path,DWORD flags,const void *reserved)
{
    if (!path || reserved || !(flags&FR_PRIVATE) || (flags&~(FR_PRIVATE|FR_NOT_ENUM)))
        return 0;
    WCHAR drive=path[0]|32;
    if (drive<L'a' || drive>L'z' || path[1]!=L':' || path[2]!=L'\\') return 0;
    UINT segment=3;
    for (UINT i=3;i<32767;i++) {
        WCHAR c=path[i];
        if (!c || c==L'\\') {
            UINT size=i-segment;
            if (!size || path[i-1]==L' ' || path[i-1]==L'.') return 0;
            if (!c) return i;
            segment=i+1;
        } else if (c<L' ' || c==L'/' || c==L':' || c==L'*' || c==L'?' ||
                   c==L'<' || c==L'>' || c==L'|' || c==L'"') return 0;
    }
    return 0;
}

static BOOL gdi_read_bytes(HANDLE file,BYTE *buffer,DWORD length)
{
    while (length) {
        /* Keep large reads on the provider's inline path, with one allocation
         * even when the file spans many transfer blocks. */
        DWORD chunk=length>8*1024*1024 ? 8*1024*1024 : length,done=0;
        if (!ReadFile(file,buffer,chunk,&done,NULL) || !done || done>chunk) return FALSE;
        length-=done;
        buffer+=done;
    }
    return TRUE;
}

static BOOL font_read_at(HANDLE file,DWORD offset,BYTE *buffer,DWORD length)
{
    LARGE_INTEGER pos={.QuadPart=offset};
    return SetFilePointerEx(file,pos,NULL,FILE_BEGIN) && gdi_read_bytes(file,buffer,length);
}

static void font_put_u32(BYTE *p,DWORD v)
{
    p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v;
}

/* Table offsets in a collection are file-relative. Build a standalone
 * face for the existing SFNT parser and GetFontData without copying the
 * other fonts or keeping the collection open. */
static struct registered_font_resource *read_collection_face(HANDLE file,DWORD size,DWORD offset)
{
    BYTE directory[12+16*128],header[12];
    if (!gdi_read_bytes(file,header,sizeof(header)) ||
        sfnt_u32(header)!=sfnt_u32((const BYTE *)"ttcf") ||
        offset>size || size-offset<12 || !font_read_at(file,offset,directory,12) ||
        sfnt_u32(directory)!=0x10000) return NULL;
    UINT count=sfnt_u16(directory+4);
    DWORD length=12+count*16;
    if (!count || length>sizeof(directory) || length>size-offset ||
        !gdi_read_bytes(file,directory+12,length-12)) return NULL;
    for (UINT i=0;i<count;i++) {
        const BYTE *row=directory+12+16*i;
        DWORD at=sfnt_u32(row+8),n=sfnt_u32(row+12);
        if (at>size || n>size-at || n>size-length || length+n>MAXDWORD-3) return NULL;
        length=(length+n+3)&~3u;
        if (length>size && i+1<count) return NULL;
    }
    struct registered_font_resource *font=malloc(sizeof(*font)+(SIZE_T)length);
    if (!font) return NULL;
    DWORD at=12+count*16;
    region_memcpy(font->bytes,directory,at);
    BYTE *adjustment=NULL;
    for (UINT i=0;i<count;i++) {
        BYTE *row=font->bytes+12+16*i;
        DWORD n=sfnt_u32(row+12);
        if (!font_read_at(file,sfnt_u32(row+8),font->bytes+at,n)) {
            free(font);
            return NULL;
        }
        if (sfnt_u32(row)==sfnt_u32((const BYTE *)"head") && n>=12) adjustment=font->bytes+at+8;
        font_put_u32(row+8,at);
        at+=n;
        while (at%4) font->bytes[at++]=0;
    }
    if (adjustment) {
        DWORD check=0xb1b0afba;
        font_put_u32(adjustment,0);
        for (DWORD i=0;i<length;i+=4) check-=sfnt_u32(font->bytes+i);
        font_put_u32(adjustment,check);
    }
    font->byte_size=length;
    return font;
}

static struct registered_font_resource *read_file_face_at(const WCHAR *path,DWORD offset)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return NULL;
    struct registered_font_resource *font=NULL;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file,&size) && !size.HighPart && size.LowPart>=12) {
        if (offset) font=read_collection_face(file,size.LowPart,offset);
        else if ((font=malloc(sizeof(*font)+(SIZE_T)size.LowPart)))
            font->byte_size=gdi_read_bytes(file,font->bytes,size.LowPart) ? size.LowPart : 0;
    }
    if (!CloseHandle(file) || !font || !font->byte_size || !read_font_design(font,font->byte_size)) {
        if (font) free(font);
        return NULL;
    }
    font->path=NULL;
    font->path_length=0;
    font->flags=0;
    font->token=NULL;
    font->references=1;
    return font;
}

INT WINAPI AddFontResourceExW(const WCHAR *path,DWORD flags,void *reserved)
{
    UINT path_length=private_font_path_length(path,flags,reserved);
    if (!path_length) return 0;
    struct registered_font_resource *font=read_file_face_at(path,0);
    if (!font) return 0;
    font->path=malloc((SIZE_T)(path_length+1)*sizeof(*path));
    if (!font->path) { free(font); return 0; }
    region_memcpy(font->path,path,(SIZE_T)(path_length+1)*sizeof(*path));
    font->path_length=path_length;
    font->flags=flags;
    pthread_mutex_lock(&gdi_lock);
    font->next=registered_fonts;
    registered_fonts=font;
    struct font_collection *old=NULL;
    if (!(flags&FR_NOT_ENUM)) { old=current_collection; current_collection=NULL; }
    pthread_mutex_unlock(&gdi_lock);
    release_collection(old);
    return 1;
}

BOOL WINAPI RemoveFontResourceExW(const WCHAR *path,DWORD flags,void *reserved)
{
    UINT path_length=private_font_path_length(path,flags,reserved);
    if (!path_length) return FALSE;
    pthread_mutex_lock(&gdi_lock);
    struct registered_font_resource **cursor=&registered_fonts;
    while (*cursor) {
        const struct registered_font_resource *font=*cursor;
        if (font->path && font->flags==flags && font->path_length==path_length &&
            !RtlCompareUnicodeStrings(font->path,path_length,path,path_length,TRUE))
            break;
        cursor=&(*cursor)->next;
    }
    struct registered_font_resource *removed=*cursor;
    struct font_collection *old=NULL;
    if (removed) {
        *cursor=removed->next;
        if (!(flags&FR_NOT_ENUM)) { old=current_collection; current_collection=NULL; }
    }
    pthread_mutex_unlock(&gdi_lock);
    release_collection(old);
    if (!removed) return FALSE;
    release_gdi_face(removed);
    return TRUE;
}

static UINT face_name_length(const WCHAR name[LF_FACESIZE])
{
    UINT n=0;
    while (n<LF_FACESIZE && name[n]) ++n;
    return n;
}

#include "gdi-font-enum.h"

static HRESULT snapshot_font_set(void **result,UINT *count,BOOL retain_faces)
{
    *result=NULL;
    *count=0;
    SIZE_T stride=retain_faces ? sizeof(struct dwrite_font_entry) : sizeof(struct dwrite_font_snapshot);
    SIZE_T capacity=0;
    pthread_mutex_lock(&gdi_lock);
    if (retain_faces && current_collection) {
        InterlockedIncrement(&current_collection->references);
        *count=current_collection->count;
        *result=current_collection->rows;
        pthread_mutex_unlock(&gdi_lock);
        return S_OK;
    }
    for (const struct registered_font_resource *font=registered_fonts;font;font=font->next)
        if (font->path && !(font->flags&FR_NOT_ENUM) && font->snapshot.glyph_count) ++capacity;
    if (capacity>UINT_MAX || capacity>(~(SIZE_T)0-sizeof(struct font_collection))/stride) {
        pthread_mutex_unlock(&gdi_lock);
        return E_OUTOFMEMORY;
    }
    BYTE *rows=NULL;
    if (capacity && retain_faces) {
        current_collection=HeapAlloc(GetProcessHeap(),0,sizeof(*current_collection)+capacity*stride);
        if (current_collection) {
            current_collection->references=2;
            current_collection->count=capacity;
            rows=(BYTE *)current_collection->rows;
        }
    } else if (capacity) rows=HeapAlloc(GetProcessHeap(),0,capacity*stride);
    if (capacity && !rows) {
        pthread_mutex_unlock(&gdi_lock);
        return E_OUTOFMEMORY;
    }
    for (struct registered_font_resource *font=registered_fonts;font;font=font->next) {
        if (!font->path || (font->flags&FR_NOT_ENUM)) continue;
        if (!font->snapshot.glyph_count) continue;
        struct dwrite_font_snapshot *row=(void *)(rows+*count*stride);
        *row=font->snapshot;
        if (retain_faces)
        {
            ++font->references;
            ((struct dwrite_font_entry *)row)->face=font;
        }
        ++*count;
    }
    pthread_mutex_unlock(&gdi_lock);
    *result=rows;
    return S_OK;
}

HRESULT WINAPI ExecuteSnapshotFontSet(struct dwrite_font_snapshot **result,UINT *count)
{
    void *rows;
    HRESULT hr=snapshot_font_set(&rows,count,FALSE);
    *result=rows;
    return hr;
}

HRESULT WINAPI ExecuteRetainFontSet(struct dwrite_font_entry **result,UINT *count)
{
    void *rows;
    HRESULT hr=snapshot_font_set(&rows,count,TRUE);
    *result=rows;
    return hr;
}

static void release_collection(struct font_collection *collection)
{
    if (!collection || InterlockedDecrement(&collection->references)) return;
    for (UINT i=0;i<collection->count;++i) release_gdi_face(collection->rows[i].face);
    HeapFree(GetProcessHeap(),0,collection);
}

void WINAPI ExecuteReleaseFontSet(struct dwrite_font_entry *rows,UINT count)
{
    if (rows) release_collection(CONTAINING_RECORD(rows,struct font_collection,rows));
}

HRESULT WINAPI ExecuteFontAdvances(const struct registered_font_resource *font,UINT count,
                                    const UINT16 *glyphs,INT32 *advances)
{
    if (count && (!glyphs || !advances)) return E_INVALIDARG;
    const struct gdi_face_design *face=&font->face;
    for (UINT i=0;i<count;i++) {
        if (glyphs[i]>=face->glyph_count) return E_INVALIDARG;
        UINT index=min(glyphs[i],face->full_metrics-1);
        advances[i]=sfnt_u16(face->advances.bytes+4*index);
    }
    return S_OK;
}

BOOL WINAPI ExecuteFontGlyphRun(const struct registered_font_resource *font,const UINT32 *input,
                                UINT count,UINT16 *output)
{
    struct sfnt_view map=font->face.char_map;
    if (!map.bytes || map.size>32768 || (UINT64)count*64<map.size) return FALSE;
    struct font_glyph_request q={(uintptr_t)map.bytes,(uintptr_t)input,(uintptr_t)output,
                                 map.size,count,font->face.glyph_count};
    return GuiRequest(NULL,EXECUTE_FONT_DESIGN,1,(unsigned *)&q)==1;
}

UINT16 WINAPI ExecuteFontGlyphIndex(const struct registered_font_resource *font,UINT32 scalar)
{
    UINT index=sfnt_glyph_index(&font->face,scalar);
    return index<font->face.glyph_count ? index : 0;
}

#include "gdi-installed-font.h"

/* Use the same Wine UI faces in application DCs and USER32 edit controls.
 * Keep the fallback private and out of the application's font collection.
 * The logical HFONT is unchanged, GetTextFaceW reports the realized face. */
static struct registered_font_resource *ui_face(const LOGFONTW *request,UINT length)
{
    static const WCHAR *const names[]={L"System",L"Tahoma",L"MS Shell Dlg",L"MS Shell Dlg 2",L"Segoe UI",L"Microsoft Sans Serif"};
    static struct registered_font_resource *cache[2];
    BOOL bold=request->lfWeight>=FW_SEMIBOLD;
    if (request->lfItalic || (request->lfCharSet!=DEFAULT_CHARSET && request->lfCharSet!=ANSI_CHARSET))
        return NULL;
    UINT i;
    for (i=0;i<ARRAYSIZE(names);i++)
        if (!RtlCompareUnicodeStrings(request->lfFaceName,length,names[i],face_name_length(names[i]),TRUE))
            break;
    if (i==ARRAYSIZE(names)) return NULL;
    if (cache[bold]) return cache[bold];

    HMODULE module=GetModuleHandleW(L"gdi32.dll");
    HRSRC resource=module ? FindResourceW(module,MAKEINTRESOURCEW(17201+bold),MAKEINTRESOURCEW(10)) : NULL;
    if (!resource) return NULL;
    DWORD size=SizeofResource(module,resource);
    const void *data=LockResource(LoadResource(module,resource));
    if (!size || !data) return NULL;
    struct registered_font_resource *font=calloc(1,sizeof(*font)+(SIZE_T)size);
    if (!font) return NULL;
    region_memcpy(font->bytes,data,size);
    if (!read_font_design(font,size)) { free(font); return NULL; }
    font->byte_size=size;
    font->references=1;
    cache[bold]=font;
    return font;
}

static BOOL selected_font_metrics(const struct gdi_face_design *face,const LOGFONTW *request,
                                  BYTE charset,TEXTMETRICW *tm,struct sfnt_scale *scale)
{
    if (!sfnt_text_metrics(face,request,charset,tm,&scale->y)) return FALSE;
    scale->x=scale->y;
    /* Wine win32u/font.c scales the natural average width of the strike.
     * EnumFontFamiliesEx also supplies this field in each LOGFONT. */
    UINT width=request->lfWidth<0 ? 0u-(UINT)request->lfWidth : (UINT)request->lfWidth;
    if (request->lfHeight && width && width<=(UINT)tm->tmHeight*100) {
        UINT average_width=tm->tmAveCharWidth;
        ULONGLONG x=((ULONGLONG)scale->y*width+average_width/2)/average_width;
        ULONGLONG maximum=((ULONGLONG)tm->tmMaxCharWidth*width+average_width/2)/average_width;
        if (x && x<=INT_MAX && maximum<=INT_MAX) {
            scale->x=(UINT)x;
            tm->tmAveCharWidth=width;
            tm->tmMaxCharWidth=(INT)maximum;
        }
    }
    return TRUE;
}

/* Called while holding the GDI registry/selection lock. */
static struct registered_font_resource *realize_gdi_face(const LOGFONTW *request,
                                                     TEXTMETRICW *metrics,struct sfnt_scale *scale)
{
    /* Prefer exact registered faces over the built-in UI fallback. */
    UINT length=face_name_length(request->lfFaceName);
    if (!length || length==LF_FACESIZE || request->lfEscapement || request->lfOrientation)
        return NULL;
    UINT weight=request->lfWeight ? request->lfWeight : FW_NORMAL;
    for (struct registered_font_resource *res=registered_fonts;res;res=res->next) {
        const struct gdi_face_design *face=&res->face;
        if (weight!=face->weight || (request->lfItalic!=0)!=face->italic ||
            RtlCompareUnicodeStrings(request->lfFaceName,length,face->family,
                                     face_name_length(face->family),TRUE)) continue;
        BYTE charset=request->lfCharSet;
        if (charset==DEFAULT_CHARSET) charset=(face->charsets&1) ? ANSI_CHARSET : HANGEUL_CHARSET;
        if (((charset==ANSI_CHARSET && (face->charsets&1)) ||
             (charset==HANGEUL_CHARSET && (face->charsets&2))) &&
            selected_font_metrics(face,request,charset,metrics,scale)) {
            res->references++;
            return res;
        }
    }
    struct registered_font_resource *installed=installed_face(request,length);
    if (installed) {
        BYTE charset=request->lfCharSet;
        if (charset==DEFAULT_CHARSET) charset=(installed->face.charsets&1) ? ANSI_CHARSET : HANGEUL_CHARSET;
        if (((charset==ANSI_CHARSET && (installed->face.charsets&1)) ||
             (charset==HANGEUL_CHARSET && (installed->face.charsets&2))) &&
            selected_font_metrics(&installed->face,request,charset,metrics,scale)) {
            installed->references++;
            return installed;
        }
    }
    struct registered_font_resource *fallback=ui_face(request,length);
    if (fallback && selected_font_metrics(&fallback->face,request,ANSI_CHARSET,metrics,scale)) {
        fallback->references++;
        return fallback;
    }
    return NULL;
}

/* Keep the initial SYSTEM_FONT and subsequent SelectObject calls on the
 * same realization path. The font object is locked by the caller. */
static void select_device_font(DC *dc,const LOGFONTW *request)
{
    if (dc->physDev==&dc->nulldrv) return;
    browser_device *device=(browser_device *)dc->physDev;
    struct registered_font_resource *prior=device->selected_face;
    device->selected_face=realize_gdi_face(request,&device->selected_metrics,&device->selected_scale);
    device->selected_quality=request->lfQuality;
    release_gdi_face(prior);
}

static void init_device_font(DC *dc)
{
    struct logical_font *font=GDI_GetObjPtr(dc->hFont,NTGDI_OBJ_FONT);
    if (font) {
        select_device_font(dc,&font->logfont);
        GDI_ReleaseObj(dc->hFont);
    }
}

#include "gdi-font-widths.h"
BOOL WINAPI GetTextMetricsW(HDC hdc,TEXTMETRICW *metrics)
{
    if (!metrics) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    browser_device *device=(browser_device *)dc->physDev;
    BOOL result=dc->physDev!=&dc->nulldrv && device->selected_face &&
                dc->attr->map_mode==MM_TEXT;
    if (result) region_memcpy(metrics,&device->selected_metrics,sizeof(*metrics));
    release_dc_ptr(dc);
    return result;
}

/* Wine's font driver fetches file or table bytes from the selected face.
 * This DC already retains the exact source of its registered TrueType face. */
DWORD WINAPI GetFontData(HDC hdc,DWORD tag,DWORD offset,void *buffer,DWORD length)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return GDI_ERROR;
    DWORD result=GDI_ERROR;
    if (dc->physDev!=&dc->nulldrv) {
        const struct registered_font_resource *font=((browser_device *)dc->physDev)->selected_face;
        if (font) {
            struct sfnt_view file={font->bytes,font->byte_size};
            struct sfnt_view data=tag ? sfnt_table(file,sfnt_u16(file.bytes+4),
                                                   __builtin_bswap32(tag)) : file;
            if (data.bytes && offset<data.size) {
                result=data.size;
                if (buffer && length) {
                    result=min(length,data.size-offset);
                    region_memcpy(buffer,data.bytes+offset,result);
                }
            }
        }
    }
    release_dc_ptr(dc);
    return result;
}

/* Wine maps individual WCHARs and selects the font's default glyph for
 * missing characters unless GGI_MARK_NONEXISTING_GLYPHS was requested. */
DWORD WINAPI GetGlyphIndicesW(HDC hdc,const WCHAR *text,INT count,WORD *indices,DWORD flags)
{
    if (count<0 || (count && (!text || !indices))) return GDI_ERROR;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return GDI_ERROR;
    const struct registered_font_resource *font=dc->physDev!=&dc->nulldrv ?
        ((browser_device *)dc->physDev)->selected_face : NULL;
    DWORD result=GDI_ERROR;
    if (font) {
        const struct gdi_face_design *face=&font->face;
        UINT fallback=0;
        if (flags&GGI_MARK_NONEXISTING_GLYPHS) fallback=0xffff;
        else if (face->os2.size>=92 && sfnt_u16(face->os2.bytes)>=2) {
            UINT scalar=sfnt_u16(face->os2.bytes+90);
            if (scalar) fallback=sfnt_glyph_index(face,scalar);
            if (fallback>=face->glyph_count) fallback=0;
        }
        /* The output elements have the same width as the input. Traverse
         * backward when a caller supplies overlapping higher addresses. */
        const BOOL reverse=(UINT_PTR)indices>(UINT_PTR)text &&
            (UINT_PTR)indices-(UINT_PTR)text<(SIZE_T)count*sizeof(*indices);
        for (INT i=0;i<count;++i) {
            INT entry=reverse ? count-1-i : i;
            UINT glyph=sfnt_glyph_index(face,text[entry]);
            indices[entry]=glyph && glyph<face->glyph_count ? glyph : fallback;
        }
        result=count;
    }
    release_dc_ptr(dc);
    return result;
}

/* Wine gdi32/text.c computes the alphabet-average dialog base unit.
 * The selected SFNT supplies its own .notdef advance for unmapped letters. */
LONG WINAPI GdiGetCharDimensions(HDC hdc,TEXTMETRICW *metrics,LONG *height)
{
    static const WCHAR alphabet[]=L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    browser_device *device=(browser_device *)dc->physDev;
    LONG width=0;
    if (dc->physDev!=&dc->nulldrv && device->selected_face && dc->attr->map_mode==MM_TEXT) {
        const struct gdi_face_design *face=&device->selected_face->face;
        INT64 pixels=0;
        for (UINT i=0;i<ARRAYSIZE(alphabet)-1;i++) {
            UINT glyph=sfnt_glyph_index(face,alphabet[i]);
            pixels+=sfnt_glyph_advance(face,device->selected_scale.x,glyph);
        }
        if (pixels>=0 && pixels<=INT_MAX) {
            width=(pixels/26+1)/2;
            if (metrics) region_memcpy(metrics,&device->selected_metrics,sizeof(*metrics));
            if (height) *height=device->selected_metrics.tmHeight;
        }
    }
    release_dc_ptr(dc);
    return width;
}

/* Keep the selected face for its own glyphs. A Korean UI can also have a
 * Latin-only dialog font. Link missing precomposed Hangul to an installed
 * guest face, using the same design size and advances for paint and layout.
 * Raw glyph indices still address the selected face exclusively. */
struct linked_text_face {
    struct registered_font_resource *resource;
    struct sfnt_scale scale;
};

static UINT text_glyph(const browser_device *device,struct linked_text_face *link,
                       const WCHAR *text,INT count,INT *index,BOOL *linked)
{
    WCHAR ch=text[*index];
    UINT glyph=sfnt_next_glyph(&device->selected_face->face,text,count,index);
    *linked=FALSE;
    if (glyph || ch<0xac00 || ch>0xd7a3) return glyph;
    if (!link->resource) {
        const TEXTMETRICW *tm=&device->selected_metrics;
        LOGFONTW request={.lfHeight=tm->tmInternalLeading-tm->tmHeight,
            .lfWidth=device->selected_scale.x!=device->selected_scale.y ? tm->tmAveCharWidth : 0,
            .lfWeight=tm->tmWeight>=FW_SEMIBOLD ? FW_BOLD : FW_NORMAL,
            .lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"Malgun Gothic"};
        TEXTMETRICW ignored;
        pthread_mutex_lock(&gdi_lock);
        link->resource=realize_gdi_face(&request,&ignored,&link->scale);
        if (!link->resource && request.lfWeight!=FW_NORMAL) {
            request.lfWeight=FW_NORMAL;
            link->resource=realize_gdi_face(&request,&ignored,&link->scale);
        }
        pthread_mutex_unlock(&gdi_lock);
        if (!link->resource) return 0;
    }
    *linked=TRUE;
    return sfnt_next_glyph(&link->resource->face,text,count,index);
}

static INT text_advance(const browser_device *device,const struct linked_text_face *link,BOOL linked,UINT glyph)
{
    if (linked) return sfnt_glyph_advance(&link->resource->face,link->scale.x,glyph);
    return sfnt_glyph_advance(&device->selected_face->face,device->selected_scale.x,glyph);
}


BOOL WINAPI GetTextExtentPoint32W(HDC hdc,const WCHAR *text,INT count,SIZE *output)
{
    return GetTextExtentExPointW(hdc,text,count,0,NULL,NULL,output);
}

/* This compact driver shares the ordinal advances used by TextOutW. It
 * has no shaping/cluster map: supplementary glyphs can return a total
 * extent, but not per-code-unit widths or a fitting cluster boundary. */
BOOL WINAPI GetTextExtentExPointW(HDC hdc,const WCHAR *text,INT count,INT max_extent,
                                INT *fit,INT *extents,SIZE *output)
{
    if (!output || count<0 || (count && !text) ||
        (SIZE_T)count>(~(ULONG_PTR)0-(ULONG_PTR)text)/sizeof(*text) ||
        (extents && (SIZE_T)count>(~(ULONG_PTR)0-(ULONG_PTR)extents)/sizeof(*extents)))
        return FALSE;

    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    const browser_device *device=(const browser_device *)dc->physDev;
    SIZE size={0};
    INT fitted=0,stack[64],*pending=stack;
    BOOL valid=!count;

    if (count && dc->physDev!=&dc->nulldrv && device->selected_face && dc->attr->map_mode==MM_TEXT) {
        if (extents && count>ARRAYSIZE(stack)) pending=malloc((SIZE_T)count*sizeof(*pending));
        if (!extents || pending) {
            struct linked_text_face link={0};
            size.cy=device->selected_metrics.tmHeight;
            valid=TRUE;
            for (INT i=0;i<count;i++) {
                INT scalar_index=i;
                BOOL linked;
                UINT glyph=text_glyph(device,&link,text,count,&scalar_index,&linked);
                if (!glyph || ((fit || extents) && scalar_index!=i)) { valid=FALSE; break; }
                i=scalar_index;
                INT advance=text_advance(device,&link,linked,glyph);
                if (advance>INT_MAX-size.cx) { valid=FALSE; break; }
                size.cx+=advance;
                /* The W form treats a negative signed maximum as an
                 * unsigned threshold, and ignores it if fit is NULL. */
                if (!fit || (UINT)size.cx<=(UINT)max_extent) {
                    if (extents) pending[fitted]=size.cx;
                    fitted++;
                }
            }
            release_gdi_face(link.resource);
        }
    }
    if (valid) {
        if (extents && fitted) region_memcpy(extents,pending,(SIZE_T)fitted*sizeof(*extents));
        if (fit) *fit=fitted;
        *output=size;
    }
    if (pending && pending!=stack) free(pending);
    release_dc_ptr(dc);
    return valid;
}

static inline INT GDI_ROUND(double value)
{
    /* Wine rounds by floor(value + 0.5). Keep the DLL freestanding. */
    value += 0.5;
    if (!(value >= INT_MIN && value < (double)INT_MAX + 1)) return INT_MIN;
    INT rounded = (INT)value;
    return rounded - (rounded > value);
}
HRGN create_polypolygon_region(const POINT *, const INT *, INT, INT, const RECT *);
BOOL WINAPI NtGdiSetRectRgn(HRGN, INT, INT, INT, INT);
INT WINAPI NtGdiCombineRgn(HRGN, HRGN, HRGN, INT);
#define abs(n) ((n) < 0 ? -(n) : (n))
#define memcpy region_memcpy
#define realloc(p,n) HeapReAlloc(GetProcessHeap(),0,p,n)
#define NtGdiExtCreateRegion wine_ext_create_region
#include "wine-region.inc"
#undef NtGdiExtCreateRegion
#undef realloc
#undef memcpy
#undef abs

HRGN WINAPI NtGdiExtCreateRegion(const XFORM *xform, DWORD size, const RGNDATA *data)
{
    if (!data || size < sizeof(RGNDATAHEADER)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (data->rdh.nCount > (size - sizeof(RGNDATAHEADER)) / sizeof(RECT)) return NULL;
    return wine_ext_create_region(xform, size, data);
}
HRGN WINAPI CreateRectRgnIndirect(const RECT *rect)
{
    return NtGdiCreateRectRgn(rect->left, rect->top, rect->right, rect->bottom);
}
HRGN WINAPI CreateEllipticRgnIndirect(const RECT *rect)
{
    return NtGdiCreateEllipticRgn(rect->left, rect->top, rect->right, rect->bottom);
}
HRGN WINAPI CreatePolyPolygonRgn(const POINT *points, const INT *counts, INT count, INT mode)
{
    INT total = 0;
    if (!points || !counts || count <= 0) return NULL;
    for (INT i = 0; i < count; ++i) {
        if (counts[i] < 0 || counts[i] > INT_MAX - total) return NULL;
        total += counts[i];
    }
    /* Same Wine path used by the NtGdiPolyPolygonRgn case of NtGdiPolyPolyDraw. */
    return create_polypolygon_region(points, counts, count, mode, NULL);
}
HRGN WINAPI CreatePolygonRgn(const POINT *points, INT count, INT mode)
{
    return CreatePolyPolygonRgn(points, &count, 1, mode);
}

/* Win32 logical coordinates on the compact 96 dpi software device.
 * Keep the origins/ratios as integers and follow Wine's floor(x + .5)
 * conversion without FLOAT precision loss or signed-overflow paths. */
static BOOL map_axis(int value,int in_org,int out_org,int input,int output,int *mapped)
{
    INT64 divisor=input, product=((INT64)value-in_org)*output;
    if (divisor<0) { divisor=-divisor; product=-product; }
    INT64 scaled=product/divisor, rem=product%divisor;
    if (rem>0 && 2*rem>=divisor) scaled++;
    else if (rem<0 && -2*rem>divisor) scaled--;
    if (scaled<(INT64)INT_MIN-out_org || scaled>(INT64)INT_MAX-out_org) return FALSE;
    *mapped=(int)(scaled+out_org);
    return TRUE;
}
#include "gdi-world-transform.h"
static BOOL identity_mapping(const DC *dc)
{
    const DC_ATTR *a=dc->attr;
    return !(a->layout&LAYOUT_RTL) && world_identity(&dc->xformWorld2Wnd) && a->wnd_ext.cx==a->vport_ext.cx && a->wnd_ext.cy==a->vport_ext.cy &&
           a->wnd_org.x==a->vport_org.x && a->wnd_org.y==a->vport_org.y;
}
static BOOL map_unmirrored(DC *dc,POINT input,POINT *output,BOOL inverse)
{
    if (!world_identity(&dc->xformWorld2Wnd)) return world_point(dc,input,output,inverse);
    if (identity_mapping(dc)) { *output=input; return TRUE; }
    DC_ATTR *a=dc->attr;
    POINT in_org=inverse ? a->vport_org : a->wnd_org;
    POINT out_org=inverse ? a->wnd_org : a->vport_org;
    SIZE in_ext=inverse ? a->vport_ext : a->wnd_ext;
    SIZE out_ext=inverse ? a->wnd_ext : a->vport_ext;
    int x,y;
    if (!map_axis(input.x,in_org.x,out_org.x,in_ext.cx,out_ext.cx,&x) ||
        !map_axis(input.y,in_org.y,out_org.y,in_ext.cy,out_ext.cy,&y)) return FALSE;
    *output=(POINT){x,y};
    return TRUE;
}
static BOOL mirror_point(DC *dc,POINT *p)
{
    INT64 x=(INT64)dc->attr->vis_rect.right-dc->attr->vis_rect.left-1-p->x;
    if (x<INT_MIN || x>INT_MAX) return FALSE;
    p->x=(INT)x;
    return TRUE;
}
static BOOL map_point(DC *dc,POINT input,POINT *output,BOOL inverse)
{
    BOOL rtl=(dc->attr->layout&LAYOUT_RTL)!=0;
    if (rtl && inverse && !mirror_point(dc,&input)) return FALSE;
    if (!map_unmirrored(dc,input,output,inverse)) return FALSE;
    return !rtl || inverse || mirror_point(dc,output);
}
static BOOL map_rectangle(DC *dc,RECT *rect,BOOL inverse)
{
    POINT top, bottom;
    if (!map_point(dc,(POINT){rect->left,rect->top},&top,inverse) ||
        !map_point(dc,(POINT){rect->right,rect->bottom},&bottom,inverse)) return FALSE;
    *rect=(RECT){top.x,top.y,bottom.x,bottom.y};
    if (!inverse) order_rect(rect);
    return TRUE;
}
static BOOL transform_points(HDC hdc,POINT *points,int count,BOOL inverse)
{
    if (count<0 || (count && !points)) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=TRUE;
    POINT ignored;
    if (!identity_mapping(dc)) {
        for (int i=0;i<count && ok;i++) ok=map_point(dc,points[i],&ignored,inverse);
        if (ok)
            for (int i=0;i<count;i++) map_point(dc,points[i],&points[i],inverse);
    }
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI LPtoDP(HDC hdc,POINT *points,int count) { return transform_points(hdc,points,count,FALSE); }
BOOL WINAPI DPtoLP(HDC hdc,POINT *points,int count) { return transform_points(hdc,points,count,TRUE); }
INT WINAPI GetMapMode(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT mode=dc->attr->map_mode;
    release_dc_ptr(dc);
    return mode;
}
/* Read only: the public Wine getter uses the live client DC attribute
 * and does not acquire the drawing context's owning thread. */
INT WINAPI GetGraphicsMode(HDC hdc)
{
    DC *dc=get_dc_obj(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return 0; }
    INT mode=dc->attr->disabled ? 0 : dc->attr->graphics_mode;
    GDI_ReleaseObj(hdc);
    return mode;
}
/* Same DC state and mode validation as Wine gdi32/dc.c. */
INT WINAPI SetBkMode(HDC hdc,int mode)
{
    if (mode!=TRANSPARENT && mode!=OPAQUE) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return 0; }
    INT previous=dc->attr->background_mode;
    dc->attr->background_mode=mode;
    release_dc_ptr(dc);
    return previous;
}
INT WINAPI GetBkMode(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return 0; }
    INT mode=dc->attr->background_mode;
    release_dc_ptr(dc);
    return mode;
}
/* Like Wine gdi32/dc.c, read the live DC attributes without taking draw
 * ownership. Retain the raw COLORREF; the renderer resolves it to a pixel. */
static COLORREF get_text_dc_color(HDC hdc,BOOL background)
{
    COLORREF result=background ? CLR_INVALID : 0;
    DC *dc=get_dc_obj(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return result; }
    if (!dc->attr->disabled)
        result=background ? dc->attr->background_color : dc->attr->text_color;
    GDI_ReleaseObj(hdc);
    return result;
}
static COLORREF set_text_dc_color(HDC hdc,COLORREF color,BOOL background)
{
    DC *dc=get_dc_obj(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return CLR_INVALID; }
    BOOL disabled=dc->attr->disabled;
    GDI_ReleaseObj(hdc);
    if (disabled || !(dc=get_dc_ptr(hdc))) return CLR_INVALID;
    COLORREF *current=background ? &dc->attr->background_color : &dc->attr->text_color;
    COLORREF previous=*current;
    *current=color;
    release_dc_ptr(dc);
    return previous;
}
COLORREF WINAPI GetTextColor(HDC hdc) { return get_text_dc_color(hdc,FALSE); }
COLORREF WINAPI GetBkColor(HDC hdc) { return get_text_dc_color(hdc,TRUE); }
COLORREF WINAPI SetTextColor(HDC hdc,COLORREF color) { return set_text_dc_color(hdc,color,FALSE); }
COLORREF WINAPI SetBkColor(HDC hdc,COLORREF color) { return set_text_dc_color(hdc,color,TRUE); }
DWORD WINAPI GetLayout(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_HANDLE); return GDI_ERROR; }
    DWORD flags=dc->attr->layout;
    release_dc_ptr(dc);
    return flags;
}
INT WINAPI SetMapMode(HDC hdc,int mode)
{
    if (mode<MM_TEXT || mode>MM_ANISOTROPIC) return 0;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT previous=dc->attr->map_mode, units=0;
    switch (mode) {
    case MM_TEXT:
        dc->attr->wnd_ext=dc->attr->vport_ext=(SIZE){1,1};
        break;
    case MM_LOMETRIC: units=254; break;
    case MM_HIMETRIC: units=2540; break;
    case MM_LOENGLISH: units=100; break;
    case MM_HIENGLISH: units=1000; break;
    case MM_TWIPS: units=1440; break;
    case MM_ISOTROPIC: if (previous!=mode) units=254; break;
    case MM_ANISOTROPIC: break; /* Keep the extents set before the mode change, as Wine does. */
    }
    if (units) {
        dc->attr->wnd_ext=(SIZE){units,units};
        dc->attr->vport_ext=(SIZE){96,-96};
    }
    dc->attr->map_mode=mode;
    release_dc_ptr(dc);
    return previous;
}
static UINT64 abs_axis(int value) { return value<0 ? -(INT64)value : value; }
static void fix_isotropic(DC_ATTR *attr)
{
    if (attr->map_mode!=MM_ISOTROPIC) return;
    SIZE w=attr->wnd_ext,*v=&attr->vport_ext;
    UINT64 x=abs_axis(v->cx)*abs_axis(w.cy), y=abs_axis(v->cy)*abs_axis(w.cx);
    LONG *axis=x>y ? &v->cx : &v->cy;
    int other=x>y ? v->cy : v->cx;
    int mult=x>y ? w.cx : w.cy, div=x>y ? w.cy : w.cx;
    /* The shorter scale governs both axes; retain the requested signs. */
    INT64 product=(INT64)abs_axis(other)*abs_axis(mult);
    if (*axis<0) product=-product;
    INT64 denominator=abs_axis(div), scaled=product/denominator, rem=product%denominator;
    if (rem>0 && rem*2>=denominator) scaled++;
    else if (rem<0 && -rem*2>denominator) scaled--;
    *axis=scaled ? (LONG)scaled : *axis<0 ? -1 : 1;
}
static BOOL get_extent(HDC hdc,SIZE *out,BOOL viewport)
{
    if (!out) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    *out=viewport ? dc->attr->vport_ext : dc->attr->wnd_ext;
    release_dc_ptr(dc);
    return TRUE;
}
static BOOL set_extent(HDC hdc,int x,int y,SIZE *previous,BOOL viewport)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    DC_ATTR *a=dc->attr;
    SIZE *extent=viewport ? &a->vport_ext : &a->wnd_ext;
    if (previous) *previous=*extent;
    BOOL ok=TRUE;
    if (a->map_mode==MM_ANISOTROPIC || a->map_mode==MM_ISOTROPIC) {
        ok=x && y;
        if (ok) {
            *extent=(SIZE){x,y};
            fix_isotropic(a);
        }
    }
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI GetViewportExtEx(HDC h,SIZE *s) { return get_extent(h,s,TRUE); }
BOOL WINAPI GetWindowExtEx(HDC h,SIZE *s) { return get_extent(h,s,FALSE); }
BOOL WINAPI SetViewportExtEx(HDC h,int x,int y,SIZE *s) { return set_extent(h,x,y,s,TRUE); }
BOOL WINAPI SetWindowExtEx(HDC h,int x,int y,SIZE *s) { return set_extent(h,x,y,s,FALSE); }
static BOOL get_origin(HDC hdc,POINT *out,BOOL viewport)
{
    if (!out) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    *out=viewport ? dc->attr->vport_org : dc->attr->wnd_org;
    release_dc_ptr(dc);
    return TRUE;
}
static BOOL set_origin(HDC hdc,int x,int y,POINT *previous,BOOL viewport)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    POINT *origin=viewport ? &dc->attr->vport_org : &dc->attr->wnd_org;
    if (previous) *previous=*origin;
    *origin=(POINT){x,y};
    release_dc_ptr(dc);
    return TRUE;
}
BOOL WINAPI GetViewportOrgEx(HDC h,POINT *p) { return get_origin(h,p,TRUE); }
BOOL WINAPI GetWindowOrgEx(HDC h,POINT *p) { return get_origin(h,p,FALSE); }
BOOL WINAPI SetViewportOrgEx(HDC h,int x,int y,POINT *p) { return set_origin(h,x,y,p,TRUE); }
BOOL WINAPI SetWindowOrgEx(HDC h,int x,int y,POINT *p) { return set_origin(h,x,y,p,FALSE); }

/* Device clipping remains a left-to-right software region. Logical
 * wrappers pass converted coordinates to the extracted Wine routines. */
static BOOL clip_rect_empty(const RECT *r)
{
    return r->left>=r->right || r->top>=r->bottom;
}
static void offset_dc_rect(RECT *r, int x, int y)
{
    r->left+=x; r->right+=x; r->top+=y; r->bottom+=y;
}
static HRGN get_dc_region(DC *dc) { return dc->hClipRgn; }
#define FIXME(...)
#define update_dc(dc) ((void)0)
#define update_dc_clipping(dc) ((void)0)
#define lp_to_dp(dc,points,count) ((void)0)
#define dp_to_lp(dc,points,count) ((void)0)
#define IsRectEmpty clip_rect_empty
#define OffsetRect offset_dc_rect
#define NtGdiGetDeviceCaps GetDeviceCaps
#define NtGdiExtSelectClipRgn wine_ext_select_clip_rgn
#define NtGdiIntersectClipRect wine_intersect_clip_rect
#define NtGdiExcludeClipRect wine_exclude_clip_rect
#define NtGdiPtVisible wine_pt_visible
#define NtGdiGetAppClipBox wine_get_app_clip_box
#include "wine-clipping.inc"
#include "wine-gdi-layout.inc"
#undef NtGdiGetAppClipBox
#undef NtGdiPtVisible
#undef NtGdiExcludeClipRect
#undef NtGdiIntersectClipRect
#undef NtGdiExtSelectClipRgn
#undef NtGdiGetDeviceCaps
#undef OffsetRect
#undef IsRectEmpty
#undef dp_to_lp
#undef lp_to_dp
#undef update_dc_clipping
#undef update_dc
#undef FIXME

static INT change_clip_rect(HDC hdc,RECT rect,BOOL exclude)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return ERROR;
    BOOL ok=map_rectangle(dc,&rect,FALSE);
    release_dc_ptr(dc);
    if (!ok) return ERROR;
    return exclude ? wine_exclude_clip_rect(hdc,rect.left,rect.top,rect.right,rect.bottom)
                   : wine_intersect_clip_rect(hdc,rect.left,rect.top,rect.right,rect.bottom);
}
INT WINAPI NtGdiExcludeClipRect(HDC hdc,int l,int t,int r,int b)
{
    return change_clip_rect(hdc,(RECT){l,t,r,b},TRUE);
}
INT WINAPI NtGdiIntersectClipRect(HDC hdc,int l,int t,int r,int b)
{
    return change_clip_rect(hdc,(RECT){l,t,r,b},FALSE);
}
BOOL WINAPI NtGdiPtVisible(HDC hdc,int x,int y)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    POINT point;
    BOOL ok=map_point(dc,(POINT){x,y},&point,FALSE);
    release_dc_ptr(dc);
    return ok && wine_pt_visible(hdc,point.x,point.y);
}
INT WINAPI NtGdiGetAppClipBox(HDC hdc,RECT *rect)
{
    if (!rect) return ERROR;
    RECT device;
    INT ret=wine_get_app_clip_box(hdc,&device);
    if (ret==ERROR) return ERROR;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return ERROR;
    BOOL ok=map_rectangle(dc,&device,TRUE);
    release_dc_ptr(dc);
    if (ok) *rect=device;
    return ok ? ret : ERROR;
}
INT WINAPI NtGdiExtSelectClipRgn(HDC hdc, HRGN region, INT mode)
{
    if (mode<RGN_AND || mode>RGN_COPY) return ERROR;
    if (region) {
        if (!GDI_GetObjPtr(region,NTGDI_OBJ_REGION)) return ERROR;
        GDI_ReleaseObj(region);
    }
    return wine_ext_select_clip_rgn(hdc,region,mode);
}
INT WINAPI SelectClipRgn(HDC hdc, HRGN region)
{
    return NtGdiExtSelectClipRgn(hdc,region,RGN_COPY);
}
DWORD WINAPI SetLayout(HDC hdc,DWORD flags)
{
    return NtGdiSetLayout(hdc,-1,flags);
}
HWND WINAPI ExecuteWindowFromDC(HDC);
BOOL WINAPI GetDCOrgEx(HDC hdc,POINT *point)
{
    if (!point) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    /* The visible rectangle is client-relative in the raster backend. A
     * window can move after its DC is acquired, so use its live origin. */
    POINT origin={dc->attr->vis_rect.left,dc->attr->vis_rect.top};
    release_dc_ptr(dc);
    HWND hwnd=ExecuteWindowFromDC(hdc);
    if (hwnd) {
        unsigned pos[4];
        if (!GuiRequest(hwnd,GUI_READ_WINDOW_GEOMETRY,WINDOW_GEOMETRY_CLIENT_ORIGIN,pos)) return FALSE;
        origin.x+=pos[0];
        origin.y+=pos[1];
    }
    *point=origin;
    return TRUE;
}
INT WINAPI GetRandomRgn(HDC hdc,HRGN region,INT kind)
{
    INT result=NtGdiGetRandomRgn(hdc,region,kind);
    if (result>0 && kind==SYSRGN) {
        POINT origin;
        if (GetDCOrgEx(hdc,&origin) && (origin.x || origin.y) &&
            !NtGdiOffsetRgn(region,origin.x,origin.y)) return -1;
    }
    return result;
}
INT WINAPI GetClipRgn(HDC hdc, HRGN region)
{
    return NtGdiGetRandomRgn(hdc,region,1);
}
BOOL WINAPI RectVisible(HDC hdc, const RECT *rect)
{
    if (!rect) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    RECT visible=*rect;
    BOOL result=map_rectangle(dc,&visible,FALSE) && intersect_rect(&visible,&visible,&dc->device_rect);
    if (result && dc->hClipRgn) result=NtGdiRectInRegion(dc->hClipRgn,&visible);
    release_dc_ptr(dc);
    return result;
}

BOOL WINAPI UnrealizeObject(HGDIOBJ handle)
{
    return NtGdiUnrealizeObject(handle);
}

static BOOL NtGdiDeleteObjectApp(HGDIOBJ handle)
{
    pthread_mutex_lock(&gdi_lock);
    GDI_HANDLE_ENTRY *entry = handle_entry(handle);
    BOOL deleted;
    UINT type=entry ? entry->ExtType << NTGDI_HANDLE_TYPE_SHIFT : 0;
    if (type==NTGDI_OBJ_ENHMETAFILE) deleted=DeleteEnhMetaFile(handle);
    else if (type==NTGDI_OBJ_METAFILE) deleted=DeleteMetaFile(handle);
    else if (type==NTGDI_OBJ_PAL && handle==default_palette) deleted=TRUE;
    else if ((type==NTGDI_OBJ_FONT || type==NTGDI_OBJ_BRUSH) && entry_obj(entry)->system) deleted=TRUE;
    else if ((type==NTGDI_OBJ_BITMAP || type==NTGDI_OBJ_BRUSH || type==NTGDI_OBJ_PEN ||
              type==NTGDI_OBJ_FONT || type==NTGDI_OBJ_PAL) && entry_obj(entry)->selcount) {
        /* Wine defers removal until the DC releases its selection. */
        entry_obj(entry)->deleted=TRUE;
        deleted=TRUE;
    } else if (entry && entry_obj(entry)->funcs == &region_funcs) deleted = REGION_DeleteObject(handle);
    else {
        void *object = free_gdi_handle(handle);
        deleted = object != NULL;
        if (object) {
            if (type==NTGDI_OBJ_BRUSH) free_brush_pattern(&((BRUSHOBJ *)object)->pattern);
            if (type==NTGDI_OBJ_BITMAP) {
                struct dib_bitmap *bitmap=object;
                if (bitmap->section)
                    UnmapViewOfFile(bitmap->external_bits-(bitmap->offset&0xffff));
            }
            free(object);
        }
    }
    pthread_mutex_unlock(&gdi_lock);
    return deleted;
}

HBRUSH WINAPI ExecuteSystemColorBrush(UINT index,COLORREF color)
{
    static HBRUSH brushes[COLOR_MENUBAR+1];
    if (index>=ARRAYSIZE(brushes)) return NULL;
    pthread_mutex_lock(&gdi_lock);
    HBRUSH brush=brushes[index];
    if (!brush && (brush=CreateSolidBrush(color))) {
        GDI_HANDLE_ENTRY *entry=handle_entry(brush);
        entry_obj(entry)->system=TRUE;
        brushes[index]=brush;
    }
    pthread_mutex_unlock(&gdi_lock);
    return brush;
}
static UINT axis_distance(INT a,INT b)
{
    return a>b ? (UINT)a-b : (UINT)b-a;
}
#include "gdi-path.h"
#include "gdi-dc-state.h"
static void free_dc_ptr(DC *dc)
{
    discard_path(dc);
    if (dc->attr->emf) EMFDC_DeleteDC(dc->attr);
    while (dc->saved_dc) {
        DC *saved=dc->saved_dc;
        dc->saved_dc=saved->saved_dc;
        free_dc_state(saved);
    }
    if (dc->hClipRgn) NtGdiDeleteObjectApp(dc->hClipRgn);
    GDI_dec_ref_count(dc->hBrush);
    GDI_dec_ref_count(dc->hPen);
    GDI_dec_ref_count(dc->hFont);
    release_palette(dc->hPalette);
    if (dc->physDev!=&dc->nulldrv) {
        browser_device *device=(browser_device *)dc->physDev;
        if (device->bitmap) GDI_dec_ref_count(device->bitmap);
        release_gdi_face(device->selected_face);
        if (device->window_backing) {
            release_window_raster(device->borrowed_raster);
            if (!InterlockedDecrement(&device->window_backing->refs)) {
                release_window_raster(device->window_backing->current);
                free(device->window_backing);
            }
        } else free(device->dib.bits.ptr);
        free(device);
    }
    free_gdi_handle(dc->hSelf);
    free_dc_attr(dc->attr);
    free(dc);
}
#include "gdi-printer-hdc-fixture.h"
static BOOL scaled_backing_dimensions(INT *width,INT *height,INT scale)
{
    /* dib.stride is signed. Check its representation and the actual
     * allocation size, including the header, on both guest ABIs. */
    if (scale<=0 || *width<=0 || *height<=0 ||
        *width>INT_MAX/4/scale || *height>INT_MAX/scale) return FALSE;
    *width*=scale;
    *height*=scale;
    return (SIZE_T)*height<=(SIZE_MAX-sizeof(struct window_dc_raster))/sizeof(DWORD)/(SIZE_T)*width;
}
static BOOL resize_window_raster(DC *dc,INT width,INT height)
{
    browser_device *device=(browser_device *)dc->physDev;
    struct window_dc_raster *raster=calloc(1,sizeof(*raster)+(SIZE_T)width*height*sizeof(DWORD));
    if (!raster) return FALSE;
    raster->refs=1;
    raster->width=width;
    raster->height=height;
    pthread_mutex_lock(&gdi_lock);
    struct window_dc_raster *old=device->window_backing->current;
    device->window_backing->current=raster;
    refresh_window_dc(dc);
    pthread_mutex_unlock(&gdi_lock);
    release_window_raster(old);
    return TRUE;
}
static HDC create_display_dc(HWND hwnd,INT width,INT height,HMENU menu,INT scale,BOOL borrowed)
{
    if (!scaled_backing_dimensions(&width,&height,scale)) return NULL;
    DC *dc=alloc_dc_ptr(NTGDI_OBJ_DC);
    if (!dc) return NULL;
    if (!(dc->hFont=GDI_inc_ref_count(get_system_font()))) {
        free_dc_ptr(dc);
        return NULL;
    }
    browser_device *device=calloc(1,sizeof(*device));
    if (!device) { free_dc_ptr(dc); return NULL; }
    dc->attr->vis_rect=dc->device_rect=(RECT){0,0,width,height};
    device->dev=(struct gdi_physdev){&null_driver,dc->physDev,dc->hSelf};
    dc->physDev=&device->dev;
    init_device_font(dc);
    /* Only the guest backing provider chooses this virtualization. A
     * canvas HiDPI presentation or application map mode does not. */
    device->dpi_scale=scale;
    device->hwnd=hwnd;
    device->menu=menu;
    device->tid=GetCurrentThreadId();
    device->borrowed_window_dc=borrowed;
    if (borrowed) {
        /* A window in a different process has no local backing to share. */
        device->dib.stride=width*4;
        device->dib.bits.ptr=calloc((SIZE_T)width*height,4);
        if (!device->dib.bits.ptr) { free_dc_ptr(dc); return NULL; }
    } else {
        device->window_backing=calloc(1,sizeof(*device->window_backing));
        if (!device->window_backing) { free_dc_ptr(dc); return NULL; }
        device->window_backing->refs=1;
        if (!resize_window_raster(dc,width,height)) { free_dc_ptr(dc); return NULL; }
        pthread_mutex_lock(&gdi_lock);
        device->next=devices;
        devices=device;
        pthread_mutex_unlock(&gdi_lock);
    }
    HDC handle=dc->hSelf;
    release_dc_ptr(dc);
    return handle;
}
HDC DisplayDC(HWND hwnd,int width,int height,HMENU menu)
{
    return create_display_dc(hwnd,width,height,menu,1,FALSE);
}
/* Named display drivers bypass the spooler, as in Wine gdi32/dc.c. */
static BOOL device_name_is(LPCWSTR name, LPCWSTR token)
{
    if (!name) return FALSE;
    for (UINT i=0;;i++) {
        WCHAR ch=name[i];
        if (ch>=L'a' && ch<=L'z') ch-=L'a'-L'A';
        if (ch!=token[i]) return FALSE;
        if (!ch) return TRUE;
    }
}
static BOOL default_display_name(LPCWSTR name)
{
    return device_name_is(name, L"DISPLAY");
}

/* The browser desktop has per-window surfaces. The screen DC captures its
 * current geometry, with no single display raster to draw into or sample. */
static HDC create_display_metrics_dc(BOOL borrowed)
{
    unsigned size[2];
    if (!GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_SNAPSHOT,size) ||
        !size[0] || !size[1] || size[0]>INT_MAX || size[1]>INT_MAX) return NULL;

    DC *dc=alloc_dc_ptr(NTGDI_OBJ_DC);
    if (!dc) return NULL;
    browser_device *metrics=calloc(1,sizeof(*metrics));
    if (!metrics || !(dc->hFont=GDI_inc_ref_count(get_system_font()))) {
        free(metrics);
        free_dc_ptr(dc);
        return NULL;
    }

    dc->device_rect=dc->attr->vis_rect=(RECT){0,0,(INT)size[0],(INT)size[1]};
    metrics->dev=(struct gdi_physdev){&null_driver,dc->physDev,dc->hSelf};
    metrics->display_metrics_only=TRUE;
    metrics->borrowed_window_dc=borrowed;
    metrics->dpi_scale=1;
    metrics->tid=GetCurrentThreadId();
    dc->physDev=&metrics->dev;
    init_device_font(dc);
    HDC hdc=dc->hSelf;
    release_dc_ptr(dc);
    return hdc;
}
#include "gdi-window-dc.h"
#define SwapBuffers dispatch_swap_buffers
#include "wine-gdi-opengl.inc"
#undef SwapBuffers

/* A software WGL driver can copy the completed frame with StretchDIBits
 * from inside wglSwapBuffers. A CS_OWNDC window does not have to release
 * that DC or receive another WM_PAINT. Only publish a changed raster here,
 * since other drivers can present directly to the same browser surface. */
void SurfacePresent(HWND,void *,SIZE_T);

static LONG window_upload_serial(HDC hdc,BOOL present,LONG previous)
{
    DWORD saved=GetLastError();
    LONG serial=0;
    DC *dc=get_dc_ptr(hdc);
    if (dc) {
        browser_device *view=dc->physDev!=&dc->nulldrv && !as_printer_device(dc) ?
            (browser_device *)dc->physDev : NULL;
        if (view && view->window_backing) {
            serial=InterlockedCompareExchange(&view->window_backing->upload_serial,0,0);
            if (present && previous!=serial && view->hwnd && view->tid==GetCurrentThreadId()) {
                unsigned rect[4];
                if (GuiRequest(view->hwnd,GUI_CLIENT_RECT,1,rect) &&
                    rect[0]==dc->device_rect.right && rect[1]==dc->device_rect.bottom &&
                    WindowQuery(view->hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_VISIBLE))
                    SurfacePresent(view->hwnd,view->dib.bits.ptr,(SIZE_T)rect[0]*rect[1]*4);
            }
        }
        release_dc_ptr(dc);
    }
    RtlSetLastWin32Error(saved);
    return serial;
}

BOOL WINAPI SwapBuffers(HDC hdc)
{
    LONG before=window_upload_serial(hdc,FALSE,0);
    BOOL swapped=dispatch_swap_buffers(hdc);
    if (swapped) window_upload_serial(hdc,TRUE,before);
    return swapped;
}

HDC WINAPI CreateDCW(LPCWSTR driver, LPCWSTR device, LPCWSTR port, const DEVMODEW *mode)
{
    if (default_display_name(driver) || default_display_name(device)) {
        if (default_display_name(driver) && (!device || !*device || default_display_name(device) ||
            device_name_is(device,L"\\\\.\\DISPLAY1")) && !mode)
            return create_display_metrics_dc(FALSE);
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }

    /* The Wine printer path resolves a driver and opens the named queue.
     * Guest print destinations must come from the embedding, never Windows. */
    HMODULE spooler = GetModuleHandleW(L"winspool.drv");
    if (!spooler) spooler = LoadLibraryW(L"winspool.drv");
    if (!spooler) return NULL;
    BOOL (WINAPI *open)(LPWSTR, LPHANDLE, LPPRINTER_DEFAULTSW) =
        (void *)GetProcAddress(spooler, "OpenPrinterW");
    BOOL (WINAPI *close)(HANDLE) = (void *)GetProcAddress(spooler, "ClosePrinter");
    HANDLE printer;
    PRINTER_DEFAULTSW defaults = {NULL, (DEVMODEW *)mode, PRINTER_ACCESS_USE};
    if (!open || !close || !open((WCHAR *)device, &printer, &defaults)) return NULL;
    BOOL (WINAPI *get_profile)(HANDLE, struct print_printer_profile *) =
        (void *)GetProcAddress(spooler, "ExecuteGetPrinterProfile");
    struct print_printer_profile profile;
    BOOL ok = get_profile && get_profile(printer, &profile);
    close(printer);
    if (!ok) return NULL;
    if ((port && *port) || (driver && *driver && !device_name_is(driver, L"WINSPOOL"))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    HDC hdc = create_printer_dc(&profile);
    if (!hdc) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return hdc;
}

HDC WINAPI CreateICW(LPCWSTR driver,LPCWSTR device,LPCWSTR port,const DEVMODEW *mode)
{
    return CreateDCW(driver,device,port,mode);
}

#ifdef EXECUTE_TEST_GDI_SCALED_BACKING
HDC WINAPI CreateFixtureScaledBackingDC(INT width,INT height,INT scale)
{
    /* Tests opt in to a real physically scaled guest backing. No production
     * export or browser-to-guest scale control is added by this fixture. */
    return create_display_dc(NULL,width,height,NULL,scale,FALSE);
}
#endif
/* Windows' GDI32FULL entry special-cases NULL to identity (1); a
 * non-NULL invalid handle instead returns zero from the GDI lookup.
 * Read the live DC's backing virtualization scale, not its logical
 * GetDeviceCaps DPI, SetMapMode ratio, or browser DPR. */
INT WINAPI GetDCDpiScaleValue(HDC hdc)
{
    if (!hdc) return 1;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT scale=dc->physDev!=&dc->nulldrv ? ((browser_device *)dc->physDev)->dpi_scale : 0;
    release_dc_ptr(dc);
    return scale;
}
BOOL DisplayResizeDC(HDC hdc,int width,int height)
{
    DC *dc=get_dc_ptr(hdc);
    if(!dc)return FALSE;
    browser_device *dev=dc->physDev==&dc->nulldrv ? NULL : (browser_device *)dc->physDev;
    BOOL resized=dev && dev->window_backing && !dev->borrowed_window_dc &&
        scaled_backing_dimensions(&width,&height,dev->dpi_scale) &&
        resize_window_raster(dc,width,height);
    release_dc_ptr(dc);
    return resized;
}
HMENU DisplayFreeDC(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    if (as_printer_device(dc) || ((browser_device *)dc->physDev)->borrowed_window_dc) {
        release_dc_ptr(dc);
        return NULL;
    }
    HMENU menu=((browser_device *)dc->physDev)->menu;
    pthread_mutex_lock(&gdi_lock);
    browser_device **p=&devices;
    while (*p && &(*p)->dev!=dc->physDev) p=&(*p)->next;
    if (*p) *p=(*p)->next;
    pthread_mutex_unlock(&gdi_lock);
    free_dc_ptr(dc);
    return menu;
}
void *DisplayBits(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    void *bits=((browser_device *)dc->physDev)->dib.bits.ptr;
    release_dc_ptr(dc);
    return bits;
}

/* The caller owns the DC, and holds the region object while walking
 * Wine's ordered, disjoint rectangles. Null region = no application clip.
 * A real empty clip instead visits no rectangles. */
static BOOL next_clip_rect(const WINEREGION *clip, unsigned *index, const RECT *bounds, RECT *piece)
{
    if (!clip) {
        if ((*index)++ || clip_rect_empty(bounds)) return FALSE;
        *piece=*bounds;
        return TRUE;
    }
    while (*index<clip->numRects) {
        if (intersect_rect(piece,bounds,&clip->rects[(*index)++])) return TRUE;
    }
    return FALSE;
}

static int bitmap_height(const struct dib_bitmap *b)
{
    return b->height<0 ? -b->height : b->height;
}
static BYTE *bitmap_bits(struct dib_bitmap *b)
{
    return b->external_bits ? b->external_bits : b->bits;
}
static BYTE *bitmap_scanline(struct dib_bitmap *b,int y)
{
    return bitmap_bits(b)+(SIZE_T)(b->height<0 ? y : b->height-1-y)*b->stride;
}
/* As in Wine's copy_bitmap(), a pattern owns its source pixels and palette:
 * editing or deleting the original HBITMAP must not affect the brush. */
static BOOL store_brush_pattern(const LOGBRUSH *brush,struct brush_pattern *pattern)
{
    *pattern=(struct brush_pattern){0};
    if (brush->lbStyle==BS_SOLID || brush->lbStyle==BS_HOLLOW) return TRUE;
    if (brush->lbStyle==BS_HATCHED) return brush->lbHatch<=HS_DIAGCROSS;
    if (brush->lbStyle!=BS_PATTERN) return FALSE;

    HBITMAP handle=(HBITMAP)brush->lbHatch;
    struct dib_bitmap *bitmap=GDI_GetObjPtr(handle,NTGDI_OBJ_BITMAP);
    if (!bitmap) return FALSE;
    if (bitmap->bpp==8 || bitmap->bpp==32) {
        unsigned colors=bitmap->bpp==8 ? 256 : 0;
        UINT stride=(bitmap->width*(bitmap->bpp/8)+3)&~3u;
        UINT height=bitmap_height(bitmap);
        SIZE_T size=(SIZE_T)stride*height;
        BITMAPINFO *info=malloc(sizeof(BITMAPINFOHEADER)+colors*sizeof(RGBQUAD)+size);
        if (info) {
            info->bmiHeader=(BITMAPINFOHEADER){
                .biSize=sizeof(BITMAPINFOHEADER), .biWidth=bitmap->width,
                .biHeight=bitmap->height, .biPlanes=1, .biBitCount=bitmap->bpp,
                .biCompression=BI_RGB, .biSizeImage=size, .biClrUsed=colors,
            };
            region_memcpy(info->bmiColors,bitmap->colors,colors*sizeof(RGBQUAD));
            pattern->info=info;
            pattern->bits.ptr=(BYTE *)info+sizeof(BITMAPINFOHEADER)+colors*sizeof(RGBQUAD);
            for (UINT row=0;row<height;row++)
                region_memcpy((BYTE *)pattern->bits.ptr+(SIZE_T)row*stride,
                              bitmap_bits(bitmap)+(SIZE_T)row*bitmap->stride,stride);
            pattern->usage=DIB_RGB_COLORS;
        }
    }
    GDI_ReleaseObj(handle);
    return pattern->info!=NULL;
}
static HBRUSH create_hollow_brush(void)
{
    const LOGBRUSH brush={BS_HOLLOW,0,0};
    return create_brush(&brush);
}
HBRUSH WINAPI CreateHatchBrush(int style,COLORREF color)
{
    if (style<HS_HORIZONTAL || style>HS_DIAGCROSS) return NULL;
    const LOGBRUSH brush={BS_HATCHED,color,(ULONG_PTR)style};
    return create_brush(&brush);
}
HBRUSH WINAPI CreatePatternBrush(HBITMAP bitmap)
{
    LOGBRUSH brush={BS_PATTERN,0,(ULONG_PTR)bitmap};
    return create_brush(&brush);
}
BOOL WINAPI GetBrushOrgEx(HDC hdc,POINT *origin)
{
    if (!origin) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    *origin=dc->attr->brush_org;
    release_dc_ptr(dc);
    return TRUE;
}
BOOL WINAPI SetBrushOrgEx(HDC hdc,int x,int y,POINT *previous)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (previous) *previous=dc->attr->brush_org;
    dc->attr->brush_org=(POINT){x,y};
    release_dc_ptr(dc);
    return TRUE;
}
typedef struct {
    dib_info dib;
    HBITMAP bitmap;
    BOOL glass_child;
} paint_target;

/* Window pixels are RGBA; selected DIB pixels use native Windows storage.
 * Keep the bitmap handle locked while its backing and palette are in use. */
static BOOL get_paint_target(DC *dc,paint_target *target)
{
    if (dc->physDev==&dc->nulldrv) return FALSE;
    browser_device *device=(browser_device *)dc->physDev;
    struct printer_device *printer=as_printer_device(dc);
    if (printer && (printer->base.tid!=GetCurrentThreadId() || !device->bitmap)) return FALSE;
    target->bitmap=NULL;
    target->glass_child=device->window_backing && device->window_backing->glass_child;
    if (device->display_metrics_only) return FALSE;
    if (device->hwnd) {
        target->dib=device->dib;
        return target->dib.bits.ptr!=NULL;
    }
    HBITMAP handle=device->bitmap;
    struct dib_bitmap *bitmap=GDI_GetObjPtr(handle,NTGDI_OBJ_BITMAP);
    if (!bitmap) return FALSE;
    if (bitmap->bpp<8) {
        GDI_ReleaseObj(handle);
        return FALSE; /* The compact drawing primitives require byte-addressable pixels. */
    }
    target->bitmap=handle;
    if (bitmap->dib_section) target->glass_child=FALSE;
    target->dib=(dib_info){
        .stride=bitmap->height<0 ? (int)bitmap->stride : -(int)bitmap->stride,
        .bit_count=bitmap->bpp, .color_table_size=bitmap->bpp==8 ? 256 : 0,
        .bits.ptr=bitmap_scanline(bitmap,0), .color_table=bitmap->colors,
    };
    return TRUE;
}
static void release_paint_target(const paint_target *target)
{
    if (target->bitmap) GDI_ReleaseObj(target->bitmap);
}
static void paint_target_rect(const paint_target *target,const RECT *rect,DWORD and,DWORD xor)
{
    if (target->dib.bit_count==8) solid_rects_8(&target->dib,1,rect,and,xor);
    else solid_rects_32(&target->dib,1,rect,and,xor);
}

typedef struct {
    HBRUSH handle;
    dib_info dib;
    POINT origin;
    int width,height;
    BOOL hollow,hatch_transparent;
    const BYTE *hatch;
    DWORD solid,background;
    DWORD indexed[256];
} raster_brush;

static DWORD paint_color(const paint_target *target,COLORREF color)
{
    if (!target->bitmap) return 0xff000000u|color;
    return target->dib.bit_count==8
        ? colorref_to_pixel_colortable(&target->dib,color)
        : colorref_to_pixel_888(&target->dib,color);
}
static BOOL resolve_paint_color(const paint_target *target,COLORREF color,DWORD *pixel)
{
    if (target->bitmap && color>>16==0x10ff) {
        /* DIBINDEX, in the same cases as Wine GetPixelColor. */
        *pixel=target->dib.bit_count==8 && LOWORD(color)<256 ? LOWORD(color) : 0;
    } else if (target->bitmap && (color & (1<<24))) {
        return FALSE; /* No logical palette object. */
    } else *pixel=paint_color(target,color);
    return TRUE;
}
static BOOL copy_same_palette(const RGBQUAD *,const RGBQUAD *);
/* Eight-pixel device-anchored hatch masks from Wine win32u/dibdrv/objects.c. */
static const BYTE hatch_rows[6][8]={
    {0x00,0x00,0x00,0xff,0x00,0x00,0x00,0x00},
    {0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x08},
    {0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x01},
    {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80},
    {0x08,0x08,0x08,0xff,0x08,0x08,0x08,0x08},
    {0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81},
};
static BOOL prepare_brush(const paint_target *target,HBRUSH handle,const DC *dc,raster_brush *paint)
{
    BRUSHOBJ *brush=GDI_GetObjPtr(handle,NTGDI_OBJ_BRUSH);
    if (!brush) return FALSE;
    paint->handle=NULL;
    paint->width=0;
    paint->hatch=NULL;
    paint->hollow=brush->logbrush.lbStyle==BS_HOLLOW;
    if (brush->logbrush.lbStyle==BS_HATCHED) {
        paint->hatch=hatch_rows[brush->logbrush.lbHatch];
        paint->hatch_transparent=dc->attr->background_mode==TRANSPARENT;
        paint->width=paint->height=8;
        paint->origin=dc->attr->brush_org;
        BOOL ok=resolve_paint_color(target,brush->logbrush.lbColor,&paint->solid) &&
            (paint->hatch_transparent || resolve_paint_color(target,dc->attr->background_color,&paint->background));
        GDI_ReleaseObj(handle);
        return ok;
    }
    if (brush->logbrush.lbStyle==BS_PATTERN && brush->pattern.info) {
        const BITMAPINFO *info=brush->pattern.info;
        const BITMAPINFOHEADER *header=&info->bmiHeader;
        paint->width=header->biWidth;
        paint->height=header->biHeight<0 ? -header->biHeight : header->biHeight;
        int stride=((paint->width*(header->biBitCount/8)+3)&~3);
        paint->dib=(dib_info){
            .bits.ptr=(BYTE *)brush->pattern.bits.ptr+(header->biHeight<0 ? 0 : (paint->height-1)*stride),
            .stride=header->biHeight<0 ? stride : -stride, .bit_count=header->biBitCount,
        };
        paint->origin=dc->attr->brush_org;
        paint->handle=handle; /* Keep the immutable bitmap snapshot alive. */
        if (header->biBitCount==8) {
            BOOL same=target->dib.bit_count==8 &&
                copy_same_palette(target->dib.color_table,info->bmiColors);
            for (unsigned i=0;i<256;i++) {
                RGBQUAD c=info->bmiColors[i];
                paint->indexed[i]=same ? i : paint_color(target,RGB(c.rgbRed,c.rgbGreen,c.rgbBlue));
            }
        }
        return TRUE;
    }
    BOOL ok=paint->hollow || (brush->logbrush.lbStyle==BS_SOLID &&
        resolve_paint_color(target,handle==dc_brush ? dc->attr->brush_color : brush->logbrush.lbColor,&paint->solid));
    GDI_ReleaseObj(handle);
    return ok;
}

/* Wine's dibdrv tiles in device coordinates, not relative to the bounds of
 * each clipped rectangle. Widen subtraction so extreme brush origins work. */
static int pattern_offset(int position,int origin,int dimension)
{
    int offset=((INT64)position-origin)%dimension;
    return offset<0 ? offset+dimension : offset;
}
static DWORD bitmap_brush_pixel(const paint_target *target,const raster_brush *brush,const BYTE *row,int col)
{
    if (brush->dib.bit_count==8) return brush->indexed[row[col]];
    DWORD bgrx=((const DWORD *)row)[col];
    return target->bitmap && target->dib.bit_count==32 ? bgrx
        : paint_color(target,RGB(bgrx>>16,bgrx>>8,bgrx));
}
static void brush_rop_masks(const paint_target *target,int rop,DWORD pixel,DWORD *and,DWORD *xor)
{
    unsigned table=rop-1, diff=table^(table>>1);
    *and=(~pixel&(0u-(diff&1))) | (pixel&(0u-((diff>>2)&1)));
    *xor=(~pixel&(0u-(table&1))) | (pixel&(0u-((table>>2)&1)));
    if (!target->bitmap) {
        *and&=0x00ffffffu;
        *xor|=0xff000000u;
    }
}
static void paint_brush_rect(const paint_target *target,const RECT *rect,const raster_brush *brush,int rop)
{
    if (brush->hollow || rop==R2_NOP) return;
    if (!brush->width) {
        DWORD and,xor;
        brush_rop_masks(target,rop,brush->solid,&and,&xor);
        paint_target_rect(target,rect,and,xor);
        return;
    }

    int start=pattern_offset(rect->left,brush->origin.x,brush->width);
    int row=pattern_offset(rect->top,brush->origin.y,brush->height);
    for (int y=rect->top;y<rect->bottom;y++) {
        const BYTE *src=brush->hatch ? NULL :
            (const BYTE *)brush->dib.bits.ptr+(INT_PTR)row*brush->dib.stride;
        BYTE *dst=(BYTE *)target->dib.bits.ptr+(INT_PTR)y*target->dib.stride;
        int col=start;
        for (int x=rect->left;x<rect->right;x++) {
            if (!brush->hatch || (brush->hatch[row]&(0x80u>>col)) || !brush->hatch_transparent) {
                DWORD pixel=brush->hatch ? ((brush->hatch[row]&(0x80u>>col)) ? brush->solid : brush->background) :
                    bitmap_brush_pixel(target,brush,src,col),and,xor;
                brush_rop_masks(target,rop,pixel,&and,&xor);
                if (target->dib.bit_count==8) dst[x]=(dst[x]&and)^xor;
                else {
                    DWORD *word=&((DWORD *)dst)[x];
                    *word=(*word&and)^xor;
                }
            }
            if (++col==brush->width) col=0;
        }
        if (++row==brush->height) row=0;
    }
}
BOOL WINAPI PatBlt(HDC hdc,int x,int y,int w,int h,DWORD rop)
{
    BOOL use_brush=rop==PATCOPY || rop==PATINVERT;
    if (w<=0 || h<=0 || (!use_brush && rop!=BLACKNESS && rop!=WHITENESS && rop!=DSTINVERT))
        return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    INT64 right=(INT64)x+w, bottom=(INT64)y+h;
    RECT mapped={max(0,x),max(0,y),min((INT64)dc->device_rect.right,right),
                 min((INT64)dc->device_rect.bottom,bottom)};
    if (!identity_mapping(dc)) {
        if (right>INT_MAX || bottom>INT_MAX) { release_dc_ptr(dc); return FALSE; }
        RECT input={x,y,(int)right,(int)bottom};
        if (!map_rectangle(dc,&input,FALSE)) { release_dc_ptr(dc); return FALSE; }
        if (!intersect_rect(&mapped,&input,&dc->device_rect)) {
            release_dc_ptr(dc);
            return TRUE;
        }
    }
    paint_target target;
    BOOL ok=FALSE;
    if (get_paint_target(dc,&target)) {
        DWORD and=0, xor=0;
        if (rop==BLACKNESS && !target.bitmap) xor=0xff000000u;
        if (rop==WHITENESS || rop==DSTINVERT) xor=0xffffffffu;
        if (rop==DSTINVERT) and=target.bitmap ? 0xffffffffu : 0x00ffffffu;
        raster_brush brush;
        brush.handle=NULL;
        if (!use_brush || prepare_brush(&target,dc->hBrush,dc,&brush)) {
            HRGN handle=dc->hClipRgn;
            WINEREGION *clip=handle ? GDI_GetObjPtr(handle,NTGDI_OBJ_REGION) : NULL;
            ok=!handle || clip;
            unsigned next=0;
            RECT piece;
            while (ok && next_clip_rect(clip,&next,&mapped,&piece)) {
                if (!target.bitmap && target.glass_child && (rop==BLACKNESS ||
                    (rop==PATCOPY && !brush.hollow && !brush.width && !(brush.solid&0xffffff))))
                    paint_target_rect(&target,&piece,0,0);
                else if (use_brush) paint_brush_rect(&target,&piece,&brush,rop==PATINVERT ? R2_XORPEN : R2_COPYPEN);
                else paint_target_rect(&target,&piece,and,xor);
            }
            if (brush.handle) GDI_ReleaseObj(brush.handle);
            if (clip) GDI_ReleaseObj(handle);
        }
        release_paint_target(&target);
    }
    release_dc_ptr(dc);
    return ok;
}

/* Adapt Wine win32u/painting.c and dibdrv_PaintRgn to the compact MM_TEXT
 * window or selected DIB. Intersect the region with Wine's application clip
 * before rasterizing, so holes remain holes and each pixel is visited once. */
static BOOL paint_device_region(DC *dc, HRGN handle, HBRUSH brush_handle, BOOL invert, INT rop)
{
    paint_target target;
    if (!get_paint_target(dc,&target)) return FALSE;

    DWORD and=0, xor=0;
    if (invert) {
        /* Win32 R2_NOT inverts storage bits. Window output has opaque alpha. */
        and=target.bitmap ? 0xffffffffu : 0x00ffffffu;
        xor=0xffffffffu;
    }
    raster_brush brush;
    brush.handle=NULL;
    if (!invert && !prepare_brush(&target,brush_handle,dc,&brush)) {
        release_paint_target(&target);
        return FALSE;
    }

    WINEREGION *region=GDI_GetObjPtr(handle,NTGDI_OBJ_REGION);
    if (!region) {
        if (brush.handle) GDI_ReleaseObj(brush.handle);
        release_paint_target(&target);
        return FALSE;
    }
    WINEREGION clipped;
    BOOL ok=TRUE, have_clipped=FALSE;
    HRGN clip_handle=dc->hClipRgn;
    if (clip_handle) {
        WINEREGION *clip=GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION);
        if (clip) {
            have_clipped=init_region(&clipped,1);
            ok=have_clipped && REGION_IntersectRegion(&clipped,region,clip);
            GDI_ReleaseObj(clip_handle);
        } else ok=FALSE;
    }
    if (ok) {
        const WINEREGION *visible=have_clipped ? &clipped : region;
        for (unsigned i=0;i<visible->numRects;i++) {
            RECT piece;
            if (intersect_rect(&piece,&visible->rects[i],&dc->device_rect)) {
                if (invert) paint_target_rect(&target,&piece,and,xor);
                else paint_brush_rect(&target,&piece,&brush,rop);
            }
        }
    }
    if (have_clipped) destroy_region(&clipped);
    GDI_ReleaseObj(handle);
    if (brush.handle) GDI_ReleaseObj(brush.handle);
    release_paint_target(&target);
    return ok;
}

static BOOL paint_region(DC *dc, HRGN handle, HBRUSH brush, BOOL invert)
{
    return identity_mapping(dc) && paint_device_region(dc,handle,brush,invert,R2_COPYPEN);
}

BOOL WINAPI NtGdiFillRgn(HDC hdc, HRGN region, HBRUSH brush)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,brush,FALSE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI PaintRgn(HDC hdc, HRGN region)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,dc->hBrush,FALSE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI NtGdiInvertRgn(HDC hdc, HRGN region)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,NULL,TRUE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI NtGdiFrameRgn(HDC hdc, HRGN region, HBRUSH brush, INT width, INT height)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    WINEREGION *source=GDI_GetObjPtr(region,NTGDI_OBJ_REGION);
    BOOL ok=FALSE;
    if (source) {
        /* REGION_FrameRgn shifts in both directions using signed LONGs.
         * Keep the source locked until both its extents check and the
         * original Wine operation complete. */
        INT64 x=width<0 ? -(INT64)width : width;
        INT64 y=height<0 ? -(INT64)height : height;
        RECT bounds=source->extents;
        if (x<=INT_MAX && y<=INT_MAX &&
            bounds.left-x>=LONG_MIN && bounds.right+x<=LONG_MAX &&
            bounds.top-y>=LONG_MIN && bounds.bottom+y<=LONG_MAX) {
            HRGN edge=NtGdiCreateRectRgn(0,0,0,0);
            if (edge) {
                if (REGION_FrameRgn(edge,region,width,height))
                    ok=paint_region(dc,edge,brush,FALSE);
                NtGdiDeleteObjectApp(edge);
            }
        }
        GDI_ReleaseObj(region);
    }
    release_dc_ptr(dc);
    return ok;
}

#include "gdi-bitmap-layout.h"

static HBITMAP allocate_bitmap_storage(int width,int height,UINT bpp,BOOL dib_section,
                               UINT colors_used,UINT colors_important,const RGBQUAD *palette,
                               UINT palette_entries,void **bits,HANDLE section,DWORD offset,DWORD compression)
{
    UINT stride;
    if (!bitmap_layout(width,height,bpp,&stride) ||
        (bpp!=1 && bpp!=8 && bpp!=32) || (bpp<=8 && (!palette || colors_used>(1u<<bpp) || palette_entries>(1u<<bpp))))
        return NULL;
    SIZE_T bytes=(SIZE_T)stride*(height<0 ? -height : height);
    DWORD delta=offset&0xffff;
    if (bytes>~(SIZE_T)0-(section ? delta : sizeof(struct dib_bitmap))) return NULL;
    struct dib_bitmap *b=calloc(1,sizeof(*b)+(section ? 0 : bytes));
    if (!b) return NULL;
    /* Like Wine's NtGdiCreateDIBSection, align the view to the Windows
     * allocation granularity and keep the pixel pointer DWORD-aligned.
     * The view outlives the caller's handle, including deferred deletes. */
    BYTE *view=NULL;
    if (section) {
        view=MapViewOfFile(section,FILE_MAP_WRITE,0,offset-delta,bytes+delta);
        if (!view) { free(b); return NULL; }
        b->section=section;
        b->offset=offset;
        b->external_bits=view+delta;
    }
    b->width=width;
    b->height=height;
    b->stride=stride;
    b->bpp=bpp;
    b->dib_section=dib_section;
    b->compression=compression;
    b->colors_used=bpp<=8 && !colors_used ? 1u<<bpp : colors_used;
    b->colors_important=colors_important;
    if (bpp<=8)
        for (unsigned i=0;i<palette_entries;i++) b->colors[i]=palette[i];
    HBITMAP handle=alloc_gdi_handle(&b->header,NTGDI_OBJ_BITMAP,NULL);
    if (!handle) { if (view) UnmapViewOfFile(view); free(b); return NULL; }
    if (bits) *bits=bitmap_bits(b);
    return handle;
}
static HBITMAP allocate_bitmap(int width,int height,UINT bpp,BOOL dib_section,
                               UINT colors_used,UINT colors_important,const RGBQUAD *palette,
                               UINT palette_entries,void **bits)
{
    return allocate_bitmap_storage(width,height,bpp,dib_section,colors_used,colors_important,palette,
                                   palette_entries,bits,NULL,0,BI_RGB);
}
#include "gdi-printer-page-fixture.h"
#include "gdi-print-job.h"
#include "gdi-device-queries.h"
static HBITMAP get_default_bitmap(void)
{
    pthread_mutex_lock(&gdi_lock);
    if (!stock_bitmap) {
        struct dib_bitmap *bitmap=calloc(1,sizeof(*bitmap)+4);
        if (bitmap) {
            bitmap->width=bitmap->height=1;
            bitmap->stride=4;
            stock_bitmap=alloc_gdi_handle(&bitmap->header,NTGDI_OBJ_BITMAP,NULL);
            if (!stock_bitmap) free(bitmap);
        }
    }
    HBITMAP result=stock_bitmap;
    pthread_mutex_unlock(&gdi_lock);
    return result;
}
/* Device-dependent bitmap input uses top-down, WORD-aligned scanlines.
 * Keep the compact DIB's DWORD pitch and bottom-up storage private. */
static UINT ddb_stride(UINT width,UINT bpp)
{
    return (((UINT64)width*bpp+15)/16)*2;
}

HBITMAP WINAPI CreateBitmap(INT width,INT height,UINT planes,UINT bpp,const void *pixels)
{
    if (!width || !height) return get_default_bitmap();
    if (width==INT_MIN || height==INT_MIN ||
        planes!=1 || !bpp || bpp>32) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (width<0) width=-width;
    if (height<0) height=-height;
    if (bpp!=1 && bpp!=8 && bpp!=32) {
        RtlSetLastWin32Error(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    RGBQUAD table[256];
    UINT colors=bpp==32 ? 0 : 1u<<bpp;
    for (UINT i=0;i<colors;i++) {
        BYTE level=(BYTE)(i*255/(colors-1));
        table[i]=(RGBQUAD){level,level,level,0};
    }
    void *bits;
    HBITMAP handle=allocate_bitmap(width,height,bpp,FALSE,colors,0,table,colors,&bits);
    if (!handle) { RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    if (pixels) {
        const UINT source=ddb_stride(width,bpp),target=(source+3u)&~3u;
        for (INT y=0;y<height;y++)
            memcpy((BYTE *)bits+(SIZE_T)(height-1-y)*target,(const BYTE *)pixels+(SIZE_T)y*source,source);
    }
    return handle;
}

static HBITMAP create_dib_section(const BITMAPINFO *info,UINT usage,void **bits,
                                  HANDLE mapping,DWORD offset,INT scale)
{
    void *ignored;
    if (!bits) bits=&ignored;
    *bits=NULL;
    if (!info || scale<=0) return NULL;
    const BITMAPINFOHEADER *h=&info->bmiHeader;
    BOOL fields=h->biCompression==BI_BITFIELDS;
    if ((offset&3) || (!mapping && offset) || usage!=DIB_RGB_COLORS || h->biSize<sizeof(*h) ||
        h->biPlanes!=1 || (h->biCompression!=BI_RGB && !fields)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (fields) {
        /* V4 and V5 embed the same three RGB masks that follow a
         * BITMAPINFOHEADER. The shared GDI raster stores B,G,R,A bytes. */
        if (h->biBitCount!=32 || (h->biSize!=sizeof(*h) && h->biSize<sizeof(*h)+3*sizeof(DWORD))) {
            RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        const DWORD *masks=(const DWORD *)(h+1);
        if (masks[0]!=0x00ff0000 || masks[1]!=0x0000ff00 || masks[2]!=0x000000ff) {
            RtlSetLastWin32Error(ERROR_NOT_SUPPORTED);
            return NULL;
        }
    }
    INT64 width=(INT64)h->biWidth*scale,height=(INT64)h->biHeight*scale;
    if (scale>1 && (width>INT_MAX || width < -INT_MAX || height>INT_MAX || height < -INT_MAX)) {
        RtlSetLastWin32Error(ERROR_ARITHMETIC_OVERFLOW);
        return NULL;
    }
    return allocate_bitmap_storage((INT)width,(INT)height,h->biBitCount,TRUE,h->biClrUsed,
                           h->biClrImportant,(const RGBQUAD *)((const BYTE *)info+h->biSize),
                           h->biClrUsed ? h->biClrUsed : h->biBitCount==1 ? 2 : 256,
                           bits,mapping,offset,h->biCompression);
}
HBITMAP WINAPI CreateDIBSection(HDC hdc,const BITMAPINFO *info,UINT usage,void **bits,HANDLE mapping,DWORD offset)
{
    return create_dib_section(info,usage,bits,mapping,offset,1);
}
HBITMAP WINAPI CreateDPIScaledDIBSection(HDC hdc,const BITMAPINFO *info,UINT usage,void **bits,
                                       HANDLE mapping,DWORD offset,DWORD reserved)
{
    /* Windows' GDI32FULL wrapper preserves the six DIB parameters,
     * ignores the trailing slot and requests physical backing scaling. */
    (void)reserved;
    return create_dib_section(info,usage,bits,mapping,offset,GetDCDpiScaleValue(hdc));
}
HBITMAP WINAPI CreateCompatibleBitmap(HDC hdc,int width,int height)
{
    /* Wine's public zero-sized call returns the same stock 1x1 bitmap. */
    if (!width || !height) return get_default_bitmap();
    if (width==INT_MIN || height==INT_MIN) return NULL;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    HBITMAP result=NULL;
    browser_device *device=(browser_device *)dc->physDev;
    if (device->hwnd) {
        /* Display DCs share the software display's 32-bit color format,
         * but compatible DDBs own separate pixels and expose no raw pointer. */
        result=allocate_bitmap(width<0 ? -width : width,height<0 ? -height : height,
                               32,FALSE,0,0,NULL,0,NULL);
    } else {
        struct dib_bitmap *source=GDI_GetObjPtr(device->bitmap,NTGDI_OBJ_BITMAP);
        if (source) {
            if (source->dib_section) {
                /* Like Wine's NtGdiCreateCompatibleBitmap, the dimensions
                 * come from the request; the selected DIB supplies the
                 * format and the current palette, not its pixel contents. */
                result=allocate_bitmap_storage(width,height,source->bpp,TRUE,source->colors_used,
                                       source->colors_important,source->colors,256,NULL,NULL,0,source->compression);
            } else if (source->bpp==32) {
                result=allocate_bitmap(width<0 ? -width : width,height<0 ? -height : height,
                                       32,FALSE,0,0,NULL,0,NULL);
            }
            /* The stock mono bitmap is not a drawable mono surface. */
            GDI_ReleaseObj(device->bitmap);
        }
    }
    release_dc_ptr(dc);
    return result;
}
static INT get_logical_font(HGDIOBJ handle,int bytes,void *out,BOOL *is_font)
{
    struct logical_font *font=GDI_GetObjPtr(handle,NTGDI_OBJ_FONT);
    if (!(*is_font=(font!=NULL))) return 0;
    INT result=sizeof(LOGFONTW);
    if (out) {
        if ((ULONG_PTR)out<0x10000) {
            RtlSetLastWin32Error(ERROR_NOACCESS);
            result=0;
        } else if (bytes<=0) result=0;
        else {
            if (bytes<result) result=bytes;
            region_memcpy(out,&font->logfont,result);
        }
    }
    GDI_ReleaseObj(handle);
    return result;
}
static INT get_bitmap_object(HGDIOBJ handle,int bytes,void *out)
{
    struct dib_bitmap *bitmap=GDI_GetObjPtr(handle,NTGDI_OBJ_BITMAP);
    if (!bitmap) return 0;
    INT result=0;
    if (!out) result=sizeof(BITMAP);
    else if (bytes>=(int)sizeof(BITMAP)) {
        BITMAP info={.bmWidth=bitmap->width,.bmHeight=bitmap_height(bitmap),
                     .bmWidthBytes=bitmap->dib_section ? bitmap->stride :
                          bitmap->bpp ? ddb_stride(bitmap->width,bitmap->bpp) : 2,
                     .bmPlanes=1,.bmBitsPixel=bitmap->bpp ? bitmap->bpp : 1,
                     .bmBits=bitmap->dib_section ? bitmap_bits(bitmap) : NULL};
        if (bitmap->dib_section && bytes>=(int)sizeof(DIBSECTION)) {
            DIBSECTION section={
                .dsBm=info,
                .dshSection=bitmap->section,.dsOffset=bitmap->offset,
                .dsBmih={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=info.bmWidth,.biHeight=info.bmHeight,
                         .biPlanes=1,.biBitCount=info.bmBitsPixel,.biCompression=bitmap->compression,
                         .biSizeImage=(DWORD)info.bmWidthBytes*info.bmHeight,
                         .biClrUsed=bitmap->colors_used,.biClrImportant=bitmap->colors_important},
            };
            if (bitmap->compression==BI_BITFIELDS) {
                section.dsBitfields[0]=0x00ff0000;
                section.dsBitfields[1]=0x0000ff00;
                section.dsBitfields[2]=0x000000ff;
            }
            region_memcpy(out,&section,sizeof(section));
            result=sizeof(section);
        } else {
            region_memcpy(out,&info,sizeof(info));
            result=sizeof(info);
        }
    }
    GDI_ReleaseObj(handle);
    return result;
}
INT WINAPI GetObjectW(HGDIOBJ handle,int bytes,void *out)
{
    if (get_object_type(handle)==NTGDI_OBJ_PAL) return get_palette_object(handle,bytes,out);
    BOOL is_font;
    INT result=get_logical_font(handle,bytes,out,&is_font);
    return is_font ? result : get_bitmap_object(handle,bytes,out);
}
INT WINAPI GetObjectA(HGDIOBJ handle,int bytes,void *out)
{
    if (get_object_type(handle)==NTGDI_OBJ_PAL) return get_palette_object(handle,bytes,out);
    /* ANSI font conversion is not part of the logical Unicode font path.
     * Keep the existing BITMAP/DIBSECTION behavior; never return LOGFONTW. */
    return get_bitmap_object(handle,bytes,out);
}
/* Bounded GetDIBits port of the matching/extents subset of Wine's
 * NtGdiGetDIBitsInternal. No implicit scaling, quantization or RLE. */
INT WINAPI GetDIBits(HDC hdc,HBITMAP handle,UINT first,UINT lines,void *bits,BITMAPINFO *info,UINT usage)
{
    if (!info || info->bmiHeader.biSize!=sizeof(BITMAPINFOHEADER) || usage!=DIB_RGB_COLORS) return 0;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) { RtlSetLastWin32Error(ERROR_INVALID_PARAMETER); return 0; }
    struct dib_bitmap *bmp=GDI_GetObjPtr(handle,NTGDI_OBJ_BITMAP);
    INT result=0;
    if (bmp && bmp->bpp) {
        BITMAPINFOHEADER *header=&info->bmiHeader;
        int src_height=bitmap_height(bmp);
        int requested=header->biHeight;
        if (requested==INT_MIN) goto done;
        UINT height=requested<0 ? -requested : requested;
        BOOL transfer=bits && lines && first<height;
        if (!transfer && !header->biBitCount) {
            /* Wine's depth-zero inquiry writes only the header and reports
             * 32-bit BITFIELDS without touching a caller's color table. */
            *header=(BITMAPINFOHEADER){
                .biSize=sizeof(*header),.biWidth=bmp->width,.biHeight=src_height,.biPlanes=1,
                .biBitCount=bmp->bpp,.biCompression=bmp->bpp==32 ? BI_BITFIELDS : BI_RGB,
                .biSizeImage=bmp->stride*src_height,
            };
            result=src_height;
            goto done;
        }
        int width=header->biWidth;
        unsigned depth=header->biBitCount;
        BOOL fields=header->biCompression==BI_BITFIELDS;
        if (width<=0 || width>bmp->width || !height || height>src_height ||
            (header->biCompression!=BI_RGB && !(fields && depth==32)) ||
            (lines && header->biPlanes!=1) || (depth!=24 && depth!=32 && !((depth==1 || depth==8) && bmp->bpp==depth)))
            goto done;
        unsigned stride;
        if (!bitmap_layout(width,height,depth,&stride)) goto done;
        unsigned pixel_bytes=depth/8, row_bytes=((UINT64)width*depth+7)/8;
        if (transfer) {
            UINT count=min(lines,height-first);
            UINT_PTR output=(UINT_PTR)bits, backing=(UINT_PTR)bitmap_bits(bmp);
            if (output<=backing ? backing-output<(SIZE_T)count*stride
                                : output-backing<(SIZE_T)src_height*bmp->stride)
                goto done; /* Partial self-export would overwrite source rows. */

            /* startscan counts from the requested bottom in both
             * orientations. The sign only changes how scans are packed. */
            int y=requested<0 ? height-first-count : height-first-1;
            int dy=requested<0 ? 1 : -1;
            BYTE *row=bits;
            for (UINT i=0;i<count;i++,row+=stride,y+=dy) {
                const BYTE *source=bitmap_scanline(bmp,y);
                if (depth==bmp->bpp) {
                    region_memcpy(row,source,row_bytes);
                } else {
                    for (int x=0;x<width;x++) {
                        BYTE *pixel=row+x*pixel_bytes;
                        if (bmp->bpp<=8) {
                            unsigned index=bmp->bpp==1 ? (source[x/8]>>(7-x%8))&1 : source[x];
                            const RGBQUAD *c=&bmp->colors[index];
                            pixel[0]=c->rgbBlue;
                            pixel[1]=c->rgbGreen;
                            pixel[2]=c->rgbRed;
                            if (depth==32) pixel[3]=0;
                        } else region_memcpy(pixel,source+x*4,3);
                    }
                }
                gdi_memset(row+row_bytes,0,stride-row_bytes);
            }
            result=count;
        } else result=1;
        if (depth==8 || depth==1)
            region_memcpy(info->bmiColors,bmp->colors,bmp->colors_used*sizeof(RGBQUAD));
        else if (fields) {
            const DWORD masks[]={0x00ff0000u,0x0000ff00u,0x000000ffu};
            region_memcpy(info->bmiColors,masks,sizeof(masks));
        }
        header->biClrUsed=0;
        header->biSizeImage=stride*height;
    }
done:
    if (bmp) GDI_ReleaseObj(handle);
    release_dc_ptr(dc);
    return result;
}
HDC WINAPI CreateCompatibleDC(HDC parent)
{
    BOOL glass_child=FALSE;
    if (parent) {
        DC *from=get_dc_ptr(parent);
        if (!from) return NULL;
        if (from->physDev!=&from->nulldrv && !as_printer_device(from)) {
            browser_device *view=(browser_device *)from->physDev;
            glass_child=view->window_backing && view->window_backing->glass_child;
        }
        release_dc_ptr(from);
    }
    HBITMAP stock=get_default_bitmap();
    if (!stock) return NULL;
    HDC h=DisplayDC(NULL,1,1,NULL);
    if (!h) return NULL;
    DC *dc=get_dc_ptr(h);
    ((browser_device *)dc->physDev)->bitmap=GDI_inc_ref_count(stock);
    ((browser_device *)dc->physDev)->window_backing->glass_child=glass_child;
    release_dc_ptr(dc);
    return h;
}
BOOL WINAPI DeleteDC(HDC h)
{
    DC *dc=get_dc_ptr(h); if(!dc) return FALSE;
    struct printer_device *printer=as_printer_device(dc);
    if (printer) {
        if (printer->base.tid!=GetCurrentThreadId()) { release_dc_ptr(dc); return FALSE; }
        BOOL abort = printer->document;
        drop_printer_page(printer);
        free_dc_ptr(dc);
        if (abort) GuiRequest((HWND)h, GUI_GUEST_PRINT, GUEST_PRINT_ABORT, NULL);
        return TRUE;
    }
    const browser_device *device=dc->physDev==&dc->nulldrv ? NULL : (browser_device *)dc->physDev;
    BOOL memory=device && !device->hwnd && !device->borrowed_window_dc;
    release_dc_ptr(dc);
    if(memory) DisplayFreeDC(h);
    return memory;
}
BOOL WINAPI DeleteObject(HGDIOBJ obj)
{
    DC *dc=GDI_GetObjPtr(obj,NTGDI_OBJ_DC);
    if (dc) {
        BOOL restricted=dc->attr->emf || as_printer_device(dc)!=NULL ||
            (dc->physDev!=&dc->nulldrv && ((browser_device *)dc->physDev)->borrowed_window_dc);
        GDI_ReleaseObj(obj);
        if (restricted) return FALSE;
    }
    return obj && obj!=stock_bitmap && obj!=white_brush && obj!=black_brush &&
           obj!=hollow_brush && obj!=dc_brush && obj!=black_pen &&
           obj!=white_pen && obj!=null_pen && obj!=dc_pen && NtGdiDeleteObjectApp(obj);
}
static HPEN create_cosmetic_pen(int style,COLORREF color)
{
    struct cosmetic_pen *pen=calloc(1,sizeof(*pen));
    if (!pen) return NULL;
    pen->color=color;
    pen->invisible=(style&PS_STYLE_MASK)==PS_NULL;
    pen->alternate=(style&PS_STYLE_MASK)==PS_ALTERNATE;
    pen->geometric=(style&PS_TYPE_MASK)==PS_GEOMETRIC;
    HPEN handle=alloc_gdi_handle(&pen->header,NTGDI_OBJ_PEN,NULL);
    if (!handle) free(pen);
    return handle;
}
HPEN WINAPI CreatePen(int style,int width,COLORREF color)
{
    if (style!=PS_NULL && (style!=PS_SOLID || width < -1 || width > 1)) return NULL;
    return create_cosmetic_pen(style,color);
}
/* Both geometric and cosmetic solid strokes of one device pixel are
 * represented by the compact brush/pen path. Wider and patterned pens
 * need joins, caps and dash phases that this path cannot represent. */
HPEN WINAPI ExtCreatePen(DWORD style,DWORD width,const LOGBRUSH *brush,DWORD count,const DWORD *entries)
{
    if (!brush || count || (style&PS_STYLE_MASK)==PS_USERSTYLE) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if ((style&PS_STYLE_MASK)==PS_NULL || brush->lbStyle==BS_NULL)
        return create_cosmetic_pen(PS_NULL,0);
    if ((style&PS_TYPE_MASK)==PS_COSMETIC && width!=1) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (width>1 || brush->lbStyle!=BS_SOLID ||
        ((style&PS_STYLE_MASK)!=PS_SOLID && (style&PS_STYLE_MASK)!=PS_ALTERNATE)) {
        RtlSetLastWin32Error(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    return create_cosmetic_pen(style,brush->lbColor);
}
HPEN WINAPI ExecuteCreateFocusPen(void)
{
    return create_cosmetic_pen(PS_ALTERNATE,0);
}
static HPEN select_cosmetic_pen(HDC hdc,HPEN pen)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    HPEN previous=dc->hPen;
    dc->hPen=GDI_inc_ref_count(pen);
    GDI_dec_ref_count(previous);
    release_dc_ptr(dc);
    return previous;
}
HGDIOBJ WINAPI SelectObject(HDC h,HGDIOBJ obj)
{
    struct logical_font *font=GDI_GetObjPtr(obj,NTGDI_OBJ_FONT);
    if (font) {
        DC *dc=get_dc_ptr(h);
        HFONT previous=NULL;
        if (dc) {
            previous=dc->hFont;
            dc->hFont=GDI_inc_ref_count(obj);
            select_device_font(dc,&font->logfont);
            GDI_dec_ref_count(previous);
            release_dc_ptr(dc);
        }
        GDI_ReleaseObj(obj);
        return previous;
    }
    if (GDI_GetObjPtr(obj,NTGDI_OBJ_PEN)) {
        HPEN previous=select_cosmetic_pen(h,obj);
        GDI_ReleaseObj(obj);
        return previous;
    }
    struct dib_bitmap *bitmap=GDI_GetObjPtr(obj,NTGDI_OBJ_BITMAP);
    if (!bitmap) return NtGdiSelectBrush(h,obj);
    DC *dc=get_dc_ptr(h);
    HBITMAP old=NULL;
    if (dc) {
        browser_device *device=(browser_device *)dc->physDev;
        if (dc->physDev!=&dc->nulldrv && !device->hwnd
            && !as_printer_device(dc)
            && !device->display_metrics_only
            && (!bitmap->memory_dc || bitmap->memory_dc==h)
        ) {
            if (device->bitmap==obj) old=obj;
            /* A saved bitmap remains reserved to the DC that saved it. */
            else if (obj==stock_bitmap || !bitmap->header.selcount || dc_has_saved_bitmap(dc,obj)) {
                old=device->bitmap;
                device->bitmap=GDI_inc_ref_count(obj);
                dc->attr->vis_rect=dc->device_rect=(RECT){0,0,bitmap->width,bitmap_height(bitmap)};
                if (old) GDI_dec_ref_count(old);
            }
        }
        release_dc_ptr(dc);
    }
    GDI_ReleaseObj(obj);
    return old;
}
static HBITMAP selected(HDC h) {
    DC *dc=get_dc_ptr(h); if(!dc)return NULL;
    HBITMAP bmp=dc->physDev==&dc->nulldrv ? NULL : ((browser_device *)dc->physDev)->bitmap;
    release_dc_ptr(dc);return bmp;
}

/* Wine's font driver returns the realized face. Its null driver falls back
 * to the selected logical font's name when there is no realized face. */
INT WINAPI GetTextFaceW(HDC hdc, INT count, WCHAR *name)
{
    DC *dc = get_dc_ptr(hdc);
    if (!dc) return 0;
    browser_device *device = (browser_device *)dc->physDev;
    struct logical_font *logical = NULL;
    const WCHAR *face = NULL;
    if (dc->hFont != system_font && dc->physDev != &dc->nulldrv && device->selected_face)
        face = device->selected_face->face.family;
    else if ((logical = GDI_GetObjPtr(dc->hFont, NTGDI_OBJ_FONT)))
        face = logical->logfont.lfFaceName;

    INT length = 0;
    if (face) {
        while (length < LF_FACESIZE - 1 && face[length]) length++;
        length++;
        if (name) {
            length = min(length, count);
            if (length > 0) {
                for (INT i = 0; i < length - 1; i++) name[i] = face[i];
                name[length - 1] = 0;
            }
        }
    }
    if (logical) GDI_ReleaseObj(dc->hFont);
    release_dc_ptr(dc);
    return length;
}
static UINT color_table(HDC h,UINT start,UINT count,RGBQUAD *colors,BOOL set) {
    if (!colors) return 0;
    HBITMAP obj=selected(h);
    struct dib_bitmap *b=GDI_GetObjPtr(obj,NTGDI_OBJ_BITMAP);
    if(!b)return 0;
    count=b->bpp==8 && start<256 ? min(count,256-start) : 0;
    for(UINT i=0;i<count;i++) if(set)b->colors[start+i]=colors[i];else colors[i]=b->colors[start+i];
    GDI_ReleaseObj(obj);return count;
}
UINT WINAPI SetDIBColorTable(HDC h,UINT start,UINT count,const RGBQUAD *colors) {return color_table(h,start,count,(RGBQUAD *)colors,TRUE);}
UINT WINAPI GetDIBColorTable(HDC h,UINT start,UINT count,RGBQUAD *colors) {return color_table(h,start,count,colors,FALSE);}
ULONG WINAPI DdQueryDisplaySettingsUniqueness(void)
{
    return GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_GENERATION,NULL);
}

int WINAPI GetDeviceCaps(HDC h,int index) {
    DC *dc=get_dc_ptr(h);
    if (!dc) return 0;
    struct printer_device *printer=as_printer_device(dc);
    if (printer) {
        INT result=printer_caps(printer,index);
        release_dc_ptr(dc);
        return result;
    }
    BOOL metrics=dc->physDev!=&dc->nulldrv && ((browser_device *)dc->physDev)->display_metrics_only;
    RECT rect=dc->device_rect;
    release_dc_ptr(dc);
    if (metrics) {
        switch (index) {
        case TECHNOLOGY: return DT_RASDISPLAY;
        case HORZRES: case DESKTOPHORZRES: return rect.right;
        case VERTRES: case DESKTOPVERTRES: return rect.bottom;
        case HORZSIZE: return max(1,((LONGLONG)rect.right*254+480)/960);
        case VERTSIZE: return max(1,((LONGLONG)rect.bottom*254+480)/960);
        case RASTERCAPS: return 0;
        default: break;
        }
    }
    switch(index){case RASTERCAPS:return RC_BITBLT|RC_DIBTODEV|RC_STRETCHBLT|RC_STRETCHDIB;
    case BITSPIXEL:return 32;case PLANES:return 1;case LOGPIXELSX:case LOGPIXELSY:return 96;default:return 0;}
}
#include "gdi-emf.h"
#define SaveDC NtGdiSaveDC
#define RestoreDC NtGdiRestoreDC
#include "gdi-metafile-enum.h"
#undef RestoreDC
#undef SaveDC
struct indexed_copy { void *dst;const void *src;const DWORD *palette;int w,h,dst_stride,src_stride,sw,sh; };
void DisplayIndexed(const struct indexed_copy *);
enum copy_format { COPY_INDEX8, COPY_BGRX, COPY_WINDOW_RGBA };
static enum copy_format copy_format(const paint_target *target)
{
    if (!target->bitmap) return COPY_WINDOW_RGBA;
    return target->dib.bit_count==8 ? COPY_INDEX8 : COPY_BGRX;
}
static BOOL copy_same_palette(const RGBQUAD *a,const RGBQUAD *b)
{
    if (a==b) return TRUE;
    for (int i=0;i<256;i++)
        if (a[i].rgbRed!=b[i].rgbRed || a[i].rgbGreen!=b[i].rgbGreen || a[i].rgbBlue!=b[i].rgbBlue)
            return FALSE;
    return TRUE;
}
static DWORD copy_rgb_to_target(COLORREF color,enum copy_format format,const dib_info *dib)
{
    switch (format) {
    case COPY_INDEX8: return colorref_to_pixel_colortable(dib,color);
    case COPY_BGRX: return colorref_to_pixel_888(dib,color);
    default: return color|0xff000000u;
    }
}
static RECT copy_visible_rect(const RECT *limit,int x,int y,int width,int height)
{
    return (RECT){max(limit->left,x),max(limit->top,y),
                  min(limit->right,(INT64)x+width),min(limit->bottom,(INT64)y+height)};
}
static BYTE *copy_scanline(const dib_info *dib,int y)
{
    return (BYTE *)dib->bits.ptr+(INT64)y*dib->stride;
}

#include "gdi-compact-alpha.h"

/* A ROP3 uses the low truth-table nibble where the pattern bit is 0,
 * and the high nibble where it is 1. Within either nibble the bit index
 * is 2*source+destination. Express it
 * as (destination & and(source)) ^ xor(source), as Wine's DIB driver
 * does for two-operand ops, and compute masks once per transfer. */
typedef struct {
    DWORD and0,and1,xor0,xor1;
} copy_rop;
static copy_rop copy_rop_masks(unsigned table)
{
    unsigned difference=(table>>1)^table;
    return (copy_rop){0u-(difference&1),0u-((difference>>2)&1),
                     0u-(table&1),0u-((table>>2)&1)};
}
static DWORD apply_copy_rop(copy_rop mask,DWORD src,DWORD dst)
{
    return (dst & ((~src & mask.and0) | (src & mask.and1))) ^
           ((~src & mask.xor0) | (src & mask.xor1));
}

static BOOL pixel_in_device(DC *dc,int x,int y)
{
    const RECT *r=&dc->device_rect;
    return x>=r->left && x<r->right && y>=r->top && y<r->bottom;
}
static COLORREF target_pixel_color(const paint_target *target,DWORD value)
{
    if (!target->bitmap) return value&0x00ffffffu;
    if (target->dib.bit_count==32) return RGB(value>>16,value>>8,value);
    const RGBQUAD *color=&target->dib.color_table[value];
    return RGB(color->rgbRed,color->rgbGreen,color->rgbBlue);
}
static DWORD read_device_pixel(const paint_target *target,int x,int y)
{
    const BYTE *row=copy_scanline(&target->dib,y);
    return target->dib.bit_count==8 ? row[x] : ((const DWORD *)row)[x];
}
#include "gdi-layered-window.h"
COLORREF WINAPI GetPixel(HDC hdc,int x,int y)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    paint_target target;
    COLORREF result=CLR_INVALID;
    /* Wine dibdrv_GetPixel checks the device bounds, not the app clip. */
    POINT point;
    if (map_point(dc,(POINT){x,y},&point,FALSE) && pixel_in_device(dc,point.x,point.y) &&
        get_paint_target(dc,&target)) {
        result=target_pixel_color(&target,read_device_pixel(&target,point.x,point.y));
        release_paint_target(&target);
    }
    release_dc_ptr(dc);
    return result;
}
INT WINAPI GetROP2(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT mode=dc->attr->rop_mode;
    release_dc_ptr(dc);
    return mode;
}
INT WINAPI SetROP2(HDC hdc,INT mode)
{
    if (mode<R2_BLACK || mode>R2_WHITE) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT previous=dc->attr->rop_mode;
    dc->attr->rop_mode=mode;
    release_dc_ptr(dc);
    return previous;
}
COLORREF WINAPI GetNearestColor(HDC hdc,COLORREF color)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF result=CLR_INVALID;
    paint_target target;
    if (get_paint_target(dc,&target)) {
        DWORD pixel;
        if (resolve_paint_color(&target,color,&pixel))
            result=target_pixel_color(&target,pixel);
        release_paint_target(&target);
    }
    release_dc_ptr(dc);
    return result;
}
COLORREF WINAPI SetPixel(HDC hdc,int x,int y,COLORREF color)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF result=CLR_INVALID;
    paint_target target;
    POINT point;
    if (map_point(dc,(POINT){x,y},&point,FALSE) && get_paint_target(dc,&target)) {
        x=point.x;
        y=point.y;
        DWORD pixel;
        if (resolve_paint_color(&target,color,&pixel)) {
            /* Wine returns the mapped pen color before its ROP2, even if
             * clipping prevents any write to the underlying surface. */
            result=target_pixel_color(&target,pixel);
            if (dc->attr->rop_mode!=R2_NOP && pixel_in_device(dc,x,y) &&
                (!dc->hClipRgn || NtGdiPtInRegion(dc->hClipRgn,x,y))) {
                BYTE *row=copy_scanline(&target.dib,y);
                DWORD previous=read_device_pixel(&target,x,y);
                pixel=apply_copy_rop(copy_rop_masks(dc->attr->rop_mode-1),pixel,previous);
                if (target.dib.bit_count==8) row[x]=pixel;
                else ((DWORD *)row)[x]=target.bitmap ? pixel : pixel|0xff000000u;
            }
        }
        release_paint_target(&target);
    }
    release_dc_ptr(dc);
    return result;
}
BOOL WINAPI SetPixelV(HDC hdc,int x,int y,COLORREF color)
{
    return SetPixel(hdc,x,y,color)!=CLR_INVALID;
}

static BOOL outline_bounds(const struct outline_path *path,const RECT *device,RECT *bounds)
{
    if (!path->count) return FALSE;
    double min_x=path->lines[0].from.x,max_x=min_x;
    double min_y=path->lines[0].from.y,max_y=min_y;
    for (SIZE_T i=0;i<path->count;i++) {
        const struct outline_edge *line=path->lines+i;
        min_x=min(min_x,min(line->from.x,line->to.x));
        max_x=max(max_x,max(line->from.x,line->to.x));
        min_y=min(min_y,min(line->from.y,line->to.y));
        max_y=max(max_y,max(line->from.y,line->to.y));
    }
    min_x=max(min_x,device->left);max_x=min(max_x,device->right);
    min_y=max(min_y,device->top);max_y=min(max_y,device->bottom);
    if (min_x>=max_x || min_y>=max_y) return FALSE;
    LONG x0=(LONG)min_x,y0=(LONG)min_y,x1=(LONG)max_x,y1=(LONG)max_y;
    *bounds=(RECT){x0-(x0>min_x),y0-(y0>min_y),x1+(x1<max_x),y1+(y1<max_y)};
    return TRUE;
}

static BOOL outline_ink(const struct outline_path *path,double x,double y)
{
    int winding=0;
    for (SIZE_T i=0;i<path->count;i++) {
        const struct outline_edge *line=path->lines+i;
        BOOL down=line->from.y<=y && line->to.y>y;
        BOOL up=line->to.y<=y && line->from.y>y;
        if (down || up) {
            double cross=line->from.x+(y-line->from.y)*(line->to.x-line->from.x)/
                                      (line->to.y-line->from.y);
            if (cross>x) winding+=down ? 1 : -1;
        }
    }
    return winding!=0;
}

static DWORD blend_text_pixel(DWORD base,DWORD color,UINT coverage,BOOL display)
{
    DWORD result=display ? 0xff000000 : 0;
    for (UINT offset=0;offset<24;offset+=8) {
        UINT dst=(base>>offset)&255, src=(color>>offset)&255;
        result|=((dst*(4-coverage)+src*coverage+2)/4)<<offset;
    }
    return result;
}

static void paint_outline(const struct outline_path *path,const paint_target *target,
                          const WINEREGION *clip,const RECT *device,DWORD color,BOOL antialias)
{
    RECT bounds,piece;
    if (!outline_bounds(path,device,&bounds)) return;
    UINT next=0;
    while (next_clip_rect(clip,&next,&bounds,&piece)) {
        for (INT y=piece.top;y<piece.bottom;y++) {
            DWORD *row=(DWORD *)copy_scanline(&target->dib,y);
            for (INT x=piece.left;x<piece.right;x++) {
                UINT coverage=0;
                if (antialias) {
                    coverage+=outline_ink(path,x+0.25,y+0.25);
                    coverage+=outline_ink(path,x+0.75,y+0.25);
                    coverage+=outline_ink(path,x+0.25,y+0.75);
                    coverage+=outline_ink(path,x+0.75,y+0.75);
                } else if (outline_ink(path,x+0.5,y+0.5)) coverage=4;
                if (coverage) row[x]=blend_text_pixel(row[x],color,coverage,!target->bitmap);
            }
        }
    }
}

static void paint_text_background(const paint_target *target,const WINEREGION *clip,
                                  const RECT *rect,DWORD color)
{
    RECT piece;
    UINT next=0;
    if (!clip_rect_empty(rect))
        while (next_clip_rect(clip,&next,rect,&piece))
            paint_target_rect(target,&piece,0,color);
}

struct placed_glyph { struct outline_path path; POINT offset; UINT glyph; BOOL linked; };
static BOOL text_out(HDC hdc,int x,int y,UINT flags,const RECT *rect,const WCHAR *text,UINT count,
                     const INT *dx)
{
    SIZE_T stride=(flags&ETO_PDY) ? 2 : 1;
    if (count>INT_MAX || (count && !text) ||
        (SIZE_T)count>(~(ULONG_PTR)0-(ULONG_PTR)text)/sizeof(*text) ||
        (SIZE_T)count>~(SIZE_T)0/sizeof(struct placed_glyph) ||
        (dx && count>(~(ULONG_PTR)0-(ULONG_PTR)dx)/(stride*sizeof(*dx)))) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL explicit_fill=rect && (flags&ETO_OPAQUE);
    BOOL explicit_clip=rect && (flags&ETO_CLIPPED);
    if (!count && !explicit_fill) { release_dc_ptr(dc); return TRUE; }

    browser_device *device=(browser_device *)dc->physDev;
    if (dc->physDev==&dc->nulldrv ||
        (count && (!device->selected_face || dc->attr->map_mode!=MM_TEXT ||
                   (dc->attr->text_align&~(TA_CENTER|TA_BASELINE|TA_UPDATECP|TA_RTLREADING)) ||
                   device->selected_metrics.tmUnderlined || device->selected_metrics.tmStruckOut ||
                   device->selected_quality>CLEARTYPE_NATURAL_QUALITY))) {
        release_dc_ptr(dc);
        return FALSE;
    }
    DWORD align=dc->attr->text_align;
    POINT pos=dc->attr->cur_pos;
    const TEXTMETRICW *metrics=&device->selected_metrics;
    const struct gdi_face_design *face=count ? &device->selected_face->face : NULL;
    struct placed_glyph *run=count ? calloc(count,sizeof(*run)) : NULL;
    if (count && !run) { release_dc_ptr(dc); return FALSE; }
    BOOL ok=FALSE;
    struct linked_text_face link={0};
    INT glyph_count=0;
    INT64 width=0,rise=0;
    /* Wine NtGdiExtTextOutW consumes (dx,dy) per input unit, with a
     * positive dy moving up. Snapshot all advances before drawing, since
     * callers can put both the indices and spacing in the selected DIB. */
    for (INT i=0;i<(INT)count;i++) {
        INT first=i;
        UINT glyph;
        BOOL linked=FALSE;
        if (flags&ETO_GLYPH_INDEX) {
            glyph=text[i];
            if (glyph>=face->glyph_count) goto done;
        } else if (!(glyph=text_glyph(device,&link,text,count,&i,&linked))) goto done;
        run[glyph_count].linked=linked;
        run[glyph_count].glyph=glyph;
        run[glyph_count++].offset=(POINT){(LONG)width,(LONG)-rise};
        if (!dx) width+=text_advance(device,&link,linked,glyph);
        else for (SIZE_T j=first;j<=(UINT)i;j++) {
            width+=dx[j*stride];
            if (stride==2) rise+=dx[j*stride+1];
        }
        if (width<INT_MIN || width>INT_MAX || -rise<INT_MIN || -rise>INT_MAX) goto done;
    }
    if (count && align) {
        if (align&TA_UPDATECP) { x=pos.x; y=pos.y; }
        switch (align&TA_CENTER) {
        case TA_LEFT: pos.x=(LONG)(x+width); pos.y=(LONG)(y-rise); break;
        case TA_CENTER: x=(LONG)(x-width/2); y=(LONG)(y+rise/2); break;
        case TA_RIGHT: pos.x=x=(LONG)(x-width); pos.y=y=(LONG)(y+rise); break;
        }
        switch (align&TA_BASELINE) {
        case TA_BASELINE: y=(LONG)((UINT)y-metrics->tmAscent); break;
        case TA_BOTTOM: y=(LONG)((UINT)y-metrics->tmHeight); break;
        }
    }
    POINT origin={0};
    RECT effect={0};
    if (explicit_fill || explicit_clip) effect=*rect;
    if ((count && !map_point(dc,(POINT){x,y},&origin,FALSE)) ||
        ((explicit_fill || explicit_clip) && !map_rectangle(dc,&effect,FALSE))) goto done;
    for (INT i=0;i<glyph_count;i++) {
        if (!sfnt_glyph_outline(run[i].linked ? &link.resource->face : face,
                                run[i].glyph,run[i].linked ? link.scale : device->selected_scale,
                                (double)origin.x+run[i].offset.x,
                                (double)origin.y+metrics->tmAscent+run[i].offset.y,
                                &run[i].path)) goto done;
    }
    paint_target target;
    if (!get_paint_target(dc,&target)) goto done;
    HGDIOBJ clip_handle=dc->hClipRgn;
    WINEREGION *clip=clip_handle ? GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION) : NULL;
    DWORD color,background=0;
    /* Wine fills the explicit rectangle regardless of background mode.
     * With both ETO flags that fill covers the whole allowed text area. */
    BOOL cell_fill=count && dc->attr->background_mode==OPAQUE && !(explicit_fill && explicit_clip);
    if ((!target.bitmap || target.dib.bit_count==32) && (!clip_handle || clip) &&
        (!count || resolve_paint_color(&target,dc->attr->text_color,&color)) &&
        (!(explicit_fill || cell_fill) || resolve_paint_color(&target,dc->attr->background_color,&background))) {
        RECT limit=dc->device_rect,bounds;
        if (explicit_fill && intersect_rect(&bounds,&limit,&effect))
            paint_text_background(&target,clip,&bounds,background);
        if (!explicit_clip || intersect_rect(&limit,&limit,&effect)) {
            if (cell_fill) {
                INT64 right=min((INT64)limit.right,(INT64)origin.x+width);
                INT64 bottom=min((INT64)limit.bottom,(INT64)origin.y+metrics->tmHeight);
                RECT cell={max(limit.left,origin.x),max(limit.top,origin.y),(LONG)right,(LONG)bottom};
                paint_text_background(&target,clip,&cell,background);
            }
            for (INT i=0;i<glyph_count;i++)
                paint_outline(&run[i].path,&target,clip,&limit,color,device->selected_quality!=NONANTIALIASED_QUALITY);
        }
        if (count && (align&TA_UPDATECP)) dc->attr->cur_pos=pos;
        ok=TRUE;
    }
    if (clip) GDI_ReleaseObj(clip_handle);
    release_paint_target(&target);
done:
    release_gdi_face(link.resource);
    for (INT i=0;i<glyph_count;i++) if (run[i].path.lines) free(run[i].path.lines);
    if (run) free(run);
    release_dc_ptr(dc);
    return ok;
}

BOOL WINAPI TextOutW(HDC hdc,int x,int y,const WCHAR *text,int count)
{
    return count>=0 && text_out(hdc,x,y,0,NULL,text,(UINT)count,NULL);
}

BOOL WINAPI ExtTextOutW(HDC hdc,int x,int y,UINT flags,const RECT *rect,const WCHAR *text,
                       UINT count,const INT *dx)
{
    if (flags&~(ETO_CLIPPED|ETO_OPAQUE|ETO_GLYPH_INDEX|ETO_PDY|ETO_IGNORELANGUAGE)) return FALSE;
    return text_out(hdc,x,y,flags,rect,text,count,dx);
}

BOOL WINAPI GetCurrentPositionEx(HDC hdc,POINT *position)
{
    if (!position) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    *position=dc->attr->cur_pos;
    release_dc_ptr(dc);
    return TRUE;
}
BOOL WINAPI MoveToEx(HDC hdc,int x,int y,POINT *previous)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (dc->path_open) {
        POINT device;
        if (!map_point(dc,(POINT){x,y},&device,FALSE)) { release_dc_ptr(dc); return FALSE; }
        dc->path->pos=device;
        dc->path->newStroke=TRUE;
    }
    if (previous) *previous=dc->attr->cur_pos;
    dc->attr->cur_pos=(POINT){x,y};
    release_dc_ptr(dc);
    return TRUE;
}
/* Wine dibdrv's cosmetic-line octants and tie bias. Clip the major-axis
 * step, not the geometric endpoints, to preserve the unclipped raster phase.
 * Products are kept unsigned: k < major <= UINT_MAX and minor <= major. */
static int cosmetic_octant(INT64 dx,INT64 dy)
{
    if (dy>0) {
        if (dx>0) return dx>dy ? 1 : 2;
        return -dx>dy ? 4 : 3;
    }
    if (dx<0) return -dx>-dy ? 5 : 6;
    return dx>-dy ? 8 : 7;
}
static void stroke_cosmetic_line(DC *dc,const paint_target *target,const WINEREGION *clip,
                                 copy_rop mode,POINT start,POINT end,DWORD pen,BOOL *alternate)
{
    INT64 dx=(INT64)end.x-start.x, dy=(INT64)end.y-start.y;
    UINT64 ax=dx<0 ? -dx : dx, ay=dy<0 ? -dy : dy;
    if (!ax && !ay) return;
    BOOL x_major=ax>ay;
    UINT64 major=x_major ? ax : ay, minor=x_major ? ay : ax;
    const BOOL gap=alternate && *alternate;
    if (alternate && (major&1)) *alternate=!*alternate;
    int mx=x_major ? start.x : start.y;
    int my=x_major ? start.y : start.x;
    int sx=(x_major ? dx : dy)<0 ? -1 : 1;
    int sy=(x_major ? dy : dx)<0 ? -1 : 1;
    int lo=x_major ? dc->device_rect.left : dc->device_rect.top;
    int hi=x_major ? dc->device_rect.right : dc->device_rect.bottom;
    INT64 first=sx>0 ? (INT64)lo-mx : (INT64)mx-hi+1;
    INT64 limit=sx>0 ? (INT64)hi-mx : (INT64)mx-lo+1;
    first=max(0,first);
    limit=min((INT64)major,limit); /* The requested endpoint is never drawn. */
    if (first>=limit) return;

    unsigned octant=1u<<(cosmetic_octant(dx,dy)-1);
    unsigned bias=!!(octant&0xb4);
    UINT64 phase=(major-1+bias)/2;
    for (INT64 k=first;k<limit;k++) {
        if (alternate && ((k&1)!=gap)) continue;
        INT64 displacement=((UINT64)k*minor+phase)/major;
        int along=(INT64)mx+sx*k, across=(INT64)my+sy*displacement;
        int x=x_major ? along : across, y=x_major ? across : along;
        if (!pixel_in_device(dc,x,y)) continue;
        if (clip) {
            BOOL hit;
            region_find_pt(clip,x,y,&hit);
            if (!hit) continue;
        }
        BYTE *row=copy_scanline(&target->dib,y);
        DWORD value=apply_copy_rop(mode,pen,read_device_pixel(target,x,y));
        if (target->dib.bit_count==8) row[x]=value;
        else ((DWORD *)row)[x]=target->bitmap ? value : value|0xff000000u;
    }
}

/* Match Wine's cosmetic pen_lines: each segment includes its initial point
 * and excludes its end. Disconnected polylines never bridge groups. Hold the
 * same clip, pen and bitmap realization for the entire call. */
enum stroke_flags { STROKE_FROM_POSITION=1, STROKE_DEVICE_POINTS=2, STROKE_CLOSED=4 };

static BOOL stroke_paths(HDC hdc,const POINT *points,const DWORD *counts,DWORD groups,UINT flags)
{
    BOOL from_position=flags&STROKE_FROM_POSITION,device_points=flags&STROKE_DEVICE_POINTS;
    if (!points || !counts || !groups) return FALSE;
    DWORD total=0;
    for (DWORD i=0;i<groups;i++) {
        if (counts[i]<(from_position ? 1u : 2u) || counts[i]>INT_MAX-total) return FALSE;
        total+=counts[i];
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (dc->path_open) {
        BOOL saved=TRUE;
        for (DWORD i=0;i<groups && saved;i++) {
            saved=record_path(dc,points,counts[i],PT_LINETO,from_position);
            if (saved && (flags&STROKE_CLOSED)) close_figure(dc->path);
            points+=counts[i];
        }
        release_dc_ptr(dc);
        return saved;
    }
    BOOL ok=FALSE;
    struct cosmetic_pen *pen=GDI_GetObjPtr(dc->hPen,NTGDI_OBJ_PEN);
    if (pen) {
        paint_target target;
        if (pen->invisible || dc->attr->rop_mode==R2_NOP) ok=TRUE;
        else if (get_paint_target(dc,&target)) {
            DWORD pixel;
            HRGN handle=dc->hClipRgn;
            WINEREGION *clip=handle ? GDI_GetObjPtr(handle,NTGDI_OBJ_REGION) : NULL;
            COLORREF color=dc->hPen==dc_pen ? dc->attr->pen_color : pen->color;
            ok=(!handle || clip) && resolve_paint_color(&target,color,&pixel);
            BOOL mapped=!device_points && !identity_mapping(dc);
            POINT ignored;
            if (ok && mapped) {
                if (from_position) ok=map_point(dc,dc->attr->cur_pos,&ignored,FALSE);
                for (DWORD i=0;i<total && ok;i++) ok=map_point(dc,points[i],&ignored,FALSE);
            }
            if (ok) {
                copy_rop mode=copy_rop_masks(dc->attr->rop_mode-1);
                const POINT *group=points;
                for (DWORD i=0;i<groups;i++) {
                    POINT previous=from_position ? dc->attr->cur_pos : group[0];
                    BOOL gap=FALSE;
                    if (mapped) map_point(dc,previous,&previous,FALSE);
                    DWORD end=counts[i]+!!(flags&STROKE_CLOSED);
                    for (DWORD j=from_position ? 0 : 1;j<end;j++) {
                        POINT endpoint=group[j==counts[i] ? 0 : j];
                        if (mapped) map_point(dc,endpoint,&endpoint,FALSE);
                        stroke_cosmetic_line(dc,&target,clip,mode,previous,endpoint,pixel,pen->alternate ? &gap : NULL);
                        previous=endpoint;
                    }
                    group+=counts[i];
                }
            }
            if (clip) GDI_ReleaseObj(handle);
            release_paint_target(&target);
        }
        GDI_ReleaseObj(dc->hPen);
    }
    if (ok && from_position) dc->attr->cur_pos=points[total-1];
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI LineTo(HDC hdc,int x,int y)
{
    const POINT end={x,y};
    const DWORD count=1;
    return stroke_paths(hdc,&end,&count,1,STROKE_FROM_POSITION);
}
BOOL WINAPI Polyline(HDC hdc,const POINT *points,int count)
{
    if (count<2) return FALSE;
    const DWORD n=count;
    return stroke_paths(hdc,points,&n,1,0);
}
static int bounded_face_length(const char *s,int n)
{
    int i=0;
    while (i<n && s[i]) ++i;
    return i;
}
static UINT font_text_codepage(HDC hdc,const char *str,INT count)
{
    TEXTMETRICW metrics;
    CHARSETINFO info;
    if (GetTextMetricsW(hdc,&metrics) &&
        TranslateCharsetInfo((DWORD *)(UINT_PTR)metrics.tmCharSet,&info,TCI_SRCCHARSET)) {
        /* Korean and Western fonts share the ASCII range. The Western
         * table is available even in guests without the Korean NLS file. */
        if (info.ciACP==949 && str && count>0) {
            INT i=0;
            while (i<count && (BYTE)str[i]<128) ++i;
            if (i==count) return 1252;
        }
        return info.ciACP;
    }
    return CP_ACP;
}
static unsigned bezier_abs(int x) { return x<0 ? -(unsigned)x : (unsigned)x; }
#define abs bezier_abs
#include "wine-gdi-shapes.inc"
#undef abs

BOOL WINAPI GetTextExtentPoint32A(HDC hdc,const char *str,INT count,SIZE *size)
{
    INT length;
    WCHAR *wide=text_mbtowc(hdc,str,count,&length,NULL);
    if (!wide) return FALSE;
    BOOL ok=GetTextExtentPoint32W(hdc,wide,length,size);
    HeapFree(GetProcessHeap(),0,wide);
    return ok;
}

BOOL WINAPI ExtTextOutA(HDC hdc,INT x,INT y,UINT flags,const RECT *rect,
                       const char *str,UINT count,const INT *dx)
{
    /* The wide rasterizer has no per-glyph displacement path yet. */
    if (count>INT_MAX || (count && dx) || (flags&ETO_GLYPH_INDEX)) return FALSE;
    INT length;
    WCHAR *wide=text_mbtowc(hdc,str,count,&length,NULL);
    if (!wide) return FALSE;
    BOOL ok=ExtTextOutW(hdc,x,y,flags,rect,wide,length,NULL);
    HeapFree(GetProcessHeap(),0,wide);
    return ok;
}

static BOOL bezier_to(HDC hdc,const POINT *points,DWORD count,BOOL from_position)
{
    if (!points || count>INT_MAX/256 || count<(from_position?3:4) || (count-!from_position)%3) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (dc->path_open) {
        BOOL ok=record_path(dc,points,count,PT_BEZIERTO,from_position);
        release_dc_ptr(dc);
        return ok;
    }
    POINT current=dc->attr->cur_pos;
    release_dc_ptr(dc);
    POINT *curve=NULL;
    if (from_position) {
        if (!(curve=malloc((count+1)*sizeof(POINT)))) return FALSE;
        curve[0]=current;
        region_memcpy(curve+1,points,count*sizeof(POINT));
        points=curve;
        count++;
    }
    INT n=0;
    POINT *lines=GDI_Bezier(points,count,&n);
    if (curve) free(curve);
    if (!lines) return FALSE;
    BOOL ok=from_position ? PolylineTo(hdc,lines+1,n-1) : Polyline(hdc,lines,n);
    free(lines);
    return ok;
}
BOOL WINAPI PolyBezier(HDC hdc,const POINT *points,DWORD count)
{
    return bezier_to(hdc,points,count,FALSE);
}
BOOL WINAPI PolyBezierTo(HDC hdc,const POINT *points,DWORD count)
{
    return bezier_to(hdc,points,count,TRUE);
}
BOOL WINAPI PolylineTo(HDC hdc,const POINT *points,DWORD count)
{
    return stroke_paths(hdc,points,&count,1,STROKE_FROM_POSITION);
}
BOOL WINAPI PolyPolyline(HDC hdc,const POINT *points,const DWORD *counts,DWORD groups)
{
    return stroke_paths(hdc,points,counts,groups,0);
}

static BOOL render_path(HDC hdc,BOOL stroke,BOOL fill)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    LONG epoch=dc_cancel_epoch(dc);
    struct gdi_path *path=flatten_dc_path(dc);
    if (!path) { release_dc_ptr(dc); return FALSE; }
    discard_path(dc);
    BOOL ok=epoch==dc_cancel_epoch(dc);
    if (ok && fill && path->count) {
        HRGN region=path_to_region(path,dc->attr->poly_fill_mode);
        ok=region && paint_device_region(dc,region,dc->hBrush,FALSE,dc->attr->rop_mode);
        if (region) NtGdiDeleteObjectApp(region);
    }
    /* The points were mapped when the caller recorded them. A subsequent
     * change in mapping or viewport must not transform them a second time. */
    if (stroke && ok && path->count) {
        for (INT start=0;ok && start<path->count;) {
            if (epoch!=dc_cancel_epoch(dc)) { ok=FALSE; break; }
            INT end=start+1;
            while (end<path->count && path->flags[end]!=PT_MOVETO) ++end;
            DWORD count=end-start;
            UINT flags=STROKE_DEVICE_POINTS;
            if (path->flags[end-1]&PT_CLOSEFIGURE) flags|=STROKE_CLOSED;
            if (count>1) ok=stroke_paths(hdc,path->points+start,&count,1,flags);
            start=end;
        }
    }
    free_gdi_path(path);
    if (epoch!=dc_cancel_epoch(dc)) {
        RtlSetLastWin32Error(ERROR_CANCELLED);
        ok=FALSE;
    }
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI FillPath(HDC hdc) { return render_path(hdc,FALSE,TRUE); }
BOOL WINAPI StrokePath(HDC hdc) { return render_path(hdc,TRUE,FALSE); }
BOOL WINAPI StrokeAndFillPath(HDC hdc) { return render_path(hdc,TRUE,TRUE); }
#include "gdi-widen-path.h"

/* Adapt Wine dibdrv_Rectangle for the compact MM_TEXT cosmetic surface.
 * The right/bottom edge is exclusive; the fill and outline never overlap. */
BOOL WINAPI Rectangle(HDC hdc,int left,int top,int right,int bottom)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (dc->path_open) {
        BOOL ok=pathdrv_Rectangle(dc,left,top,right,bottom);
        release_dc_ptr(dc);
        return ok;
    }
    RECT box={left,top,right,bottom};
    BOOL ok=map_rectangle(dc,&box,FALSE);
    if (!ok || clip_rect_empty(&box) || dc->attr->rop_mode==R2_NOP) goto done;
    ok=FALSE;
    struct cosmetic_pen *pen=GDI_GetObjPtr(dc->hPen,NTGDI_OBJ_PEN);
    if (!pen) goto done;
    paint_target target;
    if (get_paint_target(dc,&target)) {
        HRGN handle=dc->hClipRgn;
        WINEREGION *clip=handle ? GDI_GetObjPtr(handle,NTGDI_OBJ_REGION) : NULL;
        DWORD outline;
        raster_brush brush;
        COLORREF color=dc->hPen==dc_pen ? dc->attr->pen_color : pen->color;
        ok=(!handle || clip) && (pen->invisible || resolve_paint_color(&target,color,&outline)) &&
            prepare_brush(&target,dc->hBrush,dc,&brush);
        if (ok) {
            box.right--;
            box.bottom--;
            int rop=dc->attr->rop_mode;
            if (!pen->invisible) {
                POINT corners[]={
                    {box.right,box.top},{box.left,box.top},
                    {box.left,box.bottom},{box.right,box.bottom},
                };
                copy_rop mode=copy_rop_masks(rop-1);
                BOOL gap=FALSE;
                for (unsigned i=0;i<4;i++)
                    stroke_cosmetic_line(dc,&target,clip,mode,corners[i],corners[(i+1)%4],outline,
                                         pen->alternate ? &gap : NULL);
                box.left++;
                box.top++;
            }
            RECT bounds,piece;
            if (intersect_rect(&bounds,&box,&dc->device_rect)) {
                unsigned i=0;
                while (next_clip_rect(clip,&i,&bounds,&piece))
                    paint_brush_rect(&target,&piece,&brush,rop);
            }
            if (brush.handle) GDI_ReleaseObj(brush.handle);
        }
        if (clip) GDI_ReleaseObj(handle);
        release_paint_target(&target);
    }
    GDI_ReleaseObj(dc->hPen);
done:
    release_dc_ptr(dc);
    return ok;
}

#include "gdi-shapes.h"

typedef struct {
    int x,y,w,h;
    BOOL reverse_x,reverse_y;
} blit_span;

static BOOL map_blit_span(DC *dc,int x,int y,int w,int h,blit_span *span)
{
    if (identity_mapping(dc) && w>0 && h>0) {
        *span=(blit_span){.x=x,.y=y,.w=w,.h=h};
        return TRUE;
    }
    INT64 x2=(INT64)x+w, y2=(INT64)y+h;
    if (x2<INT_MIN || x2>INT_MAX || y2<INT_MIN || y2>INT_MAX) return FALSE;
    POINT start,end;
    if (!map_point(dc,(POINT){x,y},&start,FALSE) ||
        !map_point(dc,(POINT){(int)x2,(int)y2},&end,FALSE)) return FALSE;
    INT64 width=(INT64)end.x-start.x, height=(INT64)end.y-start.y;
    if (width > INT_MAX || width < -INT_MAX || height > INT_MAX || height < -INT_MAX)
        return FALSE;
    /* Wine's get_bounding_rect: include the starting pixel, exclude the
     * ending one even when the logical axis points backwards. */
    *span=(blit_span){
        .x=width<0 ? end.x+1 : start.x, .y=height<0 ? end.y+1 : start.y,
        .w=width<0 ? -width : width, .h=height<0 ? -height : height,
        .reverse_x=width<0, .reverse_y=height<0,
    };
    return TRUE;
}
INT WINAPI GetStretchBltMode(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT mode=dc->attr->stretch_blt_mode;
    release_dc_ptr(dc);
    return mode;
}
INT WINAPI SetStretchBltMode(HDC hdc,INT mode)
{
    if (mode<BLACKONWHITE || mode>HALFTONE) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT previous=dc->attr->stretch_blt_mode;
    dc->attr->stretch_blt_mode=mode;
    release_dc_ptr(dc);
    return previous;
}
static INT64 blit_sample(int pixel,int origin,int length,BOOL reverse,
                         int src_origin,int src_length,BOOL src_reverse,BOOL wine,BOOL horizontal)
{
    INT64 step=(INT64)pixel-origin;
    if (reverse) step=length-1-step;
    INT64 index;
    if (!wine) index=step*src_length/length;
    else {
        INT64 denominator=2*(INT64)length;
        if (src_length<=length) {
            /* Wine stretch_row's 3*src-2*dst initial error. Ties stay
             * with the sample nearer the start, even on reflected axes. */
            index=((2*step+1)*src_length-1)/denominator;
        } else if (horizontal) {
            /* DELETESCANS: shrink_row writes every source column into
             * its group, leaving the last column of that group. */
            index=min(src_length-1,(2*(step+1)*src_length-length)/denominator);
        } else {
            /* stretch_bitmapinfo's vertical shrink skips merged rows
             * in DELETESCANS, leaving the first row of each group. */
            index=(2*step*src_length+length)/denominator;
        }
    }
    return src_origin+(src_reverse ? src_length-1-index : index);
}

static BOOL clip_matching_blit_spans(RECT *dst,RECT *src,const blit_span *d,const blit_span *s)
{
    /* Pinned Wine intersect_vis_rectangles, matching signed extents:
     * translate the visible source into destination space, intersect,
     * then translate the same pixels back without changing the sample origin. */
    INT64 dx=(INT64)d->x-s->x, dy=(INT64)d->y-s->y;
    INT64 left=max(dst->left,(INT64)src->left+dx);
    INT64 right=min(dst->right,(INT64)src->right+dx);
    INT64 top=max(dst->top,(INT64)src->top+dy);
    INT64 bottom=min(dst->bottom,(INT64)src->bottom+dy);
    if (left>=right || top>=bottom) return FALSE;
    *dst=(RECT){left,top,right,bottom};
    *src=(RECT){left-dx,top-dy,right-dx,bottom-dy};
    return TRUE;
}

/* Compact screen/DIB raster path through Wine's
 * NtGdiStretchBlt and DIB driver. The source DC's app clip is not a paint
 * mask. Use a stable copy of the sampled source area for aliased transfers,
 * including stretched copies and clips split into disjoint rectangles. */
#include "../../process/raster.h"
static BOOL copy_dib(DC *dst,const RECT *source_bounds,const paint_target *target,const dib_info *source,
                     enum copy_format src_format,const blit_span *d,const blit_span *s,BOOL mapped,unsigned opcode,
                     const raster_brush *brush)
{
    int x=d->x,y=d->y,w=d->w,h=d->h,sx=s->x,sy=s->y,sw=s->w,sh=s->h;
    BOOL source_copy=opcode==0xcc;
    BOOL forwards=!d->reverse_x && !d->reverse_y && !s->reverse_x && !s->reverse_y;
    int mode=dst->attr->stretch_blt_mode;
    BOOL scaled=w!=sw || h!=sh, shrinking=w<sw || h<sh;
    BOOL wine_samples=mapped || (scaled && mode==COLORONCOLOR);
    BOOL trivial_samples=!wine_samples || !scaled;
    copy_rop low=copy_rop_masks(opcode&15), high=copy_rop_masks(opcode>>4);
    RECT dst_area=copy_visible_rect(&dst->device_rect,x,y,w,h);
    RECT src_area=copy_visible_rect(source_bounds,sx,sy,sw,sh);
    if (clip_rect_empty(&dst_area) || clip_rect_empty(&src_area)) return TRUE;
    /* Only COLORONCOLOR has verified scan deletion. The previous
     * identity BLACKONWHITE path is unchanged; don't substitute that
     * old sampler for mapped aggregation or a newly selectable mode. */
    if ((scaled && mode==HALFTONE) ||
        (shrinking && mode!=COLORONCOLOR && (mapped || mode!=BLACKONWHITE))) return FALSE;
    if (wine_samples) {
        BOOL partial=src_area.left!=sx || src_area.top!=sy ||
            src_area.right!=(INT64)sx+sw || src_area.bottom!=(INT64)sy+sh;
        BOOL matching=!scaled && d->reverse_x==s->reverse_x && d->reverse_y==s->reverse_y;
        if (matching) {
            if (!clip_matching_blit_spans(&dst_area,&src_area,d,s)) return TRUE;
        } else if (partial) {
            /* Wine's stretch branch has extra clipping and origin rules,
             * notably when a partially present source actually flips. */
            return FALSE;
        }
    }
    HRGN clip_handle=dst->hClipRgn;
    WINEREGION *clip=clip_handle ? GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION) : NULL;
    if (clip_handle && !clip) return FALSE;

    enum copy_format dst_format=copy_format(target);
    /* A foreign common DC has a write-only, initially empty backing.
     * Preserve DIB alpha for the compositor to resolve against the owner's
     * DWM settings. Ordinary display DCs still receive opaque GDI paint. */
    const browser_device *device=(const browser_device *)dst->physDev;
    BOOL glass=source_copy && src_format==COPY_BGRX && dst_format==COPY_WINDOW_RGBA && target->glass_child;
    BOOL overlay=source_copy && src_format==COPY_BGRX && dst_format==COPY_WINDOW_RGBA &&
        device->borrowed_window_dc && !device->window_backing;
    BOOL raw=src_format==dst_format &&
             (src_format!=COPY_INDEX8 || copy_same_palette(source->color_table,target->dib.color_table));
    int src_bytes=src_format==COPY_INDEX8 ? 1 : 4;
    int dst_bytes=dst_format==COPY_INDEX8 ? 1 : 4;
    dib_info samples=*source;
    BYTE *snapshot=NULL;
    int origin_x=0, origin_y=0;
    RECT overlap;
    BOOL ok=FALSE;
    if (source->bits.ptr==target->dib.bits.ptr &&
        intersect_rect(&overlap,&src_area,&dst_area) && (!clip || clip->numRects)) {
        SIZE_T row_bytes=(SIZE_T)(src_area.right-src_area.left)*src_bytes;
        snapshot=malloc(row_bytes*(src_area.bottom-src_area.top));
        if (!snapshot) goto done;
        for (int row=src_area.top;row<src_area.bottom;row++)
            __movsb(snapshot+(SIZE_T)(row-src_area.top)*row_bytes,
                    copy_scanline(&samples,row)+src_area.left*src_bytes,row_bytes);
        samples.bits.ptr=snapshot;
        samples.stride=(int)row_bytes;
        origin_x=src_area.left;
        origin_y=src_area.top;
    }

    DWORD lut[256];
    if (src_format==COPY_INDEX8 && !raw)
        for (int i=0;i<256;i++) {
            const RGBQUAD *q=&samples.color_table[i];
            lut[i]=copy_rgb_to_target(RGB(q->rgbRed,q->rgbGreen,q->rgbBlue),dst_format,&target->dib);
        }
    /* Keep the specialized indexed window fast path for fully visible draws. */
    if (source_copy && forwards && trivial_samples && src_format==COPY_INDEX8 &&
        dst_format==COPY_WINDOW_RGBA && !clip &&
        dst_area.left==x && dst_area.top==y && dst_area.right==(INT64)x+w && dst_area.bottom==(INT64)y+h &&
        src_area.left==sx && src_area.top==sy && src_area.right==(INT64)sx+sw && src_area.bottom==(INT64)sy+sh) {
        struct indexed_copy copy={copy_scanline(&target->dib,y)+4*x,
            copy_scanline(&samples,sy)+sx,lut,w,h,target->dib.stride,samples.stride,sw,sh};
        DisplayIndexed(&copy);
    } else {
        unsigned index=0;
        RECT piece;
        while (next_clip_rect(clip,&index,&dst_area,&piece)) {
            /* Preserve the Wine clip and overlap snapshot. Only the pixel
             * conversion between BGRX and window RGBA moves to Wasm. */
            if (source_copy && !raw && forwards && !scaled && src_bytes==4 && dst_bytes==4 &&
                (INT64)sx+piece.left-x>=src_area.left && (INT64)sx+piece.right-x<=src_area.right &&
                (INT64)sy+piece.top-y>=src_area.top && (INT64)sy+piece.bottom-y<=src_area.bottom) {
                int col=(int)((INT64)sx+piece.left-x)-origin_x;
                int row=(int)((INT64)sy+piece.top-y)-origin_y;
                struct raster_copy copy={copy_scanline(&target->dib,piece.top)+4*piece.left,
                    copy_scanline(&samples,row)+4*col,target->dib.stride,samples.stride,
                    piece.right-piece.left,piece.bottom-piece.top,
                    glass ? COPY_ALPHA_GLASS : overlay ? COPY_ALPHA_OVERLAY :
                    dst_format==COPY_WINDOW_RGBA ? COPY_ALPHA_OPAQUE : COPY_ALPHA_ZERO};
                if (GuiRequest(NULL,EXECUTE_RASTER_REQUEST,RASTER_COPY,(unsigned *)&copy)) continue;
            }
            for (int j=piece.top;j<piece.bottom;j++) {
                INT64 row=blit_sample(j,y,h,d->reverse_y,sy,sh,s->reverse_y,wine_samples,FALSE);
                if (row<src_area.top || row>=src_area.bottom) continue;
                BYTE *in=copy_scanline(&samples,(int)row-origin_y);
                BYTE *out=copy_scanline(&target->dib,j);

                if (source_copy && raw && forwards && w==sw) {
                    INT64 l=max(piece.left,(INT64)x+src_area.left-sx);
                    INT64 r=min(piece.right,(INT64)x+src_area.right-sx);
                    if (l<r) __movsb(out+(int)l*dst_bytes,
                                     in+(int)(sx+l-x-origin_x)*src_bytes,(SIZE_T)(r-l)*dst_bytes);
                    continue;
                }
                const BYTE *tile_row=NULL;
                int hatch=0;
                if (brush && brush->width) {
                    int ty=pattern_offset(j,brush->origin.y,brush->height);
                    if (brush->hatch) hatch=brush->hatch[ty];
                    else tile_row=(const BYTE *)brush->dib.bits.ptr+(INT_PTR)ty*brush->dib.stride;
                }
                for (int i=piece.left;i<piece.right;i++) {
                    INT64 col=blit_sample(i,x,w,d->reverse_x,sx,sw,s->reverse_x,wine_samples,TRUE);
                    if (col<src_area.left || col>=src_area.right) continue;
                    int sample=(int)col-origin_x;
                    DWORD pixel=src_bytes==1 ? in[sample] : ((DWORD *)in)[sample];
                    if (!raw) {
                        if (src_format==COPY_INDEX8) pixel=lut[pixel];
                        else {
                            COLORREF color=src_format==COPY_WINDOW_RGBA ? pixel&0xffffffu
                                : colorref_to_pixel_888(&samples,pixel);
                            pixel=glass ? glass_pixel(color&0xffffffu,pixel>>24)
                                : overlay ? overlay_pixel(color&0xffffffu,pixel>>24)
                                          : copy_rgb_to_target(color,dst_format,&target->dib);
                        }
                    }
                    if (!source_copy) {
                        DWORD previous=dst_bytes==1 ? out[i] : ((DWORD *)out)[i];
                        DWORD result=apply_copy_rop(low,pixel,previous);
                        if (brush) {
                            DWORD pattern=brush->solid;
                            if (brush->width) {
                                int col=pattern_offset(i,brush->origin.x,brush->width);
                                if (brush->hatch) pattern=(hatch&(0x80u>>col)) ? brush->solid : brush->background;
                                else pattern=bitmap_brush_pixel(target,brush,tile_row,col);
                            }
                            DWORD with_pattern=apply_copy_rop(high,pixel,previous);
                            result^=(result^with_pattern)&pattern;
                        }
                        pixel=result;
                        /* ROPs act on RGB for browser windows; any pixel
                         * this draw produces is opaque, as with PatBlt. */
                        if (dst_format==COPY_WINDOW_RGBA) pixel|=0xff000000u;
                    }
                    if (dst_bytes==1) out[i]=(BYTE)pixel;
                    else ((DWORD *)out)[i]=pixel;
                }
            }
        }
    }
    ok=TRUE;
done:
    if (snapshot) free(snapshot);
    if (clip) GDI_ReleaseObj(clip_handle);
    return ok;
}
BOOL WINAPI StretchBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,DWORD rop)
{
    rop &= ~NOMIRRORBITMAP; /* Compact DCs are always left-to-right. */
    if (rop==PATCOPY || rop==PATINVERT || rop==BLACKNESS || rop==WHITENESS || rop==DSTINVERT)
        return PatBlt(dst,x,y,w,h,rop);
    unsigned opcode=(rop>>16)&255, lo=opcode&15, hi=opcode>>4;
    BOOL use_brush=lo!=hi;
    if ((rop&0xff000000u) || ((lo&3)==(lo>>2) && (hi&3)==(hi>>2)) ||
        !w || !h || !sw || !sh) return FALSE;
    DC *dst_dc=get_dc_ptr(dst);
    if (!dst_dc) return FALSE;
    DC *src_dc=get_dc_ptr(src);
    BOOL ok=FALSE;
    paint_target target,source;
    blit_span d,s;
    BOOL mapped=!identity_mapping(dst_dc) || (src_dc && !identity_mapping(src_dc)) ||
        w<0 || h<0 || sw<0 || sh<0;
    if (src_dc && map_blit_span(dst_dc,x,y,w,h,&d) && map_blit_span(src_dc,sx,sy,sw,sh,&s)) {
        if (!d.w || !d.h || !s.w || !s.h) ok=TRUE;
        else if (get_paint_target(dst_dc,&target)) {
            if (get_paint_target(src_dc,&source)) {
                raster_brush brush;
                if (!use_brush || prepare_brush(&target,dst_dc->hBrush,dst_dc,&brush)) {
                    /* No exact transparent-hatch ternary decomposition yet.
                     * Opaque hatch ROP3 and transparent PatBlt/fills are real. */
                    if (!use_brush || (!brush.hollow && (!brush.hatch || !brush.hatch_transparent)))
                        ok=copy_dib(dst_dc,&src_dc->device_rect,&target,&source.dib,copy_format(&source),
                                    &d,&s,mapped,opcode,use_brush ? &brush : NULL);
                    if (use_brush && brush.handle) GDI_ReleaseObj(brush.handle);
                }
                release_paint_target(&source);
            }
            release_paint_target(&target);
        }
    }
    if (src_dc) release_dc_ptr(src_dc);
    release_dc_ptr(dst_dc);
    return ok;
}
BOOL WINAPI BitBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,DWORD rop)
{
    return StretchBlt(dst,x,y,w,h,src,sx,sy,w,h,rop);
}
#include "gdi-images.h"
#include "gdi-upload-dib.h"
struct shared_resource_luid {
    UINT global_share;
    HANDLE nt_handle;
    LUID adapter;
};

LONG WINAPI D3DKMTGetSharedResourceAdapterLuid(struct shared_resource_luid *resource)
{
    if (!resource || (!resource->global_share && !resource->nt_handle))
        return (LONG)0xc000000d; /* STATUS_INVALID_PARAMETER */
    /* Guest textures have no Win32 global-share or NT resource handles. */
    return (LONG)0xc0000008; /* STATUS_INVALID_HANDLE */
}

LONG WINAPI D3DKMTSetStereoEnabled(const void *parameters)
{
    /* The browser profile exposes no stereo display configuration. */
    return parameters ? (LONG)0xc00000bb : (LONG)0xc000000d;
}

struct enumerate_kmt_adapters {
    ULONG count;
    void *adapters;
};

static LONG call_native_kmt(const char *symbol,void *request)
{
    const DWORD error=GetLastError();
    HMODULE win32u=GetModuleHandleW(L"win32u.dll");
    LONG (WINAPI *syscall)(void *)=win32u ? (void *)GetProcAddress(win32u,symbol) : NULL;
    SetLastError(error);
    /* A Wine win32u image has a different syscall thunk and uses the Wine
     * service table. Keep that path out of the native guest KMT bridge. */
    static const BYTE native_tail[]={
        0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,
        0x75,0x03,0x0f,0x05,0xc3,0xcd,0x2e,0xc3,
    };
    const BYTE *code=(const void *)syscall;
    if (!code || code[0]!=0x4c || code[1]!=0x8b || code[2]!=0xd1 || code[3]!=0xb8)
        return (LONG)0xc00000bb;
    for (UINT i=0;i<sizeof(native_tail);i++) {
        if (code[8+i]!=native_tail[i]) return (LONG)0xc00000bb;
    }
    return syscall(request);
}

/* Wine gdi32 forwards these operations to win32u. When the trusted native
 * guest Win32U is present the emulator binds its validated syscall stubs. */
#define KMT_ENTRY(name) LONG WINAPI D3DKMT##name(void *request) \
    { return call_native_kmt("NtGdiDdDDI" #name,request); }
KMT_ENTRY(OpenAdapterFromLuid)
KMT_ENTRY(CloseAdapter)
KMT_ENTRY(QueryAdapterInfo)
KMT_ENTRY(CreateDevice)
KMT_ENTRY(DestroyDevice)
KMT_ENTRY(CreateContextVirtual)
KMT_ENTRY(DestroyContext)
KMT_ENTRY(OpenAdapterFromDeviceName)
KMT_ENTRY(GetDisplayModeList)
KMT_ENTRY(SetVidPnSourceOwner)
KMT_ENTRY(SetDisplayMode)
KMT_ENTRY(SetGammaRamp)
KMT_ENTRY(GetDeviceState)
KMT_ENTRY(WaitForVerticalBlankEvent)
#undef KMT_ENTRY

LONG WINAPI D3DKMTOpenAdapterFromGdiDisplayName(void *request)
{
    (void)request;
    /* Wine returns STATUS_UNSUCCESSFUL when no display source can bind
     * to a KMT adapter. The browser output has no KMT display source. */
    return (LONG)0xc0000001;
}

LONG WINAPI D3DKMTEnumAdapters2(struct enumerate_kmt_adapters *request)
{
    if (!request) return (LONG)0xc000000d; /* STATUS_INVALID_PARAMETER */
    const LONG status=call_native_kmt("NtGdiDdDDIEnumAdapters2",request);
    if (status!=(LONG)0xc00000bb) return status;
    if (request->adapters && !request->count) return (LONG)0xc0000023; /* STATUS_BUFFER_TOO_SMALL */
    /* Wine win32u and Windows return 34 slots on sizing. There are no
     * guest WDDM handles to publish; browser adapters use the DXGI backend. */
    request->count=request->adapters ? 0 : 34;
    return 0;
}

struct kmt_properties_query {
    UINT operation,capacity;
    ULONG_PTR reserved;
    BYTE *data;
    UINT64 parameters[2];
};

static BOOL kmt_accessible(const void *address,SIZE_T size,BOOL writing)
{
    ULONG_PTR start=(ULONG_PTR)address, end=start+size;
    if (!start || end<start) return FALSE;
    while (start<end) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void *)start,&info,sizeof(info)) || info.State!=MEM_COMMIT ||
            (info.Protect & PAGE_GUARD)) return FALSE;
        const DWORD read=PAGE_READONLY|PAGE_EXECUTE_READ;
        const DWORD write=PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY;
        if (!(info.Protect & (writing ? write : read|write))) return FALSE;
        const ULONG_PTR next=(ULONG_PTR)info.BaseAddress+info.RegionSize;
        if (next<=start) return FALSE;
        start=next;
    }
    return TRUE;
}

LONG WINAPI D3DKMTGetProperties(const struct kmt_properties_query *query)
{
    const DWORD error=GetLastError();
    LONG status=(LONG)0xc000000d; /* STATUS_INVALID_PARAMETER */
    if (kmt_accessible(query,sizeof(*query),FALSE)) {
        const struct kmt_properties_query request=*query;
        if (request.operation<=2 && !request.reserved && request.capacity>=16 &&
            kmt_accessible(request.data,request.operation ? 16 : 1,TRUE)) {
            /* No hybrid graphics policy overrides exist in the guest. The
             * Windows ABI reports one flag byte or a 16-byte override record. */
            const UINT bytes=request.operation ? 16 : 1;
            for (UINT i=0;i<bytes;i++) request.data[i]=0;
            status=0;
        }
    }
    SetLastError(error);
    return status;
}

LONG WINAPI D3DKMTSetProperties(const struct kmt_properties_query *query)
{
    const DWORD error=GetLastError();
    LONG status=(LONG)0xc000000d; /* STATUS_INVALID_PARAMETER */
    if (kmt_accessible(query,sizeof(*query),FALSE)) {
        const struct kmt_properties_query request=*query;
        if ((request.operation==1 || request.operation==2) &&
            !request.reserved && request.capacity>=16 && kmt_accessible(request.data,16,FALSE)) {
            /* DXDB clears cached preferred-adapter IDs with a zero record.
             * There is no hybrid adapter override to clear in this guest. */
            BYTE nonzero=0;
            for (UINT i=0;i<16;i++) nonzero|=request.data[i];
            status=nonzero ? (LONG)0xc00000bb : 0; /* STATUS_NOT_SUPPORTED */
        }
    }
    SetLastError(error);
    return status;
}

#include "gdi32-warp-display.h"

HMENU DisplayMenu(HDC h) {
    DC *dc=get_dc_ptr(h); if(!dc)return NULL;
    HMENU m=((browser_device *)dc->physDev)->menu; release_dc_ptr(dc);return m;
}
BOOL DisplaySetMenu(HDC h,HMENU menu)
{
    DC *dc=get_dc_ptr(h);
    if (!dc) return FALSE;
    BOOL found=FALSE;
    pthread_mutex_lock(&gdi_lock);
    for (browser_device *d=devices;d;d=d->next)
        if (&d->dev==dc->physDev) {
            d->menu=menu;
            found=TRUE;
            break;
        }
    pthread_mutex_unlock(&gdi_lock);
    release_dc_ptr(dc);
    return found;
}

#include "gdi-uniscribe.h"
#include "gdi-character-placement.h"
