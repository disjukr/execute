#define COBJMACROS
#include <windows.h>
#include <activation.h>
#include <roapi.h>
#include <winstring.h>

#define CHECK(condition,code) do { if (!(condition)) ExitProcess(code); } while (0)

static const IID statics_iid={0x6aca7c92,0xa581,0x4479,{0x9c,0x10,0x75,0x2e,0xff,0x44,0xfd,0x34}};
static const IID operation_iid={0x88c66009,0x12f7,0x58e2,{0x8d,0xbe,0x6e,0xfc,0x62,0x0c,0x85,0xba}};
static const IID info_iid={0x36,0,0,{0xc0,0,0,0,0,0,0,0x46}};

struct statics_vtable {
    IInspectableVtbl base;
    HRESULT (WINAPI *GetTokenSilentlyAsync)(IInspectable *,IInspectable *,IInspectable **);
    void *get_token_with_account,*request_token,*request_token_with_account,*find_account;
    HRESULT (WINAPI *FindAccountProviderAsync)(IInspectable *,HSTRING,IInspectable **);
    HRESULT (WINAPI *FindAccountProviderWithAuthorityAsync)(IInspectable *,HSTRING,HSTRING,IInspectable **);
};

struct operation_vtable {
    IInspectableVtbl base;
    HRESULT (WINAPI *put_Completed)(IInspectable *,IUnknown *);
    HRESULT (WINAPI *get_Completed)(IInspectable *,IUnknown **);
    HRESULT (WINAPI *GetResults)(IInspectable *,IInspectable **);
};

struct info_vtable {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_Id)(IInspectable *,ULONG *);
    HRESULT (WINAPI *get_Status)(IInspectable *,INT32 *);
    HRESULT (WINAPI *get_ErrorCode)(IInspectable *,HRESULT *);
    HRESULT (WINAPI *Cancel)(IInspectable *);
    HRESULT (WINAPI *Close)(IInspectable *);
};

struct completion_handler {
    IUnknown iface;
    ULONG refs;
    unsigned calls;
    IInspectable *expected_operation;
};

static ULONG WINAPI add_ref(IUnknown *self)
{
    return ++((struct completion_handler *)self)->refs;
}

static ULONG WINAPI release(IUnknown *self)
{
    return --((struct completion_handler *)self)->refs;
}

static HRESULT WINAPI query(IUnknown *self,REFIID iid,void **out)
{
    *out=NULL;
    return E_NOINTERFACE;
}

static HRESULT WINAPI invoke(IUnknown *self,IInspectable *operation,INT32 status)
{
    struct completion_handler *handler=(struct completion_handler *)self;
    CHECK(handler->expected_operation==operation && status==1,20);
    const struct operation_vtable *vtbl=(const struct operation_vtable *)operation->lpVtbl;
    IInspectable *provider=operation;
    CHECK(vtbl->GetResults(operation,&provider)==S_OK && !provider,21);
    ++handler->calls;
    return S_OK;
}

static const struct {
    IUnknownVtbl base;
    HRESULT (WINAPI *Invoke)(IUnknown *,IInspectable *,INT32);
} completion_vtable={{query,add_ref,release},invoke};

static ULONG check_operation(IInspectable *operation)
{
    const struct operation_vtable *vtbl=(const struct operation_vtable *)operation->lpVtbl;
    IInspectable *queried=NULL,*info=NULL;
    CHECK(IInspectable_QueryInterface(operation,&operation_iid,(void **)&queried)==S_OK && queried==operation,5);
    IInspectable_Release(queried);
    CHECK(IInspectable_QueryInterface(operation,&info_iid,(void **)&info)==S_OK && info,6);
    CHECK(IInspectable_QueryInterface(info,&operation_iid,(void **)&queried)==S_OK && queried==operation,7);
    IInspectable_Release(queried);
    const struct info_vtable *info_methods=(const struct info_vtable *)info->lpVtbl;
    ULONG id=0;
    INT32 status=-1;
    HRESULT error=E_FAIL;
    CHECK(info_methods->get_Id(info,&id)==S_OK && id,8);
    CHECK(info_methods->get_Status(info,&status)==S_OK && status==1,9);
    CHECK(info_methods->get_ErrorCode(info,&error)==S_OK && error==S_OK,10);

    struct completion_handler handler={{(IUnknownVtbl *)&completion_vtable.base},1,0,operation};
    CHECK(vtbl->put_Completed(operation,&handler.iface)==S_OK && handler.calls==1 && handler.refs==1,11);
    CHECK(vtbl->put_Completed(operation,&handler.iface)==(HRESULT)0x80000018 && handler.calls==1,12);
    CHECK(info_methods->Cancel(info)==S_OK && info_methods->get_Status(info,&status)==S_OK && status==1,13);
    CHECK(info_methods->Close(info)==S_OK && info_methods->Close(info)==S_OK,14);
    IInspectable *provider=operation;
    CHECK(vtbl->GetResults(operation,&provider)==(HRESULT)0x8000000e && !provider,15);
    IInspectable_Release(info);
    IInspectable_Release(operation);
    return id;
}

#include "web-monitor-test.h"

void start(void)
{
    static const WCHAR class_name[]=L"Windows.Security.Authentication.Web.Core.WebAuthenticationCoreManager";
    HSTRING_HEADER class_header,provider_header,authority_header;
    HSTRING name,provider,authority;
    CHECK(RoInitialize(RO_INIT_MULTITHREADED)==S_OK,1);
    CHECK(WindowsCreateStringReference(class_name,ARRAYSIZE(class_name)-1,&class_header,&name)==S_OK &&
          WindowsCreateStringReference(L"https://example.invalid",23,&provider_header,&provider)==S_OK &&
          WindowsCreateStringReference(L"example",7,&authority_header,&authority)==S_OK,2);
    IInspectable *statics=NULL,*first=NULL,*second=NULL;
    CHECK(RoGetActivationFactory(name,&statics_iid,(void **)&statics)==S_OK && statics,3);
    const struct statics_vtable *methods=(const struct statics_vtable *)statics->lpVtbl;
    CHECK(methods->FindAccountProviderAsync(statics,provider,&first)==S_OK && first,4);
    CHECK(methods->FindAccountProviderWithAuthorityAsync(statics,provider,authority,&second)==S_OK &&
          second && second!=first,16);
    CHECK(check_operation(first)!=check_operation(second),17);
    CHECK(methods->FindAccountProviderAsync(statics,provider,NULL)==E_POINTER,18);
    first=statics;
    CHECK(methods->GetTokenSilentlyAsync(statics,NULL,&first)==E_NOTIMPL && !first,19);
    check_web_monitor(statics);
    IInspectable_Release(statics);
    RoUninitialize();
    ExitProcess(0);
}
