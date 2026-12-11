import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildUrlmon(zig, wine, work, out, wineFunction) {
  const uri = readText(join(wine, "dlls/iertutil/uri.c"));
  // Use Wine's parser, canonicalizer and IUri vtable. Expose only interfaces
  // implemented here (no builder factory, persistence or cross-process marshal).
  const query = indexOf(uri, "    }else if(IsEqualGUID(&IID_IUriBuilderFactory,");
  const identity = indexOf(uri, "    }else if(IsEqualGUID(&IID_IUriObj,", query);
  const construct = indexOf(uri, "HRESULT Uri_Construct(");
  const create = indexOf(uri, "HRESULT WINAPI CreateUri(");
  writeFileSync(join(work, "wine-urlmon-uri.inc"), [
    uri.slice(0, indexOf(uri, "#include")),
    uri.slice(indexOf(uri, "#define URI_DISPLAY_NO_ABSOLUTE_URI"), query),
    uri.slice(identity, indexOf(uri, "static inline Uri* impl_from_IUriBuilderFactory(")),
    uri.slice(construct, indexOf(uri, "\n}", create) + 2)
      .replace(/^    ret->(?:IUriBuilderFactory|IPersistStream|IMarshal)_iface\.lpVtbl = .*;$/gm, ""),
  ].join("\n").replace("RtlIpv4StringToAddressW(host, FALSE, &terminator", "RtlIpv4StringToAddressW(host, FALSE, (LPWSTR *)&terminator")
    .replaceAll("    if(dwFlags != 0 && dwFlags != Uri_DISPLAY_NO_FRAGMENT",
    "    if (dwFlags == Uri_PUNYCODE_IDN_HOST && !uri_idn(\"IdnToAscii\")) return E_NOTIMPL;\n" +
    "    if(dwFlags != 0 && dwFlags != Uri_DISPLAY_NO_FRAGMENT"));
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
    ...["wcscmp", "wcschr", "wcscspn"].map(name => wineFunction(wide, name)),
  ].join("\n\n"));
  writeFileSync(join(work, "urlmon-combase.def"), "LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\nCoTaskMemFree\n");
  writeFileSync(join(work, "urlmon.def"), "LIBRARY urlmon.dll\nEXPORTS\nFindMimeFromData\nCreateUri\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("dlltool", "-m", "i386:x86-64", "-d", "urlmon-combase.def", "-l", "urlmon-combase.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon.c"), "-o", "urlmon.obj");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon-uri.c"), "-o", "urlmon-uri.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:urlmon.dll", "/def:urlmon.def", "urlmon.obj", "urlmon-uri.obj", "kernel32.lib", "urlmon-combase.lib",
    "oleaut32.lib", "ucrtbase.lib", "ntdll.lib");
  copyFileSync(join(work, "urlmon.dll"), join(out, "urlmon.dll"));
}
