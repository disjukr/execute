#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID persist_id={0x1ac3d9f0,0x175c,0x11d1,{0x95,0xbe,0,0x60,0x97,0x97,0xea,0x4f}};
static const IID unsupported={0xdef0def0,0,0,{0}};
static IShellFolder model,*chosen;
static ULONG refs=1,reads;
static IBindCtx context;
static const BYTE root_pidl[]={0,0},one_child[]={4,0,0x81,0x90,0,0},invalid[]={1,0,0,0};
static HRESULT outcome;

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)
static HRESULT WINAPI read_options(IBindCtx *actual,BIND_OPTS *options)
{
    CHECK(actual==&context && options && options->cbStruct==sizeof(*options),90);
    options->grfFlags=BIND_JUSTTESTEXISTENCE;
    ++reads;
    return S_OK;
}
static IBindCtxVtbl ctx_vtbl={.GetBindOptions=read_options};
static IBindCtx context={&ctx_vtbl};
static ULONG WINAPI add(IShellFolder *self) { CHECK(self==&model,91); return ++refs; }
static ULONG WINAPI drop(IShellFolder *self) { CHECK(self==&model,92); return --refs; }
static HRESULT WINAPI query(IShellFolder *self,REFIID iid,void **out)
{
    CHECK(self==&model && out,93);
    *out=NULL;
    if (iid!=&unknown_id && iid!=&folder_id) return E_NOINTERFACE;
    add(self);
    *out=self;
    return S_OK;
}
static HRESULT WINAPI bind_model(IShellFolder *self,PCUIDLIST_RELATIVE pidl,IBindCtx *ctx,REFIID iid,void **out)
{
    CHECK(self==&model && pidl==(void *)one_child && ctx==&context && iid==&folder_id && out,94);
    BIND_OPTS options={.cbStruct=sizeof(options)};
    CHECK(IBindCtx_GetBindOptions(ctx,&options)==S_OK && options.grfFlags==BIND_JUSTTESTEXISTENCE,95);
    if (outcome!=S_OK) return outcome;
    return IShellFolder_QueryInterface(chosen,iid,out);
}
static IShellFolderVtbl model_vtbl={.QueryInterface=query,.AddRef=add,.Release=drop,.BindToObject=bind_model};
static IShellFolder model={&model_vtbl};

static PCIDLIST_ABSOLUTE parse(LPCWSTR path)
{
    PIDLIST_ABSOLUTE result=NULL;
    CHECK(SHParseDisplayName(path,NULL,&result,0,NULL)==S_OK && result,30);
    return result;
}
static void physical(void)
{
    PCIDLIST_ABSOLUTE absolute=parse(L"C:\\Workspace\\Projects");
    PCIDLIST_ABSOLUTE file=parse(L"C:\\Workspace\\Note.txt");
    PCIDLIST_ABSOLUTE denied=parse(L"C:\\Workspace\\Denied");
    IShellFolder *parent=NULL,*child=NULL;
    CHECK(SHBindToObject(NULL,(PCUIDLIST_RELATIVE)absolute,NULL,&folder_id,(void **)&parent)==S_OK && parent,31);
    WCHAR sub[]=L"資料";
    PIDLIST_RELATIVE relative=NULL;
    CHECK(IShellFolder_ParseDisplayName(parent,NULL,NULL,sub,NULL,&relative,NULL)==S_OK &&
          relative && ILGetNext(relative) && !ILGetNext(relative)->mkid.cb,32);
    IPersistFolder2 *persist=NULL;
    CHECK(SHBindToObject(parent,relative,NULL,&persist_id,(void **)&persist)==S_OK && persist,33);
    PIDLIST_ABSOLUTE child_id=NULL;
    CHECK(IPersistFolder2_GetCurFolder(persist,&child_id)==S_OK && child_id,34);
    WCHAR path[MAX_PATH];
    CHECK(SHGetPathFromIDListW(child_id,path),35);
    const WCHAR *expected=L"C:\\Workspace\\Projects\\資料";
    for (UINT i=0;;++i) {
        CHECK(path[i]==expected[i],36);
        if (!expected[i]) break;
    }
    ILFree((PIDLIST_RELATIVE)child_id);
    CHECK(IPersistFolder2_Release(persist)==0,37);
    CHECK(SHBindToObject(parent,relative,&context,&folder_id,(void **)&child)==E_NOTIMPL && !child,38);
    CHECK(SHBindToObject(NULL,relative,NULL,&folder_id,(void **)&child)==HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) && !child,39);
    CHECK(SHBindToObject(NULL,(PCUIDLIST_RELATIVE)file,NULL,&folder_id,(void **)&child)
          ==HRESULT_FROM_WIN32(ERROR_DIRECTORY) && !child,40);
    CHECK(SHBindToObject(NULL,(PCUIDLIST_RELATIVE)denied,NULL,&folder_id,(void **)&child)==E_ACCESSDENIED && !child,41);
    CHECK(SHBindToObject(NULL,(PCUIDLIST_RELATIVE)absolute,NULL,&unsupported,(void **)&child)==E_NOINTERFACE &&
          !child && IShellFolder_Release(parent)==0,42);
    ILFree(relative);
    ILFree((PIDLIST_RELATIVE)absolute);
    ILFree((PIDLIST_RELATIVE)file);
    ILFree((PIDLIST_RELATIVE)denied);
}

void start(void)
{
    IShellFolder *out=(void *)1;
    CHECK(SHBindToObject(NULL,NULL,NULL,&folder_id,(void **)&out)==E_INVALIDARG && !out,1);
    CHECK(SHBindToObject(NULL,(void *)root_pidl,NULL,&folder_id,NULL)==E_INVALIDARG &&
          SHBindToObject(&model,(void *)invalid,NULL,&folder_id,(void **)&out)==E_INVALIDARG && !out,2);
    CHECK(SHGetDesktopFolder(&chosen)==S_OK && chosen,3);
    CHECK(SHBindToObject(NULL,(void *)root_pidl,NULL,&folder_id,(void **)&out)==S_OK &&
          out==chosen && IShellFolder_Release(out)==2,4);
    CHECK(SHBindToObject(&model,(void *)root_pidl,&context,&folder_id,(void **)&out)==S_OK &&
          out==&model && IShellFolder_Release(out)==1 && !reads,5);
    CHECK(SHBindToObject(&model,(void *)one_child,&context,&folder_id,(void **)&out)==S_OK &&
          out==chosen && IShellFolder_Release(out)==2 && reads==1,6);
    outcome=E_ACCESSDENIED;
    CHECK(SHBindToObject(&model,(void *)one_child,&context,&folder_id,(void **)&out)==E_ACCESSDENIED &&
          !out && reads==2,7);
    outcome=S_FALSE;
    CHECK(SHBindToObject(&model,(void *)one_child,&context,&folder_id,(void **)&out)==E_UNEXPECTED &&
          !out && reads==3,8);
    CHECK(refs==1 && IShellFolder_Release(chosen)==1,9);
    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]==L'1') physical();
    ExitProcess(42);
}
