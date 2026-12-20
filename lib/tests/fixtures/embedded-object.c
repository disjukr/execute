/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define INITGUID
#define CONST_VTABLE
#define COBJMACROS
#include <windows.h>
#include <ole2.h>

static const GUID cls={0xa81cb122,0x48ea,0x47ee,{0x8a,0xa4,0x01,0x95,0x16,0x80,0x34,0x82}};
static IClassFactory factory;
static IOleObject object;
static IRunnableObject runnable;
static IOleCache cache;
static IPersistStorage persist;
static IOleClientSite site;
static IStorage *storage;
static unsigned references=1,servers=1,order,locks,contained;
static BOOL running,fail_init,fail_cache,format;

static HRESULT object_query(REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1==IID_IUnknown.Data1 || iid->Data1==IID_IOleObject.Data1) *out=&object;
    if (iid->Data1==IID_IRunnableObject.Data1) *out=&runnable;
    if (iid->Data1==IID_IOleCache.Data1) *out=&cache;
    if (iid->Data1==IID_IPersistStorage.Data1) *out=&persist;
    if (!*out) return E_NOINTERFACE;
    references++;
    return S_OK;
}

#define OBJECT_METHODS(type) \
    static HRESULT WINAPI type##_query(type *self,REFIID iid,void **out) { return object_query(iid,out); } \
    static ULONG WINAPI type##_add(type *self) { return ++references; } \
    static ULONG WINAPI type##_drop(type *self) { return --references; }
OBJECT_METHODS(IOleObject)
OBJECT_METHODS(IRunnableObject)
OBJECT_METHODS(IOleCache)
OBJECT_METHODS(IPersistStorage)
#define UNKNOWN(type) .QueryInterface=type##_query,.AddRef=type##_add,.Release=type##_drop

static HRESULT WINAPI factory_query(IClassFactory *self,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1!=IID_IUnknown.Data1 && iid->Data1!=IID_IClassFactory.Data1) return E_NOINTERFACE;
    *out=self;
    servers++;
    return S_OK;
}
static ULONG WINAPI factory_add(IClassFactory *self) { return ++servers; }
static ULONG WINAPI factory_drop(IClassFactory *self) { return --servers; }
static HRESULT WINAPI create(IClassFactory *self,IUnknown *outer,REFIID iid,void **out)
{
    if (outer) return CLASS_E_NOAGGREGATION;
    return object_query(iid,out);
}
static HRESULT WINAPI lock_server(IClassFactory *self,BOOL lock) { return S_OK; }

static HRESULT WINAPI status(IOleObject *self,DWORD aspect,DWORD *flags)
{
    if (aspect!=DVASPECT_CONTENT) ExitProcess(21);
    *flags=format && !fail_init ? OLEMISC_SETCLIENTSITEFIRST : 0;
    order=order*10+1;
    return S_OK;
}

static HRESULT WINAPI init(IPersistStorage *self,IStorage *stg)
{
    STATSTG st;
    if (stg!=storage || IStorage_Stat(stg,&st,STATFLAG_NONAME)!=S_OK || st.clsid.Data1!=cls.Data1)
        ExitProcess(22);
    order=order*10+2;
    return fail_init ? STG_E_ACCESSDENIED : S_OK;
}

static HRESULT WINAPI shutdown_object(IOleObject *self,DWORD flags)
{
    if (flags!=OLECLOSE_NOSAVE) ExitProcess(26);
    running=FALSE;
    order=order*10+6;
    return S_OK;
}

static HRESULT WINAPI client(IOleObject *self,IOleClientSite *value)
{
    if (!value) { order=order*10+7;return S_OK; }
    if (value!=&site) ExitProcess(23);
    order=order*10+3;
    return S_OK;
}

static HRESULT WINAPI run(IRunnableObject *self,IBindCtx *ctx)
{
    if (ctx) ExitProcess(24);
    order=order*10+4;
    running=TRUE;
    return S_OK;
}
static BOOL WINAPI is_running(IRunnableObject *self) { return running; }
static HRESULT WINAPI lock(IRunnableObject *self,BOOL value,BOOL close)
{
    if (value==close) return E_INVALIDARG;
    if (value) locks++; else locks--;
    return S_OK;
}
static HRESULT WINAPI contain(IRunnableObject *self,BOOL value)
{
    contained=value;
    return S_OK;
}
static HRESULT WINAPI prime(IOleCache *self,FORMATETC *entry,DWORD flags,DWORD *cookie)
{
    order=order*10+5;
    if (!entry || entry->cfFormat!=(format ? CF_DIB : 0) || entry->ptd ||
        entry->dwAspect!=DVASPECT_CONTENT || entry->lindex!=-1 ||
        entry->tymed!=(format ? TYMED_HGLOBAL : TYMED_NULL) || flags!=ADVF_PRIMEFIRST) ExitProcess(25);
    *cookie=42;
    return fail_cache ? E_FAIL : S_OK;
}

static HRESULT WINAPI site_query(IOleClientSite *self,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1!=IID_IUnknown.Data1 && iid->Data1!=IID_IOleClientSite.Data1) return E_NOINTERFACE;
    *out=self;
    return S_OK;
}
static ULONG WINAPI site_add(IOleClientSite *self) { return 2; }
static ULONG WINAPI site_drop(IOleClientSite *self) { return 1; }
static HRESULT WINAPI container(IOleClientSite *self,IOleContainer **value) { *value=NULL;return E_NOINTERFACE; }
static const IOleClientSiteVtbl site_vt={.QueryInterface=site_query,.AddRef=site_add,.Release=site_drop,
    .GetContainer=container};

static const IClassFactoryVtbl factory_vt={factory_query,factory_add,factory_drop,create,lock_server};
static const IOleObjectVtbl object_vt={UNKNOWN(IOleObject),.SetClientSite=client,.GetMiscStatus=status,.Close=shutdown_object};
static const IPersistStorageVtbl persist_vt={UNKNOWN(IPersistStorage),.InitNew=init};
static const IRunnableObjectVtbl runnable_vt={UNKNOWN(IRunnableObject),.Run=run,.IsRunning=is_running,
    .LockRunning=lock,.SetContainedObject=contain};
static const IOleCacheVtbl cache_vt={UNKNOWN(IOleCache),.Cache=prime};

static int exercise(void)
{
    DWORD registration;
    ILockBytes *bytes;
    factory.lpVtbl=&factory_vt;
    site.lpVtbl=&site_vt;
    object.lpVtbl=&object_vt;
    runnable.lpVtbl=&runnable_vt;
    persist.lpVtbl=&persist_vt;
    cache.lpVtbl=&cache_vt;
    if (FAILED(OleInitialize(NULL))) return 1;
    if (CoRegisterClassObject(&cls,(IUnknown *)&factory,CLSCTX_INPROC_SERVER,
                              REGCLS_MULTIPLEUSE,&registration)!=S_OK) return 2;
    if (CreateILockBytesOnHGlobal(NULL,TRUE,&bytes)!=S_OK ||
        StgCreateDocfileOnILockBytes(bytes,STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE,0,&storage)!=S_OK)
        return 3;
    ILockBytes_Release(bytes);
    if (OleIsRunning(&object) || OleSetContainedObject((IUnknown *)&object,TRUE)!=S_OK || !contained ||
        OleSetContainedObject((IUnknown *)&object,FALSE)!=S_OK || contained ||
        OleLockRunning((IUnknown *)&object,TRUE,FALSE)!=S_OK || locks!=1 ||
        OleLockRunning((IUnknown *)&object,FALSE,TRUE)!=S_OK || locks || references!=1) return 4;
    IOleObject *out=NULL;
    if (OleCreate(&cls,&IID_IOleObject,1234,NULL,NULL,storage,(void **)&out)!=E_INVALIDARG ||
        OleCreate(&cls,&IID_IOleObject,OLERENDER_FORMAT,NULL,NULL,storage,(void **)&out)!=E_INVALIDARG ||
        OleCreate(&cls,&IID_IOleObject,OLERENDER_NONE,NULL,NULL,NULL,(void **)&out)!=E_INVALIDARG ||
        out || order!=0 || references!=1) return 12;
    HRESULT hr=OleCreate(&cls,&IID_IOleObject,OLERENDER_NONE,NULL,NULL,storage,(void **)&out);
    if (hr!=S_OK || out!=&object || order!=2 || references!=2) return 5;
    IOleObject_Release(out);
    order=0;
    hr=OleCreate(&cls,&IID_IOleObject,OLERENDER_DRAW,NULL,&site,storage,(void **)&out);
    if (hr!=S_OK || out!=&object || order!=12345 || !OleIsRunning(out) || references!=2) return 6;
    IOleObject_Release(out);
    FORMATETC entry={CF_DIB,NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    format=TRUE;order=0;
    hr=OleCreate(&cls,&IID_IOleObject,OLERENDER_FORMAT,&entry,&site,storage,(void **)&out);
    if (hr!=S_OK || out!=&object || order!=13245 || references!=2) return 7;
    IOleObject_Release(out);
    fail_init=TRUE;order=0;
    hr=OleCreate(&cls,&IID_IOleObject,OLERENDER_DRAW,NULL,&site,storage,(void **)&out);
    if (hr!=STG_E_ACCESSDENIED || out || order!=12 || references!=1) return 8;
    fail_init=format=FALSE;fail_cache=TRUE;order=0;
    hr=OleCreate(&cls,&IID_IOleObject,OLERENDER_DRAW,NULL,&site,storage,(void **)&out);
    if (hr!=E_FAIL || out || order!=123456 || references!=1) return 9;
    if (OleRun((IUnknown *)&factory)!=S_OK || OleSetContainedObject((IUnknown *)&factory,TRUE)!=S_OK)
        return 10;
    IStorage_Release(storage);
    if (CoRevokeClassObject(registration)!=S_OK || servers!=1) return 11;
    OleUninitialize();
    return 42;
}

void start(void) { ExitProcess(exercise()); }
