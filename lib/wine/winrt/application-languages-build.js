import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface, parameterizedId } from "./property-value-build.js";
import { writeLanguage } from "./language-build.js";

export function stringCollection(idl, name) {
  return collectionInterface(idl, name, "HSTRING", "HSTRING", "string");
}

export function collectionInterface(idl, name, suffix, type, signature) {
  const start = indexOf(idl, "interface " + name + "<T> : IInspectable");
  const id = idl.slice(idl.lastIndexOf("uuid(", start) + 5, start).split(")")[0];
  const body = idl.slice(start, indexOf(idl, "}", start) + 1)
    .replaceAll("Windows.Foundation.Collections.", "")
    .replaceAll("<T>", "_" + suffix).replace(/\bT\b/g, type);
  return declareInspectableInterface("uuid(" + parameterizedId(id, signature) + ")\n" + body, name + "_" + suffix);
}

export function writeApplicationLanguages(work) {
  const wine = resolve(import.meta.dirname, "../../../vendor/wine");
  const source = readText(join(wine, "dlls/windows.globalization/main.c"));
  const collections = readText(join(wine, "include/windows.foundation.collections.idl"));
  const idl = readText(join(wine, "include/windows.globalization.idl"))
    .replaceAll("Windows.Foundation.Collections.IVectorView<HSTRING>", "IVectorView_HSTRING");
  const section = (start, end) => source.slice(indexOf(source, start), indexOf(source, end));
  writeLanguage(work,source,idl);
  writeFileSync(join(work, "wine-application-languages.inc"), [
    source.slice(0, indexOf(source, "#include")),
    ...["IIterator", "IIterable", "IVectorView"].map(name => stringCollection(collections, name)),
    declareInspectableInterface(idl, "IApplicationLanguagesStatics"),
    declareInspectableInterface(readText(join(wine,"include/windows.system.userprofile.idl"))
      .replaceAll("Windows.Foundation.Collections.IVectorView<HSTRING>", "IVectorView_HSTRING")
      .replace("Windows.Globalization.DayOfWeek *value","INT32 *value"), "IGlobalizationPreferencesStatics"),
    "typedef struct IIterator_HSTRINGVtbl IIterator_HSTRINGVtbl;",
    "#define IVectorView_HSTRING_Release(p) ((p)->lpVtbl->Release(p))",
    "#define IVectorView_HSTRING_GetAt(p,i,v) ((p)->lpVtbl->GetAt(p,i,v))",
    "#define IVectorView_HSTRING_GetMany(p,i,n,v,c) ((p)->lpVtbl->GetMany(p,i,n,v,c))",
    "#define IIterator_HSTRING_get_HasCurrent(p,v) ((p)->lpVtbl->get_HasCurrent(p,v))",
    section("struct iterator_hstring\n", "struct windows_globalization\n")
      .replace("IInspectable_AddRef((*out = &impl->IIterator_HSTRING_iface));",
        "*out = iface;\n       IIterator_HSTRING_AddRef(iface);")
      .replace("memset(items, 0, items_size * sizeof(*items));", "for (i = 0; i < items_size; ++i) items[i] = NULL;")
      .replace("return IVectorView_HSTRING_GetMany(impl->view, impl->index, items_size, items, count);",
        "HRESULT hr = IVectorView_HSTRING_GetMany(impl->view, impl->index, items_size, items, count);\n" +
        "    if (SUCCEEDED(hr)) impl->index += *count;\n    return hr;"),
    section("struct windows_globalization\n", "struct language_factory\n"),
    section("static inline struct windows_globalization *impl_from_IActivationFactory",
      "static inline struct application_languages *impl_application_languages_from_IActivationFactory"),
    section("static inline struct windows_globalization *impl_from_IGlobalizationPreferencesStatics",
      "static inline struct language_factory *impl_from_ILanguageFactory"),
    section("static HRESULT STDMETHODCALLTYPE windows_globalization_QueryInterface",
      "static HRESULT STDMETHODCALLTYPE windows_globalization_language_factory_QueryInterface")
      .replaceAll("activation_factory_vtbl", "preferences_activation_vtbl")
      .replace("enum DayOfWeek* out","INT32 *out")
      .replace("if (!GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH))",
        "int length=GetUserDefaultLocaleName(locale,LOCALE_NAME_MAX_LENGTH);\n    if (!length)")
      .replace("wcslen(locale)", "length - 1")
      .replace("return hstring_vector_create(&hstring, 1, out);",
        "hr=hstring_vector_create(&hstring,1,out);\n    if (FAILED(hr)) WindowsDeleteString(hstring);\n    return hr;")
      .replace("if (!GetUserDefaultGeoName(country, 16))",
        "int length=GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT,LOCALE_SISO3166CTRYNAME,country,16);\n    if (!length)")
      .replace("wcslen(country)", "length - 1"),
    section("static inline struct application_languages *impl_application_languages_from_IActivationFactory",
      "static inline struct language_factory *impl_language_factory_from_IActivationFactory"),
    section("static HRESULT STDMETHODCALLTYPE application_languages_activation_factory_QueryInterface",
      "HRESULT WINAPI DllGetClassObject")
      .replace("if (!GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH))",
        "int length = GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);\n    if (!length)")
      .replace("wcslen(locale)", "length - 1")
      .replace("return hstring_vector_create(&hstring, 1, value);",
        "hr = hstring_vector_create(&hstring, 1, value);\n    if (FAILED(hr)) WindowsDeleteString(hstring);\n    return hr;"),
  ].join("\n"));
}
