import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeUiSettings(work) {
  const wine = resolve(import.meta.dirname,"../../../vendor/wine");
  const windowsUi = join(wine,"dlls/windows.ui");
  const source = readText(join(windowsUi,"uisettings.c"));
  const weakHeader = readText(join(windowsUi,"weakref.h"));
  const weakSource = readText(join(windowsUi,"weakref.c"));
  const idl = readText(join(wine,"include/windows.ui.viewmanagement.idl"))
    .replaceAll(/\[event(add|remove)\] HRESULT (\w+)/g,"HRESULT $1_$2")
    .replaceAll(/Windows\.Foundation\.TypedEventHandler<[^>]*>/g,"IUnknown")
    .replaceAll(/Windows\.UI\.(?:ViewManagement\.)?/g,"");
  const types = ["IUISettings","IUISettings2","IUISettings3","IUISettings4","IUISettings5","IUISettings6"];
  const enums = ["HandPreference","UIColorType","UIElementType"].map(name => {
    const start = indexOf(idl,`enum ${name}\n`);
    const members = idl.slice(start,indexOf(idl,"}",start));
    return `typedef enum ${name} {
    ${Array.from(members.matchAll(/(\w+)\s*=\s*(\d+)/g),([,key,value])=>`${name}_${key}=${value}`).join(",\n    ")}
} ${name};`;
  });
  const weak = weakSource.slice(indexOf(weakSource,"/* The control block"))
    .replaceAll("ReadNoFence( &impl->ref_strong )","__atomic_load_n(&impl->ref_strong,__ATOMIC_RELAXED)")
    .replace("IWeakReference_AddRef( *out );","IWeakReference_AddRef( (IWeakReference *)*out );")
    .replace(/^(HRESULT|ULONG) weak_reference_/gm,"static $1 weak_reference_");
  let code = source.slice(indexOf(source,"struct uisettings\n"))
    .replaceAll(/\bfactory_(\w+)/g,"ui_settings_factory_$1")
    .replaceAll("impl_from_IActivationFactory","ui_settings_from_factory")
    .replaceAll(/ITypedEventHandler_UISettings_\w+/g,"IUnknown")
    .replace("IInspectable_AddRef( *out );","IInspectable_AddRef( (IInspectable *)*out );")
    .replace("IActivationFactory *uisettings_factory =","static IActivationFactory *const uisettings_factory =")
    .replace("    struct weak_reference_source weak_reference_source;","    struct weak_reference_source weak_reference_source;\n    struct ui_settings_event *events;")
    .replace("    if (!ref) free( impl );","    if (!ref) { free_ui_settings_events(impl->events); free(impl); }")
    .replace("    *out = NULL;","    if (!out) return E_POINTER;\n    *out = NULL;")
    .replace("    if (!(impl = calloc( 1, sizeof(*impl) )))","    if (!instance) return E_POINTER;\n    if (!(impl = calloc( 1, sizeof(*impl) )))")
    .replace('        memset( value, 0, sizeof(*value) );','        *value = (Color){0};');
  // Wine declares IUISettings6 in the IDL but implements only versions 1–5.
  code=code.replace("    IUISettings5 IUISettings5_iface;", "$&\n    IUISettings6 IUISettings6_iface;")
    .replace("    else if (IsEqualGUID( iid, &IID_IUISettings5 ))",
      "    else if (IsEqualGUID( iid, &IID_IUISettings6 )) *out = &impl->IUISettings6_iface;\n$&")
    .replace("    impl->IUISettings5_iface.lpVtbl = &uisettings5_vtbl;",
      "$&\n    impl->IUISettings6_iface.lpVtbl = &uisettings6_vtbl;")
    .replace("struct uisettings_statics", readText(join(import.meta.dirname,"ui-settings6.h"))+"\n$&");
  function replaceBody(name,body) {
    const start=indexOf(code,"\n{\n",indexOf(code,"WINAPI "+name+"("))+3;
    const end=indexOf(code,"\n}",start);
    code=code.slice(0,start)+body+code.slice(end);
  }
  function guardOut(name,output) {
    const start=indexOf(code,"\n{\n",indexOf(code,"WINAPI "+name+"("))+3;
    code=code.slice(0,start)+`    if (!${output}) return E_POINTER;\n`+code.slice(start);
  }
  for (const prefix of ["uisettings","ui_settings_factory"]) {
    replaceBody(prefix+"_GetRuntimeClassName","    return WindowsCreateString(ui_settings_name,ARRAYSIZE(ui_settings_name)-1,class_name);");
    replaceBody(prefix+"_GetTrustLevel","    if (!trust_level) return E_POINTER;\n    *trust_level=BaseTrust;\n    return S_OK;");
  }
  replaceBody("ui_settings_factory_GetIids","    if (!iid_count || !iids) return E_POINTER;\n    *iid_count=0;\n    *iids=NULL;\n    return S_OK;");
  replaceBody("uisettings_GetIids",`    if (!iid_count || !iids) return E_POINTER;
    *iid_count=0;
    *iids=CoTaskMemAlloc(${types.length}*sizeof(**iids));
    if (!*iids) return E_OUTOFMEMORY;
${types.map((type,idx)=>`    (*iids)[${idx}]=IID_${type};`).join("\n")}
    *iid_count=${types.length};
    return S_OK;`);
  const theme=indexOf(code,"static DWORD get_app_theme(void)");
  const dword=indexOf(code,"static void dword_to_color",theme);
  code=code.slice(0,theme)+`static DWORD get_app_theme(void)
{
    return ui_preference(L"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Themes\\\\Personalize",L"AppsUseLightTheme",1);
}

`+code.slice(dword);
  const palette=indexOf(code,"static void get_accent_palette_color");
  const colors=indexOf(code,"static void set_color_value",palette);
  code=code.slice(0,palette)+`static void get_accent_palette_color(DWORD offset,Color *out)
{
    /* Wine's palette also covers guest sessions without a registry provider. */
    static const DWORD fallback[]={0x00ffd8a6,0x00edb976,0x00e39c42,0x00d77800,0x009e5a00,0x00754200,0x00422600};
    DWORD palette[ARRAYSIZE(fallback)],size=sizeof(palette);
    LONG status=RegGetValueW(HKEY_CURRENT_USER,L"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Explorer\\\\Accent",
        L"AccentPalette",RRF_RT_REG_BINARY,NULL,palette,&size);
    dword_to_color(!status && size>=(offset+1)*sizeof(DWORD) ? palette[offset] : fallback[offset],out);
}

`+code.slice(colors);
  code=code.replace("    switch (element)","    COLORREF (WINAPI *get_color)(INT)=(void *)ui_user32(\"GetSysColor\");\n" +
    "    if (!get_color) return E_NOTIMPL;\n    switch (element)")
    .replace("GetSysColor( syscolor_index )","get_color( syscolor_index )");
  replaceBody("uisettings_get_AnimationsEnabled","    if (!value) return E_POINTER;\n    *value=FALSE;\n    return S_OK;");
  replaceBody("uisettings_get_CursorSize","    return ui_get_cursor_size(value);");
  replaceBody("uisettings_get_ScrollBarSize","    return ui_get_scrollbar_size(value);");
  replaceBody("uisettings_get_ScrollBarArrowSize","    return ui_get_scrollbar_size(value);");
  replaceBody("uisettings_get_CaretBlinkRate","    return ui_get_caret_rate(value);");
  replaceBody("uisettings2_get_TextScaleFactor",
    "    if (!value) return E_POINTER;\n    *value=1.0;\n    return S_OK;");
  replaceBody("uisettings4_get_AdvancedEffectsEnabled","    if (!value) return E_POINTER;\n    *value=FALSE;\n    return S_OK;");
  replaceBody("uisettings5_get_AutoHideScrollBars","    if (!value) return E_POINTER;\n    *value=FALSE;\n    return S_OK;");
  for (const name of ["uisettings_UIElementColor","uisettings3_GetColorValue"]) guardOut(name,"value");
  for (const [version,event] of [[2,"TextScaleFactorChanged"],[3,"ColorValuesChanged"],
                                 [4,"AdvancedEffectsEnabledChanged"],[5,"AutoHideScrollBarsChanged"]]) {
    replaceBody(`uisettings${version}_add_${event}`,
      `    return add_ui_settings_event(&impl_from_IUISettings${version}(iface)->events,${version},handler,cookie);`);
    replaceBody(`uisettings${version}_remove_${event}`,
      `    return remove_ui_settings_event(&impl_from_IUISettings${version}(iface)->events,${version},cookie);`);
  }
  const settingsCode=code;
  const accessibility=readText(join(windowsUi,"accessibilitysettings.c"));
  code=accessibility.slice(indexOf(accessibility,"struct accessibilitysettings\n"))
    .replaceAll(/\bfactory\b/g,"contrast_factory")
    .replaceAll(/\bfactory_(\w+)/g,"contrast_factory_$1")
    .replaceAll("impl_from_IActivationFactory","contrast_from_factory")
    .replaceAll("ITypedEventHandler_AccessibilitySettings_IInspectable","IUnknown")
    .replace("IInspectable_AddRef(*out);","IInspectable_AddRef((IInspectable *)*out);")
    .replace("IActivationFactory *accessibilitysettings_factory =", "static IActivationFactory *const accessibilitysettings_factory =")
    // WinUI creates a weak event revoker for HighContrastChanged. Use the
    // same Wine control block as UISettings, including its strong count.
    .replace("    LONG ref;", "    struct weak_reference_source weak_reference_source;\n    struct ui_settings_event *events;")
    .replace("    if (IsEqualGUID(iid, &IID_IUnknown)", `    if (IsEqualGUID(iid, &IID_IWeakReferenceSource))
    {
        *out = &impl->weak_reference_source.IWeakReferenceSource_iface;
        IWeakReferenceSource_AddRef((IWeakReferenceSource *)*out);
        return S_OK;
    }
$&`)
    .replace("InterlockedIncrement(&impl->ref)", "weak_reference_strong_add_ref(&impl->weak_reference_source)")
    .replace("InterlockedDecrement(&impl->ref)", "weak_reference_strong_release(&impl->weak_reference_source)")
    .replace("    impl->ref = 1;", `    HRESULT hr = weak_reference_source_init(&impl->weak_reference_source,
                                             (IUnknown *)&impl->IAccessibilitySettings_iface);
    if (FAILED(hr)) {
        *instance = NULL;
        free(impl);
        return hr;
    }`)
    .replace("    if (!ref)\n        free(impl);","    if (!ref) { free_ui_settings_events(impl->events); free(impl); }")
    .replace("    if (!SystemParametersInfoW(", '    BOOL (WINAPI *query)(UINT,UINT,void *,UINT)=(void *)ui_user32("SystemParametersInfoW");\n    if (!query || !query(');
  for (const prefix of ["accessibilitysettings","contrast_factory"]) {
    guardOut(prefix+"_QueryInterface","out");
    replaceBody(prefix+"_GetRuntimeClassName","    return WindowsCreateString(contrast_name,ARRAYSIZE(contrast_name)-1,class_name);");
    replaceBody(prefix+"_GetTrustLevel","    if (!trust_level) return E_POINTER;\n    *trust_level=BaseTrust;\n    return S_OK;");
  }
  guardOut("contrast_factory_ActivateInstance","instance");
  replaceBody("contrast_factory_GetIids","    if (!iid_count || !iids) return E_POINTER;\n    *iid_count=0;\n    *iids=NULL;\n    return S_OK;");
  replaceBody("accessibilitysettings_GetIids",`    if (!iid_count || !iids) return E_POINTER;
    *iid_count=0;
    *iids=CoTaskMemAlloc(sizeof(**iids));
    if (!*iids) return E_OUTOFMEMORY;
    **iids=IID_IAccessibilitySettings;
    *iid_count=1;
    return S_OK;`);
  guardOut("accessibilitysettings_get_HighContrast","value");
  replaceBody("accessibilitysettings_add_HighContrastChanged",
    "    return add_ui_settings_event(&impl_from_IAccessibilitySettings(iface)->events,1,handler,cookie);");
  replaceBody("accessibilitysettings_remove_HighContrastChanged",
    "    return remove_ui_settings_event(&impl_from_IAccessibilitySettings(iface)->events,1,cookie);");
  writeFileSync(join(work,"wine-ui-settings.inc"),[
    source.slice(0,indexOf(source,"#include")),
    ...enums,
    "typedef struct Color { BYTE A,R,G,B; } Color;",
    "typedef struct EventRegistrationToken { INT64 value; } EventRegistrationToken;",
    "static const WCHAR ui_settings_name[]=L\"Windows.UI.ViewManagement.UISettings\";",
    ...types.map(type=>declareInspectableInterface(idl,type)),
    weakHeader.slice(indexOf(weakHeader,"struct weak_reference_source"),indexOf(weakHeader,"/* Initialize")),
    weak,
    '#include "ui-settings.h"',
    settingsCode,
    accessibility.slice(0,indexOf(accessibility,"#include")),
    'static const WCHAR contrast_name[]=L"Windows.UI.ViewManagement.AccessibilitySettings";',
    declareInspectableInterface(idl,"IAccessibilitySettings"),
    code,
  ].join("\n"));
}
