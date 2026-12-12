import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeDataExchange(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const source=readText(join(wine,"dlls/dataexchange/main.c"));
  const privateHeader=readText(join(wine,"dlls/dataexchange/private.h"));
  const coreIdl=readText(join(wine,"include/windows.applicationmodel.datatransfer.dragdrop.core.idl"))
    .replaceAll(/\[event(add|remove)\] HRESULT (\w+)/g,"HRESULT $1_$2")
    .replaceAll(/Windows\.Foundation\.TypedEventHandler<[^>]+>/g,"IUnknown")
    .replaceAll("Windows.ApplicationModel.DataTransfer.DragDrop.Core.CoreDragDropManager **","ICoreDragDropManager **");
  const interopIdl=readText(join(wine,"include/dragdropinterop.idl"));
  const declarations=[
    declareInspectableInterface(coreIdl,"ICoreDragDropManager"),
    declareInspectableInterface(coreIdl,"ICoreDragDropManagerStatics"),
    declareInspectableInterface(interopIdl,"IDragDropManagerInterop"),
  ];
  const macros=privateHeader.slice(indexOf(privateHeader,"#define DEFINE_IINSPECTABLE_("),
    indexOf(privateHeader,"#endif /* __WINE_DATAEXCHANGE_PRIVATE_H */"))
    .replaceAll("DEFINE_IINSPECTABLE","DRAGDROP_DEFINE_IINSPECTABLE");
  let code=source.slice(indexOf(source,"struct dataexchange\n"),indexOf(source,"HRESULT WINAPI DllGetClassObject("))
    .replaceAll("DEFINE_IINSPECTABLE(","DRAGDROP_DEFINE_IINSPECTABLE(")
    .replaceAll("impl_from_IActivationFactory","dragdrop_from_factory")
    .replaceAll("activation_factory_vtbl","dragdrop_factory_vtbl")
    .replaceAll("IsEqualGUID(","agile_same_guid(")
    .replaceAll(/&IID_(IUnknown|IInspectable|IAgileObject|IActivationFactory)\b/g,(_,type)=>"&"+({
      IUnknown:"agile_unknown",IInspectable:"property_inspectable",
      IAgileObject:"agile_marker",IActivationFactory:"property_factory",
    })[type])
    .replaceAll("IUnknown_AddRef(iface);","IUnknown_AddRef((IUnknown *)iface);")
    .replaceAll(/    (?:TRACE|FIXME)\([^\n]*\);\n/g,"")
    .replaceAll("    if (agile_same_guid(iid, &agile_unknown)",
      "    if (!out) return E_POINTER;\n    *out = NULL;\n    if (!iid) return E_POINTER;\n    if (agile_same_guid(iid, &agile_unknown)")
    .replace("    HWND hwnd;\n    LONG ref;",`    HWND hwnd;
    LONG ref;
    struct core_dragdrop_manager *next;
    struct dragdrop_event_state events;`)
    .replace("    if (!ref)\n        free(impl);","    if (!ref) {\n        dragdrop_events_cleanup(&impl->events);\n        string_free(impl);\n    }")
    .replaceAll("ITypedEventHandler_CoreDragDropManager_CoreDropOperationTargetRequestedEventArgs","IUnknown")
    .replace("    if (!IsWindow(hwnd))\n        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);\n\n    if (hwnd == GetDesktopWindow())\n        return E_ACCESSDENIED;",
      "    if (!out) return E_POINTER;\n    *out = NULL;\n    if (!iid) return E_POINTER;\n    if (FAILED(hr=guest_dragdrop_validate_window(&hwnd))) return hr;")
    .replace("calloc(1, sizeof(*manager))","property_calloc(1, sizeof(*manager))")
    .replace("    manager->ref = 1;","    manager->ref = 1;\n    dragdrop_events_init(&manager->events);")
    .replace("hr = ICoreDragDropManager_QueryInterface(&manager->ICoreDragDropManager_iface, iid, out);",
      "hr = core_dragdrop_manager_QueryInterface(&manager->ICoreDragDropManager_iface, iid, out);")
    .replace("ICoreDragDropManager_Release(&manager->ICoreDragDropManager_iface);",
      "core_dragdrop_manager_Release(&manager->ICoreDragDropManager_iface);")
    .replace("static HRESULT create_core_dragdrop_manager(",
      '#include "dataexchange-window.h"\n\nstatic HRESULT create_core_dragdrop_manager(')
    .replace("    if (!(manager = property_calloc",
      `    if ((manager=dragdrop_find_window(hwnd)))
        return core_dragdrop_manager_QueryInterface(&manager->ICoreDragDropManager_iface,iid,out);
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&IID_ICoreDragDropManager)) return E_NOINTERFACE;
    if (!dragdrop_install_window_cleanup()) return E_NOTIMPL;

    if (!(manager = property_calloc`)
    .replace("    core_dragdrop_manager_Release(&manager->ICoreDragDropManager_iface);\n    return hr;",
      `    if (SUCCEEDED(hr)) dragdrop_bind_window(manager);
    else core_dragdrop_manager_Release(&manager->ICoreDragDropManager_iface);
    return hr;`);
  function replaceBody(name, body) {
    const start=indexOf(code,"\n{\n",indexOf(code,"STDMETHODCALLTYPE "+name+"("))+3;
    const end=indexOf(code,"\n}",start);
    code=code.slice(0,start)+body+code.slice(end);
  }
  for (const prefix of ["dataexchange","core_dragdrop_manager"]) {
    replaceBody(prefix+"_GetRuntimeClassName",
      "    return WindowsCreateString(dragdrop_name,ARRAYSIZE(dragdrop_name)-1,class_name);");
    replaceBody(prefix+"_GetTrustLevel","    if (!trust_level) return E_POINTER;\n    *trust_level=BaseTrust;\n    return S_OK;");
  }
  replaceBody("dataexchange_GetIids",`    const IID supported[]={IID_ICoreDragDropManagerStatics,IID_IDragDropManagerInterop};
    return dragdrop_copy_iids(supported,ARRAYSIZE(supported),iid_count,iids);`);
  replaceBody("core_dragdrop_manager_GetIids",
    "    return dragdrop_copy_iids(&IID_ICoreDragDropManager,1,iid_count,iids);");
  replaceBody("dataexchange_ActivateInstance","    if (!instance) return E_POINTER;\n    *instance=NULL;\n    return E_NOTIMPL;");
  replaceBody("core_dragdrop_manager_statics_GetForCurrentView",
    `    static const IID interop={0x45d64a29,0xa63e,0x4cb6,{0xb4,0x98,0x57,0x81,0xd2,0x98,0xcb,0x4f}};
    IUnknown *access=NULL;
    HWND hwnd=NULL;
    HRESULT hr;
    if (!value) return E_POINTER;
    *value=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId() || !guest_core_window)
        return E_NOTIMPL;
    hr=IInspectable_QueryInterface(guest_core_window,&interop,(void **)&access);
    if (FAILED(hr)) return hr;
    /* ICoreWindowInterop::get_WindowHandle */
    typedef HRESULT (WINAPI *get_handle)(IUnknown *,HWND *);
    hr=((get_handle *)access->lpVtbl)[3](access,&hwnd);
    IUnknown_Release(access);
    if (FAILED(hr)) return hr;
    return create_core_dragdrop_manager(hwnd,&IID_ICoreDragDropManager,(void **)value);`);
  for (const [method,call,args] of [
    ["add_TargetRequested","dragdrop_add_handler","value,return_value"],
    ["remove_TargetRequested","dragdrop_remove_handler","value"],
    ["get_AreConcurrentOperationsEnabled","dragdrop_get_concurrency","value"],
    ["put_AreConcurrentOperationsEnabled","dragdrop_set_concurrency","value"],
  ]) replaceBody("core_dragdrop_manager_"+method,
    `    return ${call}(&impl_from_ICoreDragDropManager(iface)->events,${args});`);
  writeFileSync(join(work,"wine-dataexchange.inc"),[
    source.slice(0,indexOf(source,"#include")),...declarations,macros,code,
    "#undef DRAGDROP_DEFINE_IINSPECTABLE","#undef DRAGDROP_DEFINE_IINSPECTABLE_",
  ].join("\n"));
}
