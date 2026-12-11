/* Launch catalog wire format. See stageWinRtPackageCatalog in package-classes.mjs. */
enum { PACKAGE_CATALOG_VERSION=1, PACKAGE_CATALOG_LIMIT=2*1024*1024, PACKAGE_CLASS_LIMIT=16384 };
#define PACKAGE_CATALOG_MAGIC 0x43525745u
static const HRESULT package_already_installed=HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);

C_ASSERT(sizeof(WCHAR)==2);

struct wire_text {
    const WCHAR *value;
    unsigned chars;
};
struct package_class {
    struct wire_text name, package, path;
    unsigned model;
};
struct package_catalog {
    BYTE *bytes;
    unsigned count;
    struct package_class class[];
};
static struct package_catalog * volatile installed_catalog;

static int compare_strings(struct wire_text a,struct wire_text b,BOOL ignore_case)
{
    for (unsigned i=0;i<a.chars && i<b.chars;++i) {
        WCHAR ac=a.value[i],bc=b.value[i];
        if (ignore_case) {
            if (ac>=L'A' && ac<=L'Z') ac+=L'a'-L'A';
            if (bc>=L'A' && bc<=L'Z') bc+=L'a'-L'A';
        }
        if (ac!=bc) return ac<bc ? -1 : 1;
    }
    return a.chars<b.chars ? -1 : a.chars!=b.chars;
}
static unsigned read32le(const BYTE *p)
{
    return (unsigned)p[0] | (unsigned)p[1]<<8 | (unsigned)p[2]<<16 | (unsigned)p[3]<<24;
}
static BOOL read16le(const BYTE **p,const BYTE *end,unsigned *out)
{
    if (end-*p<2) return FALSE;
    *out=(unsigned)(*p)[0] | (unsigned)(*p)[1]<<8;
    *p+=2;
    return TRUE;
}
static BOOL read_text(const BYTE **p,const BYTE *end,struct wire_text *out,unsigned cap)
{
    unsigned count;
    if (!read16le(p,end,&count) || !count || count>cap || (size_t)(end-*p)<(count+1)*sizeof(WCHAR))
        return FALSE;
    const WCHAR *v=(const WCHAR *)*p;
    if (v[count]) return FALSE;
    for (unsigned i=0;i<count;++i) if (!v[i]) return FALSE;
    *out=(struct wire_text){v,count};
    *p+=(count+1)*sizeof(WCHAR);
    return TRUE;
}
static WCHAR ascii_lower(WCHAR ch) { return ch>=L'A' && ch<=L'Z' ? ch+32 : ch; }
static BOOL equals_device_prefix(const WCHAR *s,unsigned n,const WCHAR *reference,unsigned length)
{
    if (n!=length) return FALSE;
    for (unsigned i=0;i<n;++i) if (ascii_lower(s[i])!=reference[i]) return FALSE;
    return TRUE;
}
static BOOL safe_component(const WCHAR *s,unsigned n)
{
    if (!n || n>255 || s[0]==L' ' || s[n-1]==L' ' || s[n-1]==L'.') return FALSE;
    unsigned base=0;
    while (base<n && s[base]!=L'.' && s[base]!=L' ') ++base;
    if (equals_device_prefix(s,base,L"con",3) || equals_device_prefix(s,base,L"prn",3) ||
        equals_device_prefix(s,base,L"aux",3) || equals_device_prefix(s,base,L"nul",3) ||
        equals_device_prefix(s,base,L"conin$",6) || equals_device_prefix(s,base,L"conout$",7)) return FALSE;
    if (base==4 &&
        (equals_device_prefix(s,3,L"com",3) || equals_device_prefix(s,3,L"lpt",3)) &&
        ((s[3]>=L'1' && s[3]<=L'9') || s[3]==0xb9 || s[3]==0xb2 || s[3]==0xb3)) return FALSE;
    return TRUE;
}
static BOOL exact_windows_path(struct wire_text t,BOOL dll)
{
    const WCHAR *v=t.value;
    unsigned n=t.chars;
    if (n<8 || n>=MAX_PATH || ascii_lower(v[0])<L'a' || ascii_lower(v[0])>L'z' ||
        v[1]!=L':' || v[2]!=L'\\' || v[n-4]!=L'.') return FALSE;
    const WCHAR *ext=dll?L"dll":L"exe";
    for (unsigned i=0;i<3;++i) if (ascii_lower(v[n-3+i])!=ext[i]) return FALSE;
    unsigned start=3;
    for (unsigned i=3;i<n;++i) {
        WCHAR c=v[i];
        if (c==L'\\') {
            if (!safe_component(v+start,i-start)) return FALSE;
            start=i+1;
        } else if (c<32 || c==127 || c==L'/' || c==L':' || c==L'<' || c==L'>' ||
                   c==L'|' || c==L'?' || c==L'*' || c==L'"' || c==L'%') return FALSE;
    }
    return safe_component(v+start,n-start);
}
static BOOL exact_class_id(struct wire_text t)
{
    if (t.value[0]==L'.' || t.value[0]==L' ' || t.value[t.chars-1]==L'.' || t.value[t.chars-1]==L' ')
        return FALSE;
    for (unsigned i=0;i<t.chars;++i) {
        WCHAR c=t.value[i];
        if (c<32 || c==127 || c==L'/' || c==L'\\' || c==L':' || c==L'<' ||
            c==L'>' || c==L'|' || c==L'?' || c==L'*' || c==L'"') return FALSE;
    }
    return TRUE;
}
static BOOL package_full_name_fields(struct wire_text t)
{
    unsigned separators=0,last=0;
    for (unsigned i=0;i<t.chars;++i) {
        WCHAR c=ascii_lower(t.value[i]);
        if (c==L'_') { ++separators; last=i; }
        else if ((c<L'a' || c>L'z') && (c<L'0' || c>L'9') && c!=L'.' && c!=L'-' && c!=L'~')
            return FALSE;
    }
    return separators==4 && t.chars-last==14;
}

static struct package_catalog *current_package_catalog(void)
{
    return InterlockedCompareExchangePointer((void * volatile *)&installed_catalog,NULL,NULL);
}

/* This private fixture method gives no extra file authority to the calling
 * guest. The embedding owns and scopes the file provider; there is no claim
 * that a caller-supplied package identity represents an OS registration. */
HRESULT WINAPI ExecuteInstallWinRtPackageCatalog(const void *input, UINT32 size)
{
    if (!input || size<20 || size>PACKAGE_CATALOG_LIMIT || size%2) return E_INVALIDARG;
    if (current_package_catalog()) return package_already_installed;
    BYTE *bytes=string_alloc(size);
    if (!bytes) return E_OUTOFMEMORY;
    string_copy(bytes,input,size);
    const BYTE *p=bytes+16,*end=bytes+size;
    struct package_catalog *table=NULL;
    HRESULT status=E_INVALIDARG;
    unsigned count=read32le(bytes+12);
    if (read32le(bytes)!=PACKAGE_CATALOG_MAGIC || read32le(bytes+4)!=PACKAGE_CATALOG_VERSION ||
        read32le(bytes+8)!=size || count>PACKAGE_CLASS_LIMIT) goto fail;
    struct wire_text owner;
    if (!read_text(&p,end,&owner,MAX_PATH-1) || !exact_windows_path(owner,FALSE)) goto fail;
    WCHAR image[MAX_PATH];
    unsigned length=GetModuleFileNameW(NULL,image,MAX_PATH);
    if (!length || length>=MAX_PATH || compare_strings(owner,(struct wire_text){image,length},TRUE)) {
        status=E_ACCESSDENIED;
        goto fail;
    }
    if (count>(size_t)(end-p)/20) goto fail;
    table=string_alloc(offsetof(struct package_catalog,class)+count*sizeof(struct package_class));
    if (!table) {
        status=E_OUTOFMEMORY;
        goto fail;
    }
    table->bytes=bytes;
    table->count=count;
    for (unsigned i=0;i<count;++i) {
        struct package_class *row=&table->class[i];
        if (!read16le(&p,end,&row->model) || row->model>2 ||
            !read_text(&p,end,&row->name,255) || !exact_class_id(row->name) ||
            !read_text(&p,end,&row->package,511) || !package_full_name_fields(row->package) ||
            !read_text(&p,end,&row->path,MAX_PATH-1) || !exact_windows_path(row->path,TRUE) ||
            (i && compare_strings(table->class[i-1].name,row->name,FALSE)>=0))
            goto fail;
    }
    if (p!=end) goto fail;
    if (InterlockedCompareExchangePointer((void * volatile *)&installed_catalog,table,NULL)==NULL)
        return S_OK;
    status=package_already_installed;
fail:
    if (table) string_free(table);
    string_free(bytes);
    return status;
}

static HRESULT lookup_package_class(struct package_catalog *snapshot,HSTRING id,uintptr_t apartment,
                                    const WCHAR **path)
{
    struct wire_text request;
    request.value=WindowsGetStringRawBuffer(id,&request.chars);
    if (!request.chars || request.chars>255) return REGDB_E_CLASSNOTREG;
    for (unsigned i=0;i<request.chars;++i) if (!request.value[i]) return E_INVALIDARG;
    unsigned left=0,right=snapshot->count;
    while (left<right) {
        unsigned mid=left+(right-left)/2;
        const struct package_class *row=&snapshot->class[mid];
        int order=compare_strings(request,row->name,FALSE);
        if (order<0) right=mid;
        else if (order>0) left=mid+1;
        else {
            if (row->model && row->model!=1+(apartment&1)) return E_NOTIMPL;
            *path=row->path.value;
            return S_OK;
        }
    }
    return REGDB_E_CLASSNOTREG;
}
