#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <dwrite_3.h>
#include "dwrite-font-snapshot.h"

#define TRACE(...) ((void)0)
#undef IsEqualIID
#define IsEqualIID(left,right) guid_equal(left,right)

static BOOL guid_equal(REFIID left,REFIID right)
{
    const BYTE *a=(const BYTE *)left,*b=(const BYTE *)right;
    for (UINT i=0;i<sizeof(GUID);i++) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}

static void *allocate(SIZE_T count,SIZE_T size)
{
    if (size && count>~(SIZE_T)0/size) return NULL;
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*size);
}

static void release(void *value)
{
    if (value) HeapFree(GetProcessHeap(),0,value);
}

static WCHAR *copy_wide(WCHAR *target,const WCHAR *source)
{
    WCHAR *at=target;
    while ((*at++=*source++)) {}
    return target;
}

static SIZE_T wide_length(const WCHAR *text)
{
    const WCHAR *end=text;
    while (*end) ++end;
    return end-text;
}

__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(const WCHAR *,SIZE_T,const WCHAR *,SIZE_T,BOOLEAN);
__declspec(dllimport) WCHAR WINAPI RtlDowncaseUnicodeChar(WCHAR);

static int compare_wide(const WCHAR *a,const WCHAR *b)
{
    return RtlCompareUnicodeStrings(a,wide_length(a),b,wide_length(b),TRUE);
}

static WCHAR *duplicate_format_string(const WCHAR *source)
{
    SIZE_T length=wide_length(source);
    if (length>=MAXDWORD) return NULL;
    WCHAR *copy=allocate(length+1,sizeof(*copy));
    return copy ? copy_wide(copy,source) : NULL;
}

#define calloc allocate
#define free release
#define wcscpy copy_wide
#define wcsicmp compare_wide
#define wcslen wide_length
#define WARN(...) ((void)0)

#include "wine-dwrite-textformat.inc"

static HRESULT WINAPI create_factory_text_format(IDWriteFactory7 *iface,const WCHAR *family_name,
    IDWriteFontCollection *collection,DWRITE_FONT_WEIGHT weight,DWRITE_FONT_STYLE style,
    DWRITE_FONT_STRETCH stretch,FLOAT size,const WCHAR *locale,IDWriteTextFormat **format)
{
    /* Standalone format state does not need to realize a face. A caller's
     * collection is retained; the default collection projection is unavailable. */
    return create_text_format(family_name,collection,weight,style,stretch,size,locale,
        &IID_IDWriteTextFormat,(void **)format);
}

static UINT32 WINAPI get_localizedstrings_count(IDWriteLocalizedStrings *iface);
#include "wine-dwrite-localizedstrings.inc"

static UINT32 WINAPI get_localizedstrings_count(IDWriteLocalizedStrings *iface)
{
    return impl_from_IDWriteLocalizedStrings(iface)->count;
}

static HRESULT create_name(const WCHAR *name,LANGID language,IDWriteLocalizedStrings **result)
{
    if (!result) return E_POINTER;
    HRESULT hr=create_localizedstrings(result);
    if (FAILED(hr)) return hr;
    struct localizedstrings *strings=impl_from_IDWriteLocalizedStrings(*result);
    struct localizedpair *pair=allocate(1,sizeof(*pair));
    if (pair) {
        WCHAR locale[LOCALE_NAME_MAX_LENGTH];
        if (!language || language>=0x8000 || !GetLocaleInfoW(MAKELCID(language,SORT_DEFAULT),
                LOCALE_SNAME,locale,ARRAYSIZE(locale))) locale[0]=0;
        for (WCHAR *at=locale;*at;at++) if (*at>=L'A' && *at<=L'Z') *at+=L'a'-L'A';
        pair->locale=allocate(1+wide_length(locale),sizeof(WCHAR));
        pair->string=allocate(1+wide_length(name),sizeof(WCHAR));
        strings->data=pair;
        strings->count=1;
        if (pair->locale && pair->string) {
            copy_wide(pair->locale,locale);
            copy_wide(pair->string,name);
            return S_OK;
        }
    }
    IDWriteLocalizedStrings_Release(*result);
    *result=NULL;
    return E_OUTOFMEMORY;
}

struct dwritefactory { IDWriteFactory7 IDWriteFactory7_iface; LONG refcount; };
struct font_set { IDWriteFontSet2 iface; LONG refs; struct dwrite_font_entry *rows; UINT count; };
struct font_face { IDWriteFontFace5 iface; LONG refs; struct font_set *set; const struct dwrite_font_entry *row; };
static IDWriteFactory7 *shared_factory;
static const IDWriteFactory7Vtbl factory_vtable;
static const IDWriteFontSet2Vtbl set_vtable;
static const IDWriteFontFace5Vtbl face_vtable;

static struct dwritefactory *impl_from_IDWriteFactory7(IDWriteFactory7 *iface) { return (struct dwritefactory *)iface; }
static HRESULT create_system_fontset(IDWriteFactory7 *iface,REFIID iid,void **out);
static void init_dwritefactory(struct dwritefactory *factory,DWRITE_FACTORY_TYPE type)
{
    factory->IDWriteFactory7_iface.lpVtbl=&factory_vtable;
    factory->refcount=type==DWRITE_FACTORY_TYPE_SHARED ? 2 : 1;
}
static void release_shared_factory(IDWriteFactory7 *iface) { release(iface); }

static ULONG WINAPI factory_addref(IDWriteFactory7 *iface)
{
    return InterlockedIncrement(&impl_from_IDWriteFactory7(iface)->refcount);
}
static ULONG WINAPI factory_release(IDWriteFactory7 *iface)
{
    ULONG refs=InterlockedDecrement(&impl_from_IDWriteFactory7(iface)->refcount);
    if (!refs) release(iface);
    return refs;
}

#include "dwrite-analyzer.h"
#include "wine-dwrite-factory.inc"

__declspec(dllimport) HRESULT WINAPI ExecuteRetainFontSet(struct dwrite_font_entry **,UINT *);
__declspec(dllimport) void WINAPI ExecuteReleaseFontSet(struct dwrite_font_entry *,UINT);
__declspec(dllimport) BOOL WINAPI ExecuteFontGlyphRun(const struct registered_font_resource *,const UINT32 *,UINT,UINT16 *);
__declspec(dllimport) UINT16 WINAPI ExecuteFontGlyphIndex(const struct registered_font_resource *,UINT32);

static ULONG WINAPI set_addref(IDWriteFontSet2 *iface)
{
    return InterlockedIncrement(&((struct font_set *)iface)->refs);
}
static ULONG WINAPI set_release(IDWriteFontSet2 *iface)
{
    struct font_set *set=(void *)iface;
    ULONG refs=InterlockedDecrement(&set->refs);
    if (!refs) {
        ExecuteReleaseFontSet(set->rows,set->count);
        release(set);
    }
    return refs;
}
static HRESULT WINAPI set_query(IDWriteFontSet2 *iface,REFIID iid,void **out)
{
    *out=NULL;
    if (!guid_equal(iid,&IID_IUnknown) && !guid_equal(iid,&IID_IDWriteFontSet) &&
        !guid_equal(iid,&IID_IDWriteFontSet1) && !guid_equal(iid,&IID_IDWriteFontSet2)) return E_NOINTERFACE;
    *out=iface;
    set_addref(iface);
    return S_OK;
}
static UINT32 WINAPI set_count(IDWriteFontSet2 *iface) { return ((struct font_set *)iface)->count; }
static DWRITE_LOCALITY WINAPI set_locality(IDWriteFontSet2 *iface,UINT32 index)
{
    return index<((struct font_set *)iface)->count ? DWRITE_LOCALITY_LOCAL : DWRITE_LOCALITY_REMOTE;
}
static HRESULT WINAPI select_face(IDWriteFontSet2 *iface,UINT32 index,IDWriteFontFace5 **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct font_set *set=(void *)iface;
    if (index>=set->count) return E_INVALIDARG;
    struct font_face *face=allocate(1,sizeof(*face));
    if (!face) return E_OUTOFMEMORY;
    face->iface.lpVtbl=&face_vtable;
    face->refs=1;
    /* The set holds the immutable registration across RemoveFontResourceExW. */
    face->set=set;
    face->row=&set->rows[index];
    set_addref(iface);
    *out=&face->iface;
    return S_OK;
}
static ULONG WINAPI face_addref(IDWriteFontFace5 *iface)
{
    return InterlockedIncrement(&((struct font_face *)iface)->refs);
}
static ULONG WINAPI face_release(IDWriteFontFace5 *iface)
{
    struct font_face *face=(void *)iface;
    ULONG refs=InterlockedDecrement(&face->refs);
    if (!refs)
    {
        set_release(&face->set->iface);
        release(face);
    }
    return refs;
}
static HRESULT WINAPI face_query(IDWriteFontFace5 *iface,REFIID iid,void **out)
{
    *out=NULL;
    if (!guid_equal(iid,&IID_IUnknown) && !guid_equal(iid,&IID_IDWriteFontFace) &&
        !guid_equal(iid,&IID_IDWriteFontFace1) && !guid_equal(iid,&IID_IDWriteFontFace2) &&
        !guid_equal(iid,&IID_IDWriteFontFace3) && !guid_equal(iid,&IID_IDWriteFontFace4) &&
        !guid_equal(iid,&IID_IDWriteFontFace5)) return E_NOINTERFACE;
    *out=iface;
    face_addref(iface);
    return S_OK;
}
static HRESULT WINAPI family_names(IDWriteFontFace5 *iface,IDWriteLocalizedStrings **names)
{
    const struct dwrite_font_snapshot *row=&((struct font_face *)iface)->row->metadata;
    return create_name(row->family,row->family_language,names);
}
static HRESULT WINAPI face_names(IDWriteFontFace5 *iface,IDWriteLocalizedStrings **names)
{
    const struct dwrite_font_snapshot *row=&((struct font_face *)iface)->row->metadata;
    return create_name(row->style,row->style_language,names);
}
static DWRITE_FONT_FACE_TYPE WINAPI face_type(IDWriteFontFace5 *iface)
{
    return DWRITE_FONT_FACE_TYPE_TRUETYPE;
}
static UINT16 WINAPI face_glyph_count(IDWriteFontFace5 *iface)
{
    return ((struct font_face *)iface)->row->metadata.glyph_count;
}
static DWRITE_FONT_WEIGHT WINAPI face_weight(IDWriteFontFace5 *iface)
{
    return ((struct font_face *)iface)->row->metadata.weight;
}
static DWRITE_FONT_STRETCH WINAPI face_stretch(IDWriteFontFace5 *iface)
{
    return ((struct font_face *)iface)->row->metadata.stretch;
}
static DWRITE_FONT_STYLE WINAPI face_style(IDWriteFontFace5 *iface)
{
    return ((struct font_face *)iface)->row->metadata.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
}

static HRESULT create_system_fontset(IDWriteFactory7 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct font_set *set=allocate(1,sizeof(*set));
    if (!set) return E_OUTOFMEMORY;
    HRESULT hr=ExecuteRetainFontSet(&set->rows,&set->count);
    if (FAILED(hr)) {
        release(set);
        return hr;
    }
    set->iface.lpVtbl=&set_vtable;
    set->refs=1;
    hr=set_query(&set->iface,iid,out);
    set_release(&set->iface);
    return hr;
}
static HRESULT WINAPI factory_system_set(IDWriteFactory7 *iface,IDWriteFontSet **out)
{
    return create_system_fontset(iface,&IID_IDWriteFontSet,(void **)out);
}
static HRESULT WINAPI factory_system_set1(IDWriteFactory7 *iface,BOOL remote,IDWriteFontSet1 **out)
{
    return create_system_fontset(iface,&IID_IDWriteFontSet1,(void **)out);
}

/* The compact factory supports local font inventory, face names and cmap lookup.
 * Unsupported HRESULT methods fail without entering unavailable backends. */
static HRESULT WINAPI unsupported(void *iface) { return E_NOTIMPL; }
static ULONG_PTR WINAPI no_value(void *iface) { return 0; }
static void WINAPI no_output(void *iface) {}

__declspec(dllimport) HRESULT WINAPI ExecuteFontAdvances(const struct registered_font_resource *,UINT,const UINT16 *,INT32 *);
static HRESULT WINAPI face_advances(IDWriteFontFace5 *iface,UINT32 count,const UINT16 *glyphs,
                                    INT32 *advances,BOOL sideways)
{
    const struct font_face *face=(const struct font_face *)iface;
    if (sideways) return E_NOTIMPL;
    return ExecuteFontAdvances(face->row->face,count,glyphs,advances);
}

#include "wine-dwrite-fontface.inc"
#include "dwrite-vtables.h"
