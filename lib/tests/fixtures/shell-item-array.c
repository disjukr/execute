#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const GUID iid_array = {0xb63ea76d,0x1f85,0x456f,{0xa1,0x9c,0x48,0x15,0x9e,0xfa,0x85,0x8b}};
static const GUID iid_unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
__declspec(dllimport) HRESULT WINAPI SHCreateShellItemArrayFromDataObject(IDataObject *,REFIID,void **);

enum medium_mode { DIRECT, WRAPPED, ANSI, BAD_TYPE, BAD_OFFSET, TRUNCATED, EMPTY, NO_FORMAT, MISSING };
static enum medium_mode mode;
static HGLOBAL last_global;
static ULONG owned;
static unsigned custom_releases, gets;

static HRESULT WINAPI release_query(IUnknown *self,REFIID id,void **out)
{
    *out=NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI release_add(IUnknown *self) { return ++owned; }
static ULONG WINAPI release_release(IUnknown *self)
{
    if (!--owned) {
        ++custom_releases;
        if (last_global && (GlobalUnlock(last_global) || GetLastError()!=ERROR_NOT_LOCKED ||
                            GlobalFree(last_global))) ExitProcess(51);
    }
    return owned;
}
static IUnknownVtbl release_vtable = {release_query,release_add,release_release};
static IUnknown custom = {&release_vtable};

static HRESULT WINAPI get_data(IDataObject *self,FORMATETC *format,STGMEDIUM *output)
{
    ++gets;
    if (format->ptd || format->dwAspect!=DVASPECT_CONTENT ||
        format->lindex!=-1 || format->tymed!=TYMED_HGLOBAL) ExitProcess(52);
    if (mode==NO_FORMAT && (format->cfFormat==CF_HDROP || format->cfFormat>=0xc000))
        return DV_E_FORMATETC;
    if (format->cfFormat!=CF_HDROP) ExitProcess(52);
    if (mode==BAD_TYPE) {
        output->tymed=TYMED_NULL;
        last_global=NULL;
        owned=1;
        output->pUnkForRelease=&custom;
        return S_OK;
    }

    static const WCHAR names[] = L"C:\\Tools\\日本.ExE\0C:\\Tools\0";
    static const WCHAR missing[] = L"C:\\Tools\\日本.ExE\0C:\\Tools\\missing.exe\0";
    static const WCHAR empty[] = L"\0";
    static const char ansi[] = "C:\\Tools\\ascii.txt\0C:\\Tools\0";
    const void *text = names;
    SIZE_T bytes = sizeof(names);
    if (mode==TRUNCATED) bytes-=sizeof(WCHAR);
    if (mode==MISSING) {text=missing;bytes=sizeof(missing);}
    if (mode==EMPTY) {text=empty;bytes=sizeof(empty);}
    if (mode==ANSI) {text=ansi;bytes=sizeof(ansi);}
    last_global=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+bytes);
    DROPFILES *drop=GlobalLock(last_global);
    if (!drop) ExitProcess(53);
    drop->pFiles=mode==BAD_OFFSET ? sizeof(*drop)-2 : sizeof(*drop);
    drop->fWide=mode!=ANSI;
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)(drop+1))[i]=((const BYTE *)text)[i];
    GlobalUnlock(last_global);
    output->tymed=TYMED_HGLOBAL;
    output->hGlobal=last_global;
    output->pUnkForRelease=NULL;
    if (mode==WRAPPED) {
        owned=1;
        output->pUnkForRelease=&custom;
    }
    return S_OK;
}
static IDataObjectVtbl data_vtable={.GetData=get_data};
static IDataObject data={&data_vtable};

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    do {if (*a!=*b++) return FALSE;} while (*a++);
    return TRUE;
}
static BOOL item_has_name(IShellItem *item,LPCWSTR expected)
{
    LPWSTR actual=NULL;
    BOOL same_path=IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&actual)==S_OK && actual && same(actual,expected);
    if (actual && !HeapFree(GetProcessHeap(),0,actual)) ExitProcess(54);
    return same_path;
}

static void acquire(enum medium_mode choice,HRESULT expected,IShellItemArray **array,UINT error)
{
    mode=choice;
    unsigned gets_before=gets, custom_before=custom_releases;
    *array=(IShellItemArray *)(UINT_PTR)1;
    HRESULT status=SHCreateShellItemArrayFromDataObject(&data,&iid_array,(void **)array);
    if (status!=expected || (*array!=NULL)!=SUCCEEDED(expected) || (gets!=gets_before+1 && !(choice==NO_FORMAT && gets==gets_before+2)) ||
        owned || (choice!=NO_FORMAT && last_global && GlobalSize(last_global)) ||
        custom_releases!=custom_before+(choice==WRAPPED || choice==BAD_TYPE)) ExitProcess(error);
}

enum cida_mode { CIDA_REVERSED, CIDA_DESKTOP, CIDA_OVERLAP, CIDA_BAD_HEADER, CIDA_BAD_OFFSET,
                 CIDA_TRUNCATED, CIDA_VIRTUAL, CIDA_PARENT_FILE, CIDA_EMPTY_CHILD,
                 CIDA_BAD_MEDIUM, CIDA_DENIED };
static enum cida_mode cida_mode;
static UINT cida_format;
static const WCHAR cida_parent_path[]=L"C:\\Tools";
static const WCHAR cida_first_path[]=L"C:\\Tools\\日本.ExE";
static const WCHAR cida_second_path[]=L"C:\\Tools\\Sub\\leaf.txt";
static PIDLIST_ABSOLUTE cida_parent,cida_first,cida_second;
static unsigned cida_attempts;

static UINT pidl_length(PCUIDLIST_RELATIVE pidl)
{
    UINT length=2;
    for (const BYTE *p=(const BYTE *)pidl; p[0] || p[1];) {
        UINT n=p[0] | p[1]<<8;
        length+=n;
        p+=n;
    }
    return length;
}

static void cida_copy(BYTE *out,const BYTE *in,UINT size)
{
    for (UINT i=0;i<size;++i) out[i]=in[i];
}

static HRESULT WINAPI cida_get_data(IDataObject *self,FORMATETC *format,STGMEDIUM *output)
{
    if (format->ptd || format->dwAspect!=DVASPECT_CONTENT ||
        format->lindex!=-1 || format->tymed!=TYMED_HGLOBAL) ExitProcess(60);
    ++cida_attempts;
    if (format->cfFormat==CF_HDROP) {
        if (cida_attempts!=1) ExitProcess(61);
        return cida_mode==CIDA_DENIED ? E_ACCESSDENIED :
               cida_mode==CIDA_DESKTOP ? DV_E_CLIPFORMAT : DV_E_FORMATETC;
    }
    if (format->cfFormat!=cida_format || cida_attempts!=2) ExitProcess(62);
    if (cida_mode==CIDA_BAD_MEDIUM) {
        output->tymed=TYMED_NULL;
        last_global=NULL;
        owned=1;
        output->pUnkForRelease=&custom;
        return S_OK;
    }

    static const BYTE desktop[]={0,0};
    BOOL is_desktop=cida_mode==CIDA_DESKTOP;
    const BYTE *parent=is_desktop ? desktop : (const BYTE *)(cida_mode==CIDA_PARENT_FILE ? cida_first : cida_parent);
    const BYTE *first=(const BYTE *)cida_first;
    const BYTE *second=(const BYTE *)cida_second;
    if (!is_desktop) {
        UINT prefix=pidl_length(cida_parent)-2;
        first+=prefix;
        second+=prefix;
    }
    UINT parent_size=pidl_length((PCUIDLIST_RELATIVE)parent);
    UINT first_size=pidl_length((PCUIDLIST_RELATIVE)first);
    UINT second_size=pidl_length((PCUIDLIST_RELATIVE)second);
    UINT header=4*4;
    UINT exact=header+parent_size+first_size+second_size;
    last_global=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,exact-(cida_mode==CIDA_TRUNCATED));
    BYTE *bytes=GlobalLock(last_global);
    if (!bytes) ExitProcess(63);
    DWORD *table=(DWORD *)bytes;
    table[0]=cida_mode==CIDA_BAD_HEADER ? 0xffffffffu : 2;
    table[1]=header;
    table[2]=header+parent_size+second_size; /* Child order differs from storage order. */
    table[3]=header+parent_size;
    cida_copy(bytes+table[1],parent,parent_size);
    cida_copy(bytes+table[2],first,first_size-(cida_mode==CIDA_TRUNCATED));
    cida_copy(bytes+table[3],second,second_size);
    if (cida_mode==CIDA_OVERLAP) table[2]=table[3]+2;
    if (cida_mode==CIDA_BAD_OFFSET) table[1]=sizeof(DWORD)*3;
    if (cida_mode==CIDA_VIRTUAL) bytes[table[1]+2]=0x77;
    if (cida_mode==CIDA_EMPTY_CHILD) bytes[table[2]]=bytes[table[2]+1]=0;
    GlobalUnlock(last_global);
    output->tymed=TYMED_HGLOBAL;
    output->hGlobal=last_global;
    output->pUnkForRelease=NULL;
    if (cida_mode==CIDA_REVERSED) {
        owned=1;
        output->pUnkForRelease=&custom;
    }
    return S_OK;
}

static IDataObjectVtbl cida_vtable={.GetData=cida_get_data};
static IDataObject cida_data={&cida_vtable};

static void check_cida(enum cida_mode choice,HRESULT expected,BOOL success,UINT error)
{
    cida_mode=choice;
    cida_attempts=0;
    last_global=NULL;
    unsigned released=custom_releases;
    IShellItemArray *array=(void *)(UINT_PTR)1;
    HRESULT status=SHCreateShellItemArrayFromDataObject(&cida_data,&iid_array,(void **)&array);
    if (status!=expected || (array!=NULL)!=success ||
        cida_attempts!=(choice==CIDA_DENIED ? 1 : 2) || owned ||
        (last_global && GlobalSize(last_global)) ||
        custom_releases!=released+(choice==CIDA_REVERSED || choice==CIDA_BAD_MEDIUM))
        ExitProcess(error);
    if (success) {
        DWORD count; IShellItem *first,*second;
        if (IShellItemArray_GetCount(array,&count)!=S_OK || count!=2 ||
            IShellItemArray_GetItemAt(array,0,&first)!=S_OK || !item_has_name(first,cida_first_path) ||
            IShellItemArray_GetItemAt(array,1,&second)!=S_OK || !item_has_name(second,cida_second_path) ||
            IShellItem_Release(first)!=1 || IShellItem_Release(second)!=1 ||
            IShellItemArray_Release(array)!=0) ExitProcess(error+1);
    }
}

static void run_cida(void)
{
    HMODULE user=LoadLibraryW(L"user32.dll");
    typedef UINT (WINAPI *reg_fn)(LPCWSTR);
    reg_fn reg=(reg_fn)GetProcAddress(user,"RegisterClipboardFormatW");
    if (!reg) ExitProcess(64);
    UINT other=reg(L"Test prior named format");
    cida_format=reg(L"shell idLIST array");
    if (other<0xc000 || cida_format<0xc000 || other==cida_format) ExitProcess(65);
    if (SHParseDisplayName(cida_parent_path,NULL,&cida_parent,0,NULL)!=S_OK ||
        SHParseDisplayName(cida_first_path,NULL,&cida_first,0,NULL)!=S_OK ||
        SHParseDisplayName(cida_second_path,NULL,&cida_second,0,NULL)!=S_OK) ExitProcess(66);
    check_cida(CIDA_REVERSED,S_OK,TRUE,67);
    check_cida(CIDA_DESKTOP,S_OK,TRUE,69);
    check_cida(CIDA_OVERLAP,DV_E_FORMATETC,FALSE,71);
    check_cida(CIDA_BAD_HEADER,DV_E_FORMATETC,FALSE,72);
    check_cida(CIDA_BAD_OFFSET,DV_E_FORMATETC,FALSE,73);
    check_cida(CIDA_TRUNCATED,DV_E_FORMATETC,FALSE,74);
    check_cida(CIDA_VIRTUAL,HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED),FALSE,75);
    check_cida(CIDA_PARENT_FILE,HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED),FALSE,76);
    check_cida(CIDA_EMPTY_CHILD,HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED),FALSE,77);
    check_cida(CIDA_BAD_MEDIUM,DV_E_TYMED,FALSE,78);
    check_cida(CIDA_DENIED,E_ACCESSDENIED,FALSE,79);
    if (!HeapFree(GetProcessHeap(),0,cida_parent) || !HeapFree(GetProcessHeap(),0,cida_first) ||
        !HeapFree(GetProcessHeap(),0,cida_second)) ExitProcess(80);
    ExitProcess(42);
}

void start(void)
{
    IShellItemArray *array;
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    if (command[-1]==L'3') run_cida();
    if (command[-1]==L'0') {
        acquire(WRAPPED,E_NOTIMPL,&array,1);
        acquire(BAD_OFFSET,DV_E_FORMATETC,&array,2);
        acquire(TRUNCATED,DV_E_FORMATETC,&array,3);
        acquire(EMPTY,DV_E_FORMATETC,&array,4);
        acquire(NO_FORMAT,DV_E_FORMATETC,&array,5);
        acquire(BAD_TYPE,DV_E_TYMED,&array,6);
        ExitProcess(42);
    }

    acquire(DIRECT,S_OK,&array,7);
    DWORD count=0;
    IUnknown *identity;
    if (IShellItemArray_QueryInterface(array,&iid_unknown,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)array || IUnknown_Release(identity)!=1 ||
        IShellItemArray_GetCount(array,&count)!=S_OK || count!=2) ExitProcess(8);

    SFGAOF mask=SFGAO_FILESYSTEM|SFGAO_FOLDER, flags=0;
    if (IShellItemArray_GetAttributes(array,SIATTRIBFLAGS_AND,mask,&flags)!=S_FALSE || flags!=SFGAO_FILESYSTEM ||
        IShellItemArray_GetAttributes(array,SIATTRIBFLAGS_OR,mask,&flags)!=S_OK || flags!=mask)
        ExitProcess(9);

    IShellItem *first=NULL, *second=(IShellItem *)(UINT_PTR)1;
    if (IShellItemArray_GetItemAt(array,0,&first)!=S_OK ||
        !item_has_name(first,L"C:\\Tools\\日本.ExE") || IShellItem_Release(first)!=1 ||
        IShellItemArray_GetItemAt(array,2,&second)!=E_FAIL || second) ExitProcess(10);

    IEnumShellItems *items=NULL,*clone=NULL;
    if (IShellItemArray_EnumItems(array,&items)!=S_OK || IShellItemArray_Release(array)!=1 ||
        IEnumShellItems_Skip(items,1)!=S_OK || IEnumShellItems_Clone(items,&clone)!=S_OK)
        ExitProcess(11);
    ULONG fetched=99;
    IShellItem *output[2]={0};
    if (IEnumShellItems_Next(items,2,output,&fetched)!=S_FALSE || fetched!=1 || output[1] ||
        !item_has_name(output[0],L"C:\\Tools") || IShellItem_Release(output[0])!=1 ||
        IEnumShellItems_Next(clone,1,&second,NULL)!=S_OK || !item_has_name(second,L"C:\\Tools") ||
        IShellItem_Release(second)!=1 || IEnumShellItems_Skip(clone,1)!=S_FALSE ||
        IEnumShellItems_Reset(clone)!=S_OK || IEnumShellItems_Next(clone,2,output,&fetched)!=S_OK || fetched!=2 ||
        !item_has_name(output[0],L"C:\\Tools\\日本.ExE") || !item_has_name(output[1],L"C:\\Tools") ||
        IShellItem_Release(output[0])!=1 || IShellItem_Release(output[1])!=1 ||
        IEnumShellItems_Release(clone)!=0 || IEnumShellItems_Release(items)!=0)
        ExitProcess(12);

    acquire(WRAPPED,S_OK,&array,13);
    if (IShellItemArray_Release(array)!=0) ExitProcess(14);
    acquire(ANSI,S_OK,&array,15);
    if (IShellItemArray_GetItemAt(array,0,&first)!=S_OK || !item_has_name(first,L"C:\\Tools\\ascii.txt") ||
        IShellItem_Release(first)!=1 || IShellItemArray_Release(array)!=0) ExitProcess(16);
    acquire(MISSING,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),&array,17);
    ExitProcess(42);
}
