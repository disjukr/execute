import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";
import { declareInspectableInterface } from "../winrt/property-value-build.js";

export function buildUrlmon(zig, wine, work, out, wineFunction) {
  const uri = readText(join(wine, "dlls/iertutil/uri.c"));
  // Keep the URI and builder vtables within the process. Persistence and
  // marshaling require providers that are separate from the parser.
  const query = indexOf(uri, "    }else if(IsEqualGUID(&IID_IPersistStream,");
  const identity = indexOf(uri, "    }else if(IsEqualGUID(&IID_IUriObj,", query);
  const construct = indexOf(uri, "HRESULT Uri_Construct(");
  const create = indexOf(uri, "HRESULT WINAPI CreateUri(");
  const builder = indexOf(uri, "HRESULT WINAPI CreateIUriBuilder(");
  function withGuestIdn(source, output, reset) {
    const beforeSwitch = "    switch(uriProp) {";
    indexOf(source, beforeSwitch);
    // The conversion only applies when Wine will return an actual IDN host
    // or domain. Check errors before allocating or reporting a property size.
    return source.replace(beforeSwitch, `    UINT guest_punycode_length = 0;
    if (dwFlags == Uri_PUNYCODE_IDN_HOST && This->host_type == Uri_HOST_IDN &&
        This->host_start >= 0 &&
        (uriProp == Uri_PROPERTY_HOST ||
         (uriProp == Uri_PROPERTY_DOMAIN && This->domain_offset >= 0) ||
         (uriProp == Uri_PROPERTY_ABSOLUTE_URI && !(This->display_modifiers & URI_DISPLAY_NO_ABSOLUTE_URI)))) {
        unsigned int offset = uriProp == Uri_PROPERTY_DOMAIN ? This->domain_offset : 0;
        hres = uri_punycode_length(This->canon_uri + This->host_start + offset,
                                  This->host_len - offset, &guest_punycode_length);
        if (FAILED(hres)) {
            *${output} = ${reset};
            return hres;
        }
    }

${beforeSwitch}`).replaceAll(/IdnToAscii\(0, This->canon_uri[^;]+?, NULL, 0\)/g, "guest_punycode_length");
  }
  writeFileSync(join(work, "wine-urlmon-uri.inc"), [
    uri.slice(0, indexOf(uri, "#include")),
    uri.slice(indexOf(uri, "#define URI_DISPLAY_NO_ABSOLUTE_URI"), query),
    uri.slice(identity, indexOf(uri, "static inline Uri* impl_from_IPersistStream(")),
    uri.slice(construct, indexOf(uri, "\n}", create) + 2)
      .replace(/^    ret->(?:IPersistStream|IMarshal)_iface\.lpVtbl = .*;$/gm, ""),
    uri.slice(indexOf(uri, "static HRESULT build_uri("), indexOf(uri, "\n}", builder) + 2),
    uri.slice(indexOf(uri, "static HRESULT merge_paths("), indexOf(uri, "static HRESULT parse_canonicalize(")),
    wineFunction(join(wine, "dlls/iertutil/uri.c"), "PrivateCoInternetCombineIUri"),
  ].join("\n").replace("static void find_domain_name(", "void find_domain_name(")
    .replace("RtlIpv4StringToAddressW(host, FALSE, &terminator", "RtlIpv4StringToAddressW(host, FALSE, (LPWSTR *)&terminator")
    .replace(/static HRESULT WINAPI Uri_GetPropertyBSTR\([\s\S]+?\n}/,
      source => withGuestIdn(source, "pbstrProperty", "NULL"))
    .replace(/static HRESULT WINAPI Uri_GetPropertyLength\([\s\S]+?\n}/,
      source => withGuestIdn(source, "pcchProperty", "0")));
  // Reuse Wine's Internet Security Manager, including sites, policy and
  // registry domain matching. Drive type alone cannot identify a downloaded
  // file. Its effective zone comes from the filesystem that owns that path.
  const securityPath = join(wine,"dlls/urlmon/sec_mgr.c");
  const security = readText(securityPath);
  const manager = indexOf(security, "HRESULT SecManagerImpl_Construct(");
  const helpers = readText(join(wine,"dlls/urlmon/urlmon_main.h"));
  const duplicate = indexOf(helpers,"static inline WCHAR *strndupW(");
  writeFileSync(join(work,"wine-urlmon-security.inc"), [
    security.slice(0,indexOf(security,"#include")),
    security.slice(indexOf(security,"static const WCHAR wszZonesKey[]"), indexOf(security,"static inline BOOL is_drive_path(")),
    security.slice(indexOf(security,"static inline BOOL is_hierarchical_scheme("),indexOf(security,"\n}",indexOf(security,"static inline BOOL is_hierarchical_scheme("))+2),
    helpers.slice(duplicate,indexOf(helpers,"\n}",duplicate)+2),
    security.slice(indexOf(security,"static HRESULT get_zone_from_reg("),indexOf(security,"static HRESULT map_security_uri_to_zone("))
      .replace("    /* First try CURRENT_USER. */","    hres = S_FALSE;\n    /* First try CURRENT_USER. */"),
    security.slice(indexOf(security,"static HRESULT open_zone_key("),indexOf(security,"\n}",manager)+2)
      .replace('wsprintfW(key_name, L"%s%u", wszZonesKey, zone);','format_zone_key(key_name, wszZonesKey, zone, 10);')
      .replace('wsprintfW(action_str, L"%X", action);','format_zone_key(action_str, L"", action, 16);')
      .replace("    if(!pwszUrl) {","    if (!pdwZone) return E_INVALIDARG;\n    if(!pwszUrl) {")
      .replace("return map_url_to_zone(pwszUrl, pdwZone, NULL);","return map_guest_url(pwszUrl, pdwZone, NULL, dwFlags);")
      .replace("return map_uri_to_zone(pUri, pdwZone, NULL);","return map_guest_uri(pUri, pdwZone, NULL, dwFlags);")
      .replace("    This = malloc(sizeof(*This));","    if (!ppobj) return E_INVALIDARG;\n    *ppobj = NULL;\n    This = malloc(sizeof(*This));\n    if (!This) return E_OUTOFMEMORY;"),
    wineFunction(securityPath,"CoInternetCreateSecurityManager"),
  ].join("\n\n"));
  const bind = readText(join(wine, "dlls/urlmon/bindctx.c"));
  const revoke = indexOf(bind, "HRESULT WINAPI RevokeBindStatusCallback(");
  writeFileSync(join(work, "wine-urlmon-bind.inc"),
    bind.slice(0, indexOf(bind, "#include")) +
    bind.slice(indexOf(bind, "static WCHAR bscb_holderW"), indexOf(bind, "\n}", revoke) + 2)
      .replace("    if(This->callback)\n        IBindStatusCallback_Release(This->callback);\n    if(This->serv_prov)",
        "    IBindStatusCallback_AddRef(bsc);\n    if(This->callback)\n        IBindStatusCallback_Release(This->callback);\n    if(This->serv_prov)")
      .replace("    IBindStatusCallback_AddRef(bsc);\n    This->callback = bsc;", "    This->callback = bsc;")
      .replace("        *ppbscPrevious = prev;\n    return S_OK;",
        "        *ppbscPrevious = prev;\n    else if(prev)\n        IBindStatusCallback_Release(prev);\n    return S_OK;"));
  const moniker = readText(join(wine, "dlls/urlmon/umon.c"));
  const startMoniker = indexOf(moniker, "typedef struct {", indexOf(moniker, "WINE_DEFAULT_DEBUG_CHANNEL"));
  const endMoniker = indexOf(moniker, "\n}", indexOf(moniker, "HRESULT WINAPI CreateURLMoniker(IMoniker")) + 2;
  writeFileSync(join(work, "wine-urlmon-moniker.inc"),
    moniker.slice(0, indexOf(moniker, "#include")) + moniker.slice(startMoniker, endMoniker)
      .replace("        URLMON_UnlockModule();\n", "")
      .replace("    URLMON_LockModule();\n", "")
      .replace("    hres = IBindCtx_GetRunningObjectTable(pbc, &obj_tbl);",
        "    if (!ppv) return E_POINTER;\n    *ppv = NULL;\n    if (!pbc || !riid) return E_INVALIDARG;\n" +
        "    hres = IBindCtx_GetRunningObjectTable(pbc, &obj_tbl);")
      .replace("    return CreateGenericComposite(iface, right, composite);", "    return E_NOTIMPL;")
      .replace("        if (SUCCEEDED(res)) res = CreateURLMonikerEx2(iface, right_uri, composite, 0);",
        "        if (SUCCEEDED(res)) {\n            res = CreateURLMonikerEx2(iface, right_uri, composite, 0);\n" +
        "            IUri_Release(right_uri);\n        }")
      .replace("    new_uri_str = malloc(size + sizeof(WCHAR));",
        "    if (size % sizeof(WCHAR)) return STG_E_INVALIDHEADER;\n    new_uri_str = malloc((SIZE_T)size + sizeof(WCHAR));")
      .replace("    hres = IStream_Read(pStm, new_uri_str, size, NULL);",
        "    hres = IStream_Read(pStm, new_uri_str, size, &got);\n" +
        "    if (SUCCEEDED(hres) && got != size) hres = STG_E_READFAULT;"));
  const source = readText(join(wine, "dlls/urlmon/mimefilter.c"));
  const start = indexOf(source, "static BOOL text_richtext_filter(");
  const extension = indexOf(source, "HRESULT find_mime_from_ext(", start);
  const url = indexOf(source, "static HRESULT find_mime_from_url(", extension);
  const end = indexOf(source, "\n}", indexOf(source, "HRESULT WINAPI FindMimeFromData(", url)) + 2;
  const originalSearch = "    for(ptr = end_ptr; ptr >= url; ptr--) {\n        if(*ptr == '.')\n            break;\n    }\n\n    if(ptr < url)";
  const mime = source.slice(url, end);
  indexOf(mime, originalSearch);
  writeFileSync(join(work, "wine-urlmon-mime.inc"), [
    source.slice(0, indexOf(source, "#include")),
    source.slice(start, extension),
    mime.replace(originalSearch, "    ptr = end_ptr;\n    while (ptr > url && *ptr != '.') ptr--;\n    if (*ptr != '.')")
      .replace("    int len, i, any_pos_mime = -1;", "    SIZE_T len;\n    int i, any_pos_mime = -1;"),
  ].join("\n"));
  const wide = join(wine, "dlls/ntdll/wcstring.c");
  const narrow = join(wine, "dlls/ntdll/string.c");
  writeFileSync(join(work, "wine-urlmon-string.inc"), [
    ...["memcpy", "memcmp"].map(name => wineFunction(narrow, name)),
    ...["wcscmp", "wcschr", "wcscspn", "wcscpy"].map(name => wineFunction(wide, name)),
  ].join("\n\n"));
  // Wine's WinRT URI wraps the same IUri parser as CreateUri.
  const main = readText(join(wine,"dlls/iertutil/main.c"));
  const macros = readText(join(wine,"dlls/iertutil/private.h"));
  const idl = readText(join(wine,"include/windows.foundation.idl"));
  writeFileSync(join(work,"wine-urlmon-runtime.inc"),[
    main.slice(0,indexOf(main,"#include")),
    declareInspectableInterface(idl,"IUriRuntimeClass"),
    declareInspectableInterface(idl,"IUriRuntimeClassFactory"),
    macros.slice(indexOf(macros,"#define DEFINE_IINSPECTABLE_("),indexOf(macros,"extern HRESULT Uri_Construct")),
    main.slice(indexOf(main,"struct uri\n"),indexOf(main,"typedef struct\n"))
      .replace("    if (!uri_string)", "    if (!instance) return E_POINTER;\n    *instance = NULL;\n    if (!uri_string)"),
    main.slice(indexOf(main,"HRESULT WINAPI DllGetActivationFactory("))
      .replace("    *factory = &iertutil.", "    if (!factory) return E_POINTER;\n    *factory = NULL;\n" +
        "    if (!is_uri_class(classid)) return CLASS_E_CLASSNOTAVAILABLE;\n    *factory = &iertutil."),
  ].join("\n"));
  writeFileSync(join(work, "urlmon-combase.def"), "LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\nCoTaskMemFree\nWindowsCreateString\nWindowsGetStringRawBuffer\n");
  writeFileSync(join(work, "urlmon.def"),
    "LIBRARY urlmon.dll\nEXPORTS\nFindMimeFromData @2\nCreateUri @1\nCreateIUriBuilder @3\n" +
    "RegisterBindStatusCallback @4\nRevokeBindStatusCallback @5\n" +
    "CreateURLMonikerEx @6\nCreateURLMonikerEx2 @7\nCreateURLMoniker @8\nDllGetActivationFactory @9\n" +
    "PrivateCoInternetCombineIUri @10\nCoInternetCombineIUri=PrivateCoInternetCombineIUri @11\n" +
    "CoInternetCreateSecurityManager @12\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("dlltool", "-m", "i386:x86-64", "-d", "urlmon-combase.def", "-l", "urlmon-combase.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon.c"), "-o", "urlmon.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-uri.c"), "-o", "urlmon-uri.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-runtime.c"), "-o", "urlmon-runtime.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-bind.c"), "-o", "urlmon-bind.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-moniker.c"), "-o", "urlmon-moniker.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-security.c"), "-o", "urlmon-security.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:urlmon.dll", "/def:urlmon.def", "urlmon.obj", "urlmon-uri.obj", "urlmon-bind.obj", "urlmon-moniker.obj",
    "urlmon-runtime.obj", "urlmon-security.obj", "guest-gui.obj", "advapi32.lib", "kernel32.lib", "urlmon-combase.lib", "oleaut32.lib", "ucrtbase.lib", "ntdll.lib");
  copyFileSync(join(work, "urlmon.dll"), join(out, "urlmon.dll"));
  // Keep IUri construction and composition on the same Wine object layout.
  writeFileSync(join(work,"iertutil.def"),
    "LIBRARY iertutil.dll\nEXPORTS\nCreateIUriBuilder=urlmon.CreateIUriBuilder @115\n" +
    "CreateUri=urlmon.CreateUri @116\nPrivateCoInternetCombineIUri=urlmon.PrivateCoInternetCombineIUri @189\n");
  // LLD needs one object input to emit a forwarder-only PE.
  writeFileSync(join(work,"iertutil.c"),"");
  run("cc","-target","x86_64-windows-gnu","-c","iertutil.c","-o","iertutil.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
      "/out:iertutil.dll","/def:iertutil.def","iertutil.obj");
  copyFileSync(join(work,"iertutil.dll"),join(out,"iertutil.dll"));
}
