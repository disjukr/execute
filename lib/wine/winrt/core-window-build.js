import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeCoreWindow(work) {
  const wine = resolve(import.meta.dirname, "../../../vendor/wine");
  const source = readText(join(wine, "dlls/windows.ui/corewindow.c"));
  const idl = readText(join(wine, "include/windows.ui.core.idl"))
    .replaceAll("Windows.UI.Core.CoreWindow **windows", "ICoreWindow **windows");
  const code = source.slice(indexOf(source, "struct corewindow_statics\n"),
    indexOf(source, "IActivationFactory *corewindow_factory ="));
  const common = code.replaceAll(/\bfactory_(\w+)/g, "core_window_factory_$1")
    .replaceAll("impl_from_IActivationFactory", "core_window_from_factory")
    .replace("    if (IsEqualGUID( iid, &IID_IUnknown )", "    if (!out) return E_POINTER;\n    if (IsEqualGUID( iid, &IID_IUnknown )")
    .replace('    FIXME( "iface %p, iid_count %p, iids %p stub!\\n", iface, iid_count, iids );\n    return E_NOTIMPL;',
      "    if (!iid_count || !iids) return E_POINTER;\n" +
      "    *iid_count = 0;\n    *iids = CoTaskMemAlloc(sizeof(**iids));\n    if (!*iids) return E_OUTOFMEMORY;\n" +
      "    **iids = IID_ICoreWindowStatic;\n    *iid_count = 1;\n    return S_OK;")
    .replace('    FIXME( "iface %p, class_name %p stub!\\n", iface, class_name );\n    return E_NOTIMPL;',
      "    return WindowsCreateString(core_window_name, sizeof(core_window_name)/sizeof(WCHAR)-1, class_name);")
    .replace('    FIXME( "iface %p, trust_level %p stub!\\n", iface, trust_level );\n    return E_NOTIMPL;',
      "    if (!trust_level) return E_POINTER;\n    *trust_level = BaseTrust;\n    return S_OK;")
    .replace('    FIXME( "iface %p, instance %p.\\n", iface, instance );',
      "    if (!instance) return E_POINTER;\n    *instance = NULL;");
  const factory = common.replace("    *windows = NULL;", `    if (!windows) return E_POINTER;
    *windows = NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)==GetCurrentThreadId() && guest_core_window) {
        IInspectable_AddRef(guest_core_window);
        *windows=(ICoreWindow *)guest_core_window;
    }`)
    .replace('    FIXME( "iface %p, windows %p stub!\\n", iface, windows );',
      "    /* Classic guest windows are HWNDs without an associated CoreWindow. */");
  writeFileSync(join(work, "wine-core-window.inc"), [
    source.slice(0, indexOf(source, "#include")),
    'static const WCHAR core_window_name[] = L"Windows.UI.Core.CoreWindow";',
    "typedef struct ICoreWindow ICoreWindow;",
    "static IInspectable *guest_core_window;",
    "static LONG view_owner;",
    declareInspectableInterface(idl, "ICoreWindowStatic"),
    factory,
    // The UWP IDispatcherQueueStatics has the same factory shape. Guest
    // threads start without a Windows.System DispatcherQueue controller.
    'static const WCHAR dispatcher_queue_name[] = L"Windows.System.DispatcherQueue";',
    "typedef struct IDispatcherQueue IDispatcherQueue;",
    declareInspectableInterface(readText(join(wine,"include/windows.system.idl"))
      .replaceAll("Windows.System.DispatcherQueue **result","IDispatcherQueue **result"),"IDispatcherQueueStatics"),
    common.replaceAll("core_window","dispatcher_queue").replaceAll("corewindow","dispatcherqueue")
      .replaceAll("ICoreWindowStatic","IDispatcherQueueStatics").replaceAll("ICoreWindow","IDispatcherQueue")
      .replace("    *windows = NULL;", `    if (!windows) return E_POINTER;
    *windows = NULL;
    HMODULE messaging=GetModuleHandleW(L"CoreMessaging.dll");
    if (messaging) {
        typedef HRESULT (WINAPI *get_fn)(IDispatcherQueue **);
        get_fn get=(get_fn)GetProcAddress(messaging,"GetDispatcherQueueForCurrentThread");
        if (get) return get(windows);
    }`)
      .replace(/    FIXME\( "iface %p, windows .*?;/, ""),
  ].join("\n"));
}
