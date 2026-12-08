#define COBJMACROS
#include "extractor.h"
#include "../shell-image-lists/icon32.h"
#include <stdint.h>

enum { MAX_IMAGE=16*1024*1024, RT_ICON_NUMBER=3, RT_GROUP_ICON_NUMBER=14 };
static const IID iid_extract={0x000214fa,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

static unsigned get16(const BYTE *p) { return p[0]|(unsigned)p[1]<<8; }
static uint32_t get32(const BYTE *p) { return get16(p)|(uint32_t)get16(p+2)<<16; }
static void put32(BYTE *p,uint32_t n) { for (UINT i=0;i<4;++i) p[i]=(BYTE)(n>>(8*i)); }
static BOOL span(UINT off,UINT size,UINT len) { return off<=len && size<=len-off; }
static BOOL guid_equal(REFIID a,REFIID b)
{
    for (UINT i=0;i<sizeof(IID);++i)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

struct snapshot { BYTE *data; UINT size; };
static HRESULT file_error(void)
{
    const DWORD error=GetLastError();
    return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
}
static HRESULT open_snapshot(PCWSTR path,struct snapshot *out)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return file_error();
    const HANDLE heap=GetProcessHeap();
    UINT capacity=16384,size=0;
    BYTE *data=HeapAlloc(heap,0,capacity);
    HRESULT hr=E_OUTOFMEMORY;
    if (data) for (;;) {
        DWORD read=0;
        if (size==capacity) {
            if (capacity==MAX_IMAGE) {
                /* Confirm EOF instead of silently parsing a truncated PE. */
                BYTE extra;
                if (!ReadFile(file,&extra,1,&read,NULL)) hr=file_error();
                else hr=read ? HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) : S_OK;
                break;
            }
            BYTE *more=HeapReAlloc(heap,0,data,capacity*2);
            if (!more) break;
            capacity*=2;
            data=more;
        }
        UINT window=capacity-size;
        if (window>65536) window=65536;
        if (!ReadFile(file,data+size,window,&read,NULL)) { hr=file_error();break; }
        if (read>window) { hr=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);break; }
        if (!read) { hr=S_OK;break; }
        size+=read;
    }
    CloseHandle(file);
    if (FAILED(hr)) { if (data) HeapFree(heap,0,data);return hr; }
    out->data=data;
    out->size=size;
    return S_OK;
}

struct resources
{
    const BYTE *base;
    UINT rva,size;
};

static BOOL resources_of(const struct snapshot *file,struct resources *res)
{
    const BYTE *p=file->data;
    if (!span(0,64,file->size) || get16(p)!=0x5a4d) return FALSE;
    const UINT nt=get32(p+60);
    if (nt<64 || !span(nt,24,file->size) || get32(p+nt)!=0x4550) return FALSE;
    const UINT sections=get16(p+nt+6),optional=get16(p+nt+20),opt=nt+24;
    if (!sections || sections>96 || !span(opt,optional,file->size) || optional<2) return FALSE;
    const UINT magic=get16(p+opt),dirs=magic==0x20b ? 112 : magic==0x10b ? 96 : 0;
    const UINT table=opt+optional;
    if (!dirs || optional<dirs+24 || get32(p+opt+dirs-4)<3 ||
        !span(table,sections*40,file->size)) return FALSE;
    const UINT rva=get32(p+opt+dirs+16),len=get32(p+opt+dirs+20);
    if (!rva || len<16 || len>UINT32_MAX-rva) return FALSE;
    const BYTE *base=NULL;
    for (UINT i=0;i<sections;++i) {
        const BYTE *s=p+table+40*i;
        const UINT vsize=get32(s+8),va=get32(s+12),raw=get32(s+16),pos=get32(s+20);
        if (rva<va || !span(rva-va,len,raw) || !span(rva-va,len,vsize)) continue;
        if (base || pos<table+sections*40 || !span(pos,raw,file->size)) return FALSE;
        base=p+pos+(rva-va);
    }
    if (!base) return FALSE;
    *res=(struct resources){base,rva,len};
    return TRUE;
}

enum query_kind { by_id, by_order, only_language };
static BOOL resource_entry(const struct resources *r,UINT dir,enum query_kind kind,
                            UINT selector,BOOL child,UINT *out,UINT *selected_key)
{
    if (!span(dir,16,r->size)) return FALSE;
    const BYTE *p=r->base+dir;
    const UINT named=get16(p+12),count=named+get16(p+14);
    if (!count || count>1024 || !span(dir+16,count*8,r->size) ||
        (kind==by_order && named) || (kind==only_language && (count!=1 || named))) return FALSE;
    const UINT edge=dir+16+count*8;
    BOOL found=FALSE;
    for (UINT i=0;i<count;++i) {
        const BYTE *entry=p+16+i*8;
        const UINT key=get32(entry),raw=get32(entry+4),target=raw&0x7fffffffu;
        if ((i<named)!=((BOOL)(key>>31)) || target<edge || !span(target,16,r->size)) return FALSE;
        if (i>=named && key>0xffffu) return FALSE;
        if ((kind==only_language) || (kind==by_order ? selector==i : key==selector)) {
            if (found || (child!=((BOOL)(raw>>31)))) return FALSE;
            *out=target;
            if (selected_key) *selected_key=key;
            found=TRUE;
        }
    }
    return found;
}

struct content { const BYTE *data; UINT size,language; };
static BOOL resource_data(const struct resources *res,UINT node,struct content *out)
{
    UINT leaf,language;
    if (!resource_entry(res,node,only_language,0,FALSE,&leaf,&language)) return FALSE;
    const BYTE *p=res->base+leaf;
    const UINT rva=get32(p),size=get32(p+4);
    if (!size || rva<res->rva || rva-res->rva<leaf+16 || !span(rva-res->rva,size,res->size)) return FALSE;
    *out=(struct content){res->base+rva-res->rva,size,language};
    return TRUE;
}

struct icon_group { struct resources res; struct content group; UINT images,id; };
static HRESULT get_group(const struct snapshot *file,INT index,struct icon_group *out)
{
    struct resources res;
    if (!resources_of(file,&res)) return HRESULT_FROM_WIN32(ERROR_BAD_EXE_FORMAT);
    UINT groups,images,group,id;
    if (!resource_entry(&res,0,by_id,RT_GROUP_ICON_NUMBER,TRUE,&groups,NULL) ||
        !resource_entry(&res,0,by_id,RT_ICON_NUMBER,TRUE,&images,NULL))
        return HRESULT_FROM_WIN32(ERROR_RESOURCE_TYPE_NOT_FOUND);
    const UINT key=index<0 ? (UINT)(-(INT64)index) : (UINT)index;
    struct content data;
    if (!resource_entry(&res,groups,index<0 ? by_id : by_order,key,TRUE,&group,&id) ||
        !resource_data(&res,group,&data)) return HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND);
    if (data.size<6 || get16(data.data) || get16(data.data+2)!=1) return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
    const UINT count=get16(data.data+4);
    if (!count || count>64 || data.size!=6+14*count) return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
    *out=(struct icon_group){res,data,images,id};
    return S_OK;
}

static HRESULT get_frame(const struct icon_group *group,UINT edge,BYTE *decoded,
                         struct execute_icon_frame_source *source)
{
    const BYTE *selected=NULL;
    const BYTE *entries=group->group.data+6;
    const UINT count=get16(group->group.data+4);
    for (UINT i=0;i<count;++i) {
        const BYTE *entry=entries+14*i;
        if (entry[0]!=edge || entry[1]!=edge || get16(entry+6)!=32) continue;
        if (selected || entry[2] || entry[3] || get16(entry+4)!=1 || !get16(entry+12))
            return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
        selected=entry;
    }
    if (!selected) return HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND);
    UINT node;
    struct content image;
    const UINT id=get16(selected+12);
    if (!resource_entry(&group->res,group->images,by_id,id,TRUE,&node,NULL) ||
        !resource_data(&group->res,node,&image)) return HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND);
    if (image.size!=get32(selected+8) || image.size!=40+4*edge*edge+4*edge)
        return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);

    /* Use the previously tested DIB decoder, giving it one tightly bounded
     * ICO directory entry from the real selected PE image. */
    const HANDLE heap=GetProcessHeap();
    BYTE *ico=HeapAlloc(heap,0,22+image.size);
    if (!ico) return E_OUTOFMEMORY;
    BYTE mask[32*4];
    for (UINT i=0;i<4;++i) ico[i]=group->group.data[i];
    ico[4]=1;ico[5]=0;
    for (UINT i=0;i<12;++i) ico[6+i]=selected[i];
    put32(ico+18,22);
    for (UINT i=0;i<image.size;++i) ico[22+i]=image.data[i];
    const BOOL ok=execute_shell_icon32_decode(ico,22+image.size,edge,decoded,edge*edge*4,mask,4*edge);
    HeapFree(heap,0,ico);
    if (ok && source) *source=(struct execute_icon_frame_source){id,image.language};
    return ok ? S_OK : HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
}

static HRESULT verified_frames(PCWSTR path,INT index,UINT edge,BYTE *pixels)
{
    struct snapshot file;
    HRESULT hr=open_snapshot(path,&file);
    if (FAILED(hr)) return hr;
    struct icon_group group;
    hr=get_group(&file,index,&group);
    const HANDLE heap=GetProcessHeap();
    if (SUCCEEDED(hr) && pixels) hr=get_frame(&group,edge,pixels,NULL);
    else if (SUCCEEDED(hr)) {
        BYTE *scratch=HeapAlloc(heap,0,32*32*4);
        if (!scratch) hr=E_OUTOFMEMORY;
        else {
            hr=get_frame(&group,16,scratch,NULL);
            if (SUCCEEDED(hr)) hr=get_frame(&group,32,scratch,NULL);
            HeapFree(heap,0,scratch);
        }
    }
    HeapFree(heap,0,file.data);
    return hr;
}

static unsigned path_chars(PCWSTR text)
{
    if (!text) return 0;
    unsigned n=0;
    while (n<MAX_PATH && text[n]) ++n;
    return n<MAX_PATH ? n : 0;
}
static WCHAR lower(WCHAR c) { return c>=L'A' && c<=L'Z' ? c+32 : c; }
static BOOL dos_device(PCWSTR atom,UINT length)
{
    UINT n=0;
    while (n<length && atom[n]!=L'.') ++n;
    while (n && atom[n-1]==L' ') --n;
    if (n<3) return FALSE;
    const WCHAR a=lower(atom[0]),b=lower(atom[1]),c=lower(atom[2]);
    const BOOL con=a==L'c' && b==L'o' && c==L'n';
    if (n==3) return con || (a==L'n' && b==L'u' && c==L'l') ||
        (a==L'a' && b==L'u' && c==L'x') || (a==L'p' && b==L'r' && c==L'n');
    if (n==4 && ((a==L'c' && b==L'o' && c==L'm') || (a==L'l' && b==L'p' && c==L't'))) {
        const WCHAR d=atom[3];
        return (d>=L'0' && d<=L'9') || d==0xb9 || d==0xb2 || d==0xb3;
    }
    if (!con || (n!=6 && n!=7) || atom[n-1]!=L'$') return FALSE;
    const WCHAR d=lower(atom[3]),e=lower(atom[4]);
    return (n==6 && d==L'i' && e==L'n') ||
        (n==7 && d==L'o' && e==L'u' && lower(atom[5])==L't');
}
static BOOL admitted_path(PCWSTR path,UINT n)
{
    if (n<8 || lower(path[0])<L'a' || lower(path[0])>L'z' || path[1]!=L':' || path[2]!=L'\\')
        return FALSE;
    UINT component=3;
    for (UINT i=3;i<=n;++i) {
        const WCHAR c=path[i];
        if (!c || c==L'\\') {
            if (i==component || path[i-1]==L'.' || path[i-1]==L' ' ||
                dos_device(path+component,i-component)) return FALSE;
            component=i+1;
        } else if (c<32 || c==L'/' || c==L':' || c==L'*' || c==L'?' ||
                   c==L'"' || c==L'<' || c==L'>' || c==L'|') return FALSE;
    }
    if (path[n-4]!=L'.') return FALSE;
    const WCHAR a=lower(path[n-3]),b=lower(path[n-2]),c=lower(path[n-1]);
    return (a==L'e' && b==L'x' && c==L'e') || (a==L'd' && b==L'l' && c==L'l');
}

struct extractor { struct execute_icon_iface iface; LONG refs; INT index; UINT length; WCHAR path[MAX_PATH]; };
static ULONG WINAPI add(IExtractIconW *iface) { return InterlockedIncrement(&((struct extractor *)iface)->refs); }
static ULONG WINAPI release(IExtractIconW *iface)
{
    const ULONG refs=InterlockedDecrement(&((struct extractor *)iface)->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,iface);
    return refs;
}
static HRESULT WINAPI query(IExtractIconW *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (!guid_equal(id,&iid_unknown) && !guid_equal(id,&iid_extract)) return E_NOINTERFACE;
    add(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI location(IExtractIconW *iface,UINT flags,PWSTR out,UINT capacity,INT *index,UINT *policy)
{
    if (out && capacity) *out=0;
    if (index) *index=0;
    if (policy) *policy=0;
    if (!out || !index) return E_POINTER;
    if (flags) return E_NOTIMPL; /* No async, shortcut, fallback or open icon policy. */
    const struct extractor *e=(const struct extractor *)iface;
    if (capacity<=e->length) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    for (UINT i=0;i<=e->length;++i) out[i]=e->path[i];
    *index=e->index;
    if (policy) *policy=GIL_DONTCACHE;
    return S_OK;
}
static BOOL same_source(const struct extractor *e,PCWSTR path,UINT index)
{
    if (index!=(UINT)e->index || path_chars(path)!=e->length) return FALSE;
    for (UINT i=0;i<e->length;++i) if (path[i]!=e->path[i]) return FALSE;
    return TRUE;
}
static HRESULT WINAPI extract(IExtractIconW *iface,PCWSTR path,UINT index,HICON *large,HICON *small,UINT sizes)
{
    if (large) *large=NULL;
    if (small) *small=NULL;
    const struct extractor *e=(const struct extractor *)iface;
    if (!same_source(e,path,index)) return E_INVALIDARG;
    if ((!large && !small) || (large && LOWORD(sizes)!=32) || (small && HIWORD(sizes)!=16))
        return E_NOTIMPL;
    const HRESULT status=verified_frames(e->path,e->index,0,NULL);
    /* As documented for IExtractIconW, caller may extract from the now
     * verified (physical PE path, signed icon selector). No HICON here. */
    return SUCCEEDED(status) ? S_FALSE : status;
}
static const struct execute_icon_vtable vtable={query,add,release,location,extract};

HRESULT execute_pe_icon_extractor(PCWSTR path,INT index,IExtractIconW **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    const UINT n=path_chars(path);
    if (!admitted_path(path,n) || index==-1 || index>65535 || index<-65535)
        return E_INVALIDARG;
    const HRESULT hr=verified_frames(path,index,0,NULL);
    if (FAILED(hr)) return hr;
    struct extractor *e=HeapAlloc(GetProcessHeap(),0,sizeof(*e));
    if (!e) return E_OUTOFMEMORY;
    e->iface.vtable=&vtable;
    e->refs=1;e->index=index;e->length=n;
    for (UINT i=0;i<=n;++i) e->path[i]=path[i];
    *out=(IExtractIconW *)&e->iface;
    return S_OK;
}

HRESULT execute_pe_icon_decode(IExtractIconW *iface,PCWSTR path,INT index,UINT edge,
                               BYTE *pixels,SIZE_T bytes)
{
    if (!iface || icon_methods(iface)!=&vtable || !pixels || (edge!=16 && edge!=32) || bytes!=edge*edge*4 ||
        !same_source((const struct extractor *)iface,path,(UINT)index)) return E_INVALIDARG;
    return verified_frames(path,index,edge,pixels);
}

HRESULT execute_pe_icon_decode_pair_path(PCWSTR path,INT index,struct execute_icon_pair *out)
{
    if (!out) return E_POINTER;
    if (!admitted_path(path,path_chars(path)) || index==-1 || index>65535 || index<-65535)
        return E_INVALIDARG;

    struct snapshot file;
    HRESULT hr=open_snapshot(path,&file);
    if (FAILED(hr)) return hr;

    const HANDLE heap=GetProcessHeap();
    struct icon_group group;
    hr=get_group(&file,index,&group);
    if (SUCCEEDED(hr)) {
        struct execute_icon_pair *scratch=HeapAlloc(heap,0,sizeof(*scratch));
        if (!scratch) hr=E_OUTOFMEMORY;
        else {
            hr=get_frame(&group,16,scratch->small,&scratch->small_source);
            if (SUCCEEDED(hr)) hr=get_frame(&group,32,scratch->large,&scratch->large_source);
            if (SUCCEEDED(hr)) {
                scratch->group_id=group.id;
                scratch->group_language=group.group.language;
                for (SIZE_T i=0;i<sizeof(*scratch);++i) ((BYTE *)out)[i]=((const BYTE *)scratch)[i];
            }
            HeapFree(heap,0,scratch);
        }
    }
    HeapFree(heap,0,file.data);
    return hr;
}

HRESULT execute_pe_icon_decode_pair(IExtractIconW *iface,PCWSTR path,INT index,
                                    struct execute_icon_pair *out)
{
    if (!out) return E_POINTER;
    if (!iface || icon_methods(iface)!=&vtable ||
        !same_source((const struct extractor *)iface,path,(UINT)index)) return E_INVALIDARG;
    return execute_pe_icon_decode_pair_path(path,index,out);
}
