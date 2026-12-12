import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeLanguage(work,source,idl) {
  const section=(start,end)=>source.slice(indexOf(source,start),indexOf(source,end));
  const interfaces=idl.replace("Windows.Globalization.Language **value","ILanguage **value")
    .replace("Windows.Globalization.LanguageLayoutDirection *value","UINT32 *value");
  function body(text,name,code) {
    const start=indexOf(text,"\n{",indexOf(text,name+"("))+2;
    return text.slice(0,start)+"\n    "+code+"\n"+text.slice(indexOf(text,"\n}",start)+1);
  }
  const guard="    if (!out) return E_POINTER;\n    *out=NULL;\n    if (!iid) return E_INVALIDARG;\n";
  const queryTrace='    TRACE("iface %p, iid %s, out %p.\\n", iface, debugstr_guid(iid), out);\n';
  let methods=section("static inline struct language_factory *impl_from_ILanguageFactory",
    "static HRESULT STDMETHODCALLTYPE windows_globalization_QueryInterface")
    .replace(queryTrace,guard)
    .replace("wcslen(language->name)","language->length")
    .replace("enum LanguageLayoutDirection *value","UINT32 *value")
    .replace("    if (!GetLocaleInfoEx(language->name, LOCALE_IREADINGLAYOUT",
      "    if (!value) return E_POINTER;\n    if (!GetLocaleInfoEx(language->name, LOCALE_IREADINGLAYOUT")
    .replace("sizeof(reading_layout)","sizeof(reading_layout)/sizeof(WCHAR)")
    .replace("(enum LanguageLayoutDirection)reading_layout","reading_layout");
  for (const [name,code] of [
    ["language_GetIids","return language_metadata_iids(iid_count,iids,&IID_ILanguage,&IID_ILanguage2);"],
    ["language_GetRuntimeClassName","return language_class_name(class_name);"],
    ["language_GetTrustLevel","return language_trust(trust_level);"],
    ...[["DisplayName","SLOCALIZEDDISPLAYNAME"],["NativeName","SNATIVEDISPLAYNAME"],["Script","SSCRIPTS"]]
      .map(([name,type])=>["language_get_"+name,"return language_locale_string(impl_from_ILanguage(iface)->name,LOCALE_"+type+",value);"]),
  ]) methods=body(methods,name,code);
  let factory=section("static HRESULT STDMETHODCALLTYPE windows_globalization_language_factory_QueryInterface",
    "static HRESULT STDMETHODCALLTYPE application_languages_activation_factory_QueryInterface")
    .replace(queryTrace,guard)
    .replaceAll(/\bwindows_globalization_(GetIids|GetRuntimeClassName|GetTrustLevel|ActivateInstance)\b/g,"language_activation_$1")
    .replace("const WCHAR *name = WindowsGetStringRawBuffer(tag, NULL);",
      "UINT32 chars;\n    const WCHAR *name = WindowsGetStringRawBuffer(tag, &chars);")
    .replace("    if (!GetLocaleInfoEx(name, LOCALE_SNAME, buffer, ARRAY_SIZE(buffer)))",
      "    if (!value) return E_POINTER;\n    *value=NULL;\n"+
      "    if (!chars || chars>=ARRAYSIZE(buffer)) return E_INVALIDARG;\n"+
      "    for (UINT32 i=0;i<chars;++i) if (!name[i]) return E_INVALIDARG;\n"+
      "    int length=GetLocaleInfoEx(name, LOCALE_SNAME, buffer, ARRAYSIZE(buffer));\n"+
      "    if (!length)")
    .replace("    wcscpy(language->name, buffer);",
      "    language->length=length-1;\n    memcpy(language->name,buffer,length*sizeof(WCHAR));");
  for (const [name,code] of [
    ["language_factory_GetIids","return language_metadata_iids(iid_count,iids,&IID_IActivationFactory,&IID_ILanguageFactory);"],
    ["language_factory_GetRuntimeClassName","return language_class_name(class_name);"],
    ["language_factory_GetTrustLevel","return language_trust(trust_level);"],
  ]) factory=body(factory,name,code);
  writeFileSync(join(work,"wine-language.inc"),[
    source.slice(0,indexOf(source,"#include")),
    ...["ILanguage","ILanguage2","ILanguageFactory","ILanguageStatics"].map(type=>declareInspectableInterface(interfaces,type)),
    readText(join(import.meta.dirname,"../language-tag.h")),
    readText(join(import.meta.dirname,"language.h")),
    section("struct language_factory\n","static inline struct windows_globalization *impl_from_IActivationFactory")
      .replace("    WCHAR name[","    UINT32 length;\n    WCHAR name["),
    section("static inline struct language_factory *impl_language_factory_from_IActivationFactory",
      "static inline struct windows_globalization *impl_from_IGlobalizationPreferencesStatics"),
    methods,
    factory.replace("    if (IsEqualGUID(iid, &IID_ILanguageFactory))",
      "    if (IsEqualGUID(iid, &IID_ILanguageStatics)) { IUnknown_AddRef(iface); *out=&language_statics; return S_OK; }\n$&"),
    readText(join(import.meta.dirname,"language-statics.h")),
  ].join("\n"));
}
