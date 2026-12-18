/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <msctf.h>

BOOL WINAPI HasDeferredInputForCoreDispatcher(void);

static const CLSID category_class={0xa4b544a1,0x438d,0x4b41,{0x93,0x25,0x86,0x95,0x23,0xe2,0xd6,0xc7}};
static const CLSID display_class={0x3ce74de4,0x53d3,0x4d74,{0x8b,0x83,0x43,0x1b,0x38,0x28,0xba,0x53}};

#define check(test) do { if (!(test)) ExitProcess(__LINE__); } while (0)
static void create(REFCLSID cls,REFIID iid,void **out)
{
    IClassFactory *factory;
    check(DllGetClassObject(cls,&IID_IClassFactory,(void **)&factory)==S_OK);
    check(IClassFactory_CreateInstance(factory,NULL,iid,out)==S_OK);
    IClassFactory_Release(factory);
    check(DllCanUnloadNow()==S_FALSE);
}

static ITfContext *context;
static TfClientId client;
static ULONG refs=1,edits;
static TfEditCookie last_cookie;

static HRESULT WINAPI session_query(ITfEditSession *iface,REFIID iid,void **out)
{
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_ITfEditSession)) return E_NOINTERFACE;
    *out=iface;
    ITfEditSession_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI session_add(ITfEditSession *iface) { return ++refs; }
static ULONG WINAPI session_release(ITfEditSession *iface) { return --refs; }

static HRESULT WINAPI edit(ITfEditSession *iface,TfEditCookie ec)
{
    ITfRange *range;
    BOOL write;
    last_cookie=ec;
    check(ITfContext_GetStart(context,ec,&range)==S_OK);
    check(ITfContext_InWriteSession(context,client,&write)==S_OK);
    if (!edits++) {
        HRESULT hr;
        check(write);
        check(ITfRange_SetText(range,ec,0,L"\xd55c\xae00\xd83d\xde00",4)==S_OK);
        check(ITfContext_RequestEditSession(context,client,iface,TF_ES_SYNC|TF_ES_READ,&hr)==S_OK && hr==TF_E_SYNCHRONOUS);
        check(ITfContext_RequestEditSession(context,client,iface,TF_ES_ASYNC|TF_ES_READ,&hr)==S_OK && hr==TF_S_ASYNC);
        check(edits==1 && refs>1);
    } else {
        LONG moved;
        ULONG fetched;
        WCHAR text[3];
        check(!write);
        check(ITfRange_SetText(range,ec,0,L"",0)==TF_E_NOLOCK);
        check(ITfRange_ShiftEnd(range,ec,LONG_MAX,&moved,NULL)==S_OK && moved==4);
        check(ITfRange_GetText(range,ec,TF_TF_MOVESTART,text,2,&fetched)==S_OK && fetched==2 &&
              text[0]==0xd55c && text[1]==0xae00);
        check(ITfRange_GetText(range,ec,TF_TF_MOVESTART,text,3,&fetched)==S_OK && fetched==2 &&
              text[0]==0xd83d && text[1]==0xde00);
        check(ITfRange_GetText(range,ec,TF_TF_MOVESTART,text,3,&fetched)==S_OK && !fetched);
    }
    ITfRange_Release(range);
    return S_OK;
}

static void check_properties(TfEditCookie cookie)
{
    static const GUID composing={0xe12ac060,0xaf15,0x11d2,{0xaf,0xc5,0x00,0x10,0x5a,0x27,0x99,0xb5}};
    const GUID *ids[]={&composing,&GUID_PROP_ATTRIBUTE};
    ITfReadOnlyProperty *props;
    IEnumTfRanges *ranges;
    IEnumTfPropertyValue *values;
    ITfRange *range[8];
    TF_PROPERTYVAL pair[2];
    TF_SELECTION selection;
    ULONG fetched;
    LONG moved;
    VARIANT val;
    check(ITfContext_TrackProperties(context,ids,2,NULL,0,&props)==S_OK);
    check(ITfReadOnlyProperty_EnumRanges(props,cookie,&ranges,NULL)==S_OK);
    check(IEnumTfRanges_Next(ranges,8,range,&fetched)==S_FALSE && fetched==1);
    check(ITfReadOnlyProperty_GetValue(props,cookie,range[0],&val)==S_OK && V_VT(&val)==VT_UNKNOWN);
    check(IUnknown_QueryInterface(V_UNKNOWN(&val),&IID_IEnumTfPropertyValue,(void **)&values)==S_OK);
    check(IEnumTfPropertyValue_Next(values,2,pair,NULL)==S_OK);
    check(V_VT(&pair[0].varValue)==VT_I4 && !V_I4(&pair[0].varValue) && V_VT(&pair[1].varValue)==VT_EMPTY);
    IEnumTfPropertyValue_Release(values);
    IUnknown_Release(V_UNKNOWN(&val));
    check(ITfContext_GetSelection(context,cookie,TF_DEFAULT_SELECTION,1,&selection,&fetched)==S_OK && fetched==1);
    check(ITfRange_ShiftStart(selection.range,cookie,-1,&moved,NULL)==S_OK && moved==-1);
    check(ITfRange_SetText(range[0],cookie,0,NULL,0)==S_OK);
    BOOL empty;
    check(ITfRange_IsEmpty(selection.range,cookie,&empty)==S_OK && empty);
    ITfRange_Release(selection.range);
    ITfRange_Release(range[0]);
    IEnumTfRanges_Release(ranges);
    ITfReadOnlyProperty_Release(props);
}

static void check_compartments(ITfThreadMgr *thread,ITfDocumentMgr *doc,ITfContext *ctx)
{
    ITfCompartmentMgr *mgr,*local,*global,*per_context;
    ITfCompartment *value,*other;
    IEnumGUID *ids,*clone;
    IUnknown *identity;
    GUID key;
    VARIANT data={0};
    ULONG fetched;
    check(ITfDocumentMgr_QueryInterface(doc,&IID_ITfCompartmentMgr,(void **)&mgr)==S_OK);
    check(ITfCompartmentMgr_QueryInterface(mgr,&IID_IUnknown,(void **)&identity)==S_OK &&
          identity==(IUnknown *)doc);
    IUnknown_Release(identity);
    check(ITfThreadMgr_QueryInterface(thread,&IID_ITfCompartmentMgr,(void **)&local)==S_OK);
    check(ITfThreadMgr_GetGlobalCompartment(thread,&global)==S_OK && local!=global);
    check(ITfContext_QueryInterface(ctx,&IID_ITfCompartmentMgr,(void **)&per_context)==S_OK);
    check(ITfCompartmentMgr_GetCompartment(mgr,&category_class,&value)==S_OK);
    check(ITfCompartment_GetValue(value,&data)==S_FALSE && V_VT(&data)==VT_EMPTY);
    V_VT(&data)=VT_I4;
    V_I4(&data)=123;
    check(ITfCompartment_SetValue(value,client,&data)==S_OK);
    check(ITfCompartmentMgr_GetCompartment(mgr,&category_class,&other)==S_OK && other==value);
    ITfCompartment_Release(other);
    check(ITfCompartmentMgr_GetCompartment(per_context,&category_class,&other)==S_OK && other!=value);
    check(ITfCompartment_GetValue(other,&data)==S_FALSE && V_VT(&data)==VT_EMPTY);
    ITfCompartment_Release(other);
    check(ITfCompartmentMgr_EnumCompartments(mgr,&ids)==S_OK);
    check(ITfCompartmentMgr_ClearCompartment(mgr,client+1,&category_class)==E_UNEXPECTED);
    check(ITfCompartmentMgr_ClearCompartment(mgr,client,&category_class)==S_OK);
    check(ITfCompartment_GetValue(value,&data)==S_OK && V_VT(&data)==VT_I4 && V_I4(&data)==123);
    check(ITfCompartment_SetValue(value,client,&data)==S_OK);
    ITfCompartment_Release(value);
    check(IEnumGUID_Clone(ids,&clone)==S_OK);
    check(IEnumGUID_Skip(ids,2)==S_FALSE && IEnumGUID_Next(ids,1,&key,&fetched)==S_FALSE && !fetched);
    check(IEnumGUID_Next(clone,1,&key,&fetched)==S_OK && fetched==1 && IsEqualGUID(&key,&category_class));
    IEnumGUID_Release(clone);
    IEnumGUID_Release(ids);
    ITfCompartmentMgr_Release(per_context);
    ITfCompartmentMgr_Release(global);
    ITfCompartmentMgr_Release(local);
    ITfCompartmentMgr_Release(mgr);
}

static ULONG key_refs=1;
static BOOL key_focus;
static HRESULT WINAPI key_query(ITfKeyEventSink *sink,REFIID iid,void **out)
{
    if (!IsEqualIID(iid,&IID_ITfKeyEventSink) && !IsEqualIID(iid,&IID_IUnknown)) return E_NOINTERFACE;
    *out=sink;
    ITfKeyEventSink_AddRef(sink);
    return S_OK;
}
static ULONG WINAPI key_add(ITfKeyEventSink *sink) { return ++key_refs; }
static ULONG WINAPI key_release(ITfKeyEventSink *sink) { return --key_refs; }
static HRESULT WINAPI key_focus_change(ITfKeyEventSink *sink,BOOL foreground)
{
    key_focus=foreground;
    return S_OK;
}
static HRESULT WINAPI key_input(ITfKeyEventSink *sink,ITfContext *ctx,WPARAM key,LPARAM flags,BOOL *eaten)
{
    check(ctx==context && key_focus && flags==9);
    *eaten=key==VK_F5;
    return S_OK;
}
static HRESULT WINAPI key_preserved(ITfKeyEventSink *sink,ITfContext *ctx,REFGUID guid,BOOL *eaten)
{
    check(ctx==context && IsEqualGUID(guid,&category_class));
    *eaten=TRUE;
    return S_OK;
}
static void check_keys(ITfThreadMgr *thread)
{
    static ITfKeyEventSinkVtbl methods={key_query,key_add,key_release,key_focus_change,
        key_input,key_input,key_input,key_input,key_preserved};
    ITfKeyEventSink sink={&methods};
    ITfKeystrokeMgr *keys;
    GUID guid;
    BOOL eaten=TRUE;
    const TF_PRESERVEDKEY combo={VK_F5,TF_MOD_CONTROL};
    check(ITfThreadMgr_QueryInterface(thread,&IID_ITfKeystrokeMgr,(void **)&keys)==S_OK);
    check(ITfKeystrokeMgr_TestKeyDown(keys,VK_ESCAPE,0,&eaten)==S_OK && !eaten);
    check(ITfKeystrokeMgr_TestKeyUp(keys,VK_ESCAPE,0,NULL)==E_INVALIDARG);
    check(ITfKeystrokeMgr_AdviseKeyEventSink(keys,client,&sink,TRUE)==S_OK && key_focus && key_refs==2);
    check(ITfKeystrokeMgr_TestKeyDown(keys,VK_F5,9,&eaten)==S_OK && eaten);
    check(ITfKeystrokeMgr_KeyDown(keys,VK_F5,9,&eaten)==S_OK && eaten);
    check(ITfKeystrokeMgr_TestKeyUp(keys,VK_F5,9,&eaten)==S_OK && eaten);
    check(ITfKeystrokeMgr_KeyUp(keys,VK_ESCAPE,9,&eaten)==S_OK && !eaten);
    check(ITfKeystrokeMgr_PreserveKey(keys,client,&category_class,&combo,L"Reload",6)==S_OK);
    check(ITfKeystrokeMgr_PreserveKey(keys,client,&category_class,&combo,NULL,0)==TF_E_ALREADY_EXISTS);
    check(ITfKeystrokeMgr_GetPreservedKey(keys,context,&combo,&guid)==S_OK && IsEqualGUID(&guid,&category_class));
    check(ITfKeystrokeMgr_SetPreservedKeyDescription(keys,&guid,L"a\0b",3)==S_OK);
    BSTR desc=NULL;
    check(ITfKeystrokeMgr_GetPreservedKeyDescription(keys,&guid,&desc)==S_OK &&
        desc && SysStringLen(desc)==3 && !desc[1] && desc[2]=='b');
    SysFreeString(desc);
    check(ITfKeystrokeMgr_SimulatePreservedKey(keys,context,&guid,&eaten)==S_OK && eaten);
    check(ITfKeystrokeMgr_UnpreserveKey(keys,&guid,&combo)==S_OK);
    check(ITfKeystrokeMgr_IsPreservedKey(keys,&guid,&combo,&eaten)==S_FALSE && !eaten);
    check(ITfKeystrokeMgr_UnadviseKeyEventSink(keys,client)==S_OK && !key_focus && key_refs==1);
    ITfKeystrokeMgr_Release(keys);
}
static void check_document(void)
{
    static ITfEditSessionVtbl methods={session_query,session_add,session_release,edit};
    ITfEditSession session={&methods};
    ITfThreadMgr *thread;
    ITfDocumentMgr *doc,*focus;
    IEnumTfDocumentMgrs *docs;
    IEnumTfContexts *contexts;
    TfEditCookie cookie;
    ITfContext *top;
    ITfRange *range;
    HRESULT hr;
    SetLastError(0x1234);
    check(!HasDeferredInputForCoreDispatcher() && GetLastError()==0x1234);
    check(TF_CreateThreadMgr(&thread)==S_OK);
    check(ITfThreadMgr_Activate(thread,&client)==S_OK);
    check(ITfThreadMgr_CreateDocumentMgr(thread,&doc)==S_OK);
    check(ITfDocumentMgr_CreateContext(doc,client,0,NULL,&context,&cookie)==S_OK);
    check_compartments(thread,doc,context);
    check(ITfDocumentMgr_Push(doc,context)==S_OK);
    check(ITfDocumentMgr_Push(doc,context)==E_INVALIDARG);
    check(ITfThreadMgr_SetFocus(thread,doc)==S_OK);
    check_keys(thread);
    check(!HasDeferredInputForCoreDispatcher());
    check(ITfThreadMgr_GetFocus(thread,&focus)==S_OK && focus==doc);
    ITfDocumentMgr_Release(focus);
    check(ITfThreadMgr_EnumDocumentMgrs(thread,&docs)==S_OK);
    check(IEnumTfDocumentMgrs_Next(docs,1,&focus,NULL)==S_OK && focus==doc);
    ITfDocumentMgr_Release(focus);
    IEnumTfDocumentMgrs_Release(docs);
    check(ITfDocumentMgr_EnumContexts(doc,&contexts)==S_OK);
    check(IEnumTfContexts_Next(contexts,1,&top,NULL)==S_OK && top==context);
    ITfContext_Release(top);
    IEnumTfContexts_Release(contexts);
    check(ITfContext_RequestEditSession(context,client,&session,TF_ES_SYNC,&hr)==E_INVALIDARG && hr==E_FAIL);
    check(ITfContext_RequestEditSession(context,client,&session,TF_ES_SYNC|TF_ES_READWRITE,&hr)==S_OK && hr==S_OK);
    check(edits==2 && refs==1);
    check(ITfContext_GetStart(context,last_cookie,&range)==TF_E_NOLOCK);
    ITfContextOwnerCompositionServices *services;
    IEnumITfCompositionView *views;
    ITfCompositionView *view;
    check(ITfContext_QueryInterface(context,&IID_ITfContextOwnerCompositionServices,(void **)&services)==S_OK);
    check(ITfContextOwnerCompositionServices_EnumCompositions(services,&views)==S_OK);
    check(IEnumITfCompositionView_Next(views,1,&view,NULL)==S_FALSE);
    IEnumITfCompositionView_Release(views);
    check(ITfContextOwnerCompositionServices_TerminateComposition(services,NULL)==S_OK);
    ITfContextOwnerCompositionServices_Release(services);
    check_properties(cookie);
    check(ITfDocumentMgr_Pop(doc,0)==E_FAIL);
    check(ITfDocumentMgr_Pop(doc,TF_POPF_ALL)==S_OK);
    check(ITfContext_GetStart(context,cookie,&range)==TF_E_NOLOCK);
    check(ITfThreadMgr_SetFocus(thread,NULL)==S_OK);
    ITfContext_Release(context);
    ITfDocumentMgr_Release(doc);
    check(ITfThreadMgr_Deactivate(thread)==S_OK);
    ITfThreadMgr_Release(thread);
    check(DllCanUnloadNow()==S_OK);
}

void start(void)
{
    ITfCategoryMgr *first,*second;
    ITfDisplayAttributeMgr *display;
    TfGuidAtom a,b,c;
    GUID guid;
    BOOL equal;

    check(DllCanUnloadNow()==S_OK);
    create(&category_class,&IID_ITfCategoryMgr,(void **)&first);
    create(&category_class,&IID_ITfCategoryMgr,(void **)&second);
    create(&display_class,&IID_ITfDisplayAttributeMgr,(void **)&display);
    check(ITfCategoryMgr_RegisterGUID(first,&category_class,&a)==S_OK && a);
    ITfCategoryMgr_Release(first);
    check(ITfCategoryMgr_RegisterGUID(second,&category_class,&b)==S_OK && a==b);
    check(ITfCategoryMgr_RegisterGUID(second,&display_class,&c)==S_OK && a!=c);
    check(ITfCategoryMgr_GetGUID(second,a,&guid)==S_OK && guid.Data1==category_class.Data1);
    check(ITfCategoryMgr_IsEqualTfGuidAtom(second,c,&category_class,&equal)==S_OK && !equal);
    check(ITfCategoryMgr_IsEqualTfGuidAtom(second,c,&display_class,&equal)==S_OK && equal);
    ITfCategoryMgr_Release(second);
    check(DllCanUnloadNow()==S_FALSE);
    ITfDisplayAttributeMgr_Release(display);
    check(DllCanUnloadNow()==S_OK);
    check_document();
    ExitProcess(42);
}
