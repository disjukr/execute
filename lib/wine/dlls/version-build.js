import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildVersion(zig, wine, work, out, wineFunction) {
  const source = readText(join(wine, "dlls/kernelbase/version.c"));
  const firstType = indexOf(source, "typedef struct", indexOf(source, " * Version Info Structure"));
  const nextSection = indexOf(source, "/***********************************************************************", firstType);
  const firstQuery = indexOf(source, "static const VS_VERSION_INFO_STRUCT16 *VersionInfo16_FindChild(");
  const lastQuery = indexOf(source, "\n}", indexOf(source, "BOOL WINAPI VerQueryValueW(")) + 2;
  let queries = source.slice(firstQuery, lastQuery);
  function adapt(anchor, original, replacement) {
    const offset = indexOf(queries, original, indexOf(queries, anchor));
    queries = queries.slice(0, offset) + replacement + queries.slice(offset + original.length);
  }
  for (const [type, unit, suffix] of [["16", "char", "A"], ["32", "WCHAR", "W"]]) {
    const condition = "    while ((char *)child < (char *)info + info->wLength )\n    {";
    adapt(`*VersionInfo${type}_FindChild(`, condition, condition + `
        if (!version_node_valid(child, (const BYTE *)info + info->wLength - (const BYTE *)child,
                                FIELD_OFFSET(VS_VERSION_INFO_STRUCT${type}, szKey), sizeof(${unit})))
            return NULL;`);
    adapt(`BOOL WINAPI VerQueryValue${suffix}(`, "if (!pBlock)", "if (!lplpBuffer || !version_root_valid(pBlock))");
  }
  writeFileSync(join(work, "wine-version-layout.inc"), source.slice(firstType, nextSection));
  writeFileSync(join(work, "wine-version-query.inc"), source.slice(0, indexOf(source, "#include")) + queries);
  const wide = join(wine, "dlls/ntdll/wcstring.c");
  const narrow = join(wine, "dlls/ntdll/string.c");
  writeFileSync(join(work, "wine-version-string.inc"), [
    ...["tolower", "_strnicmp", "strlen"].map(name => wineFunction(narrow, name)),
    ...["_wcsnicmp", "_wcsicmp", "wcslen", "wcscmp"].map(name => wineFunction(wide, name)),
  ].join("\n\n"));
  const ansi = ["GetFileVersionInfoSizeExA","GetFileVersionInfoExA","GetFileVersionInfoSizeA","GetFileVersionInfoA"];
  writeFileSync(join(work, "wine-version-ansi.inc"), ansi.map(name =>
    wineFunction(join(wine, "dlls/kernelbase/version.c"), name)
      .replace("UNICODE_STRING filenameW;", "UNICODE_STRING filenameW = {0};")
      .replace("RtlCreateUnicodeStringFromAsciiz(&filenameW, filename);",
        "{ if (!RtlCreateUnicodeStringFromAsciiz(&filenameW, filename)) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; } }")
  ).join("\n\n"));
  writeFileSync(join(work, "version.def"), "LIBRARY version.dll\nEXPORTS\nVerQueryValueA\nVerQueryValueW\n"+
    "GetFileVersionInfoSizeExW\nGetFileVersionInfoExW\nGetFileVersionInfoSizeW\nGetFileVersionInfoW\n"+
    ansi.join("\n")+"\n"+
    "VerLanguageNameA=kernelbase.VerLanguageNameA\nVerLanguageNameW=kernelbase.VerLanguageNameW\nGetFileVersionInfoByHandle\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c", join(import.meta.dirname, "version.c"), "-o", "version.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:version.dll", "/def:version.def", "version.obj", "kernel32.lib", "ntdll.lib");
  copyFileSync(join(work, "version.dll"), join(out, "version.dll"));
}
