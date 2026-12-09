import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildUrlmon(zig, wine, work, out, wineFunction) {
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
  writeFileSync(join(work, "urlmon.def"), "LIBRARY urlmon.dll\nEXPORTS\nFindMimeFromData\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("dlltool", "-m", "i386:x86-64", "-d", "urlmon-combase.def", "-l", "urlmon-combase.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
    "-iquote", work, "-c", join(import.meta.dirname, "urlmon.c"), "-o", "urlmon.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:urlmon.dll", "/def:urlmon.def", "urlmon.obj", "kernel32.lib", "urlmon-combase.lib");
  copyFileSync(join(work, "urlmon.dll"), join(out, "urlmon.dll"));
}
