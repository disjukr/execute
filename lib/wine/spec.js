// Read the named and ordinal exports visible to one PE architecture.
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

export function wineSpec(wine,stem,x86) {
  const rows=new Map();
  const file=join(wine,stem,stem+".spec");
  if (existsSync(file)) for (const [i,line] of readFileSync(file,"utf8").split(/\r?\n/).entries()) {
    const m=/^(@|\d+)\s+(\w+)\s+((?:-[^\s]+\s+)*)([^\s(]+)\s*(?:\(([^)]*)\))?\s*(\S+)?/.exec(line.split("#")[0].trim());
    if (!m) continue;
    const [,ordinal,type,flags,name,parameters,target]=m;
    const arch=flags.match(/-arch=([^\s]+)/)?.[1].split(",") ?? [];
    const matches=a=>(x86 ? ["win32","i386"] : ["win64","x86_64"]).includes(a);
    const other=x86 ? /-(x86_64|win64|arm|arm64)\s/ : /-(i386|win32|arm|arm64)\s/;
    if (other.test(flags) || arch.some(a=>a[0]==="!" && matches(a.slice(1))) ||
        (arch.some(a=>a[0]!=="!") && !arch.some(matches))) continue;
    let route="source-review";
    if (type==="stub") route="wine-stub";
    else if (flags.includes("-import") || target?.includes(".")) route="wine-import-or-forward";
    const row={route,type,name,ordinal,target:target ?? "",importName:flags.includes("-import") ? target ?? name : null,
      parameters:parameters?.trim().split(/\s+/).filter(Boolean),
      location:stem+"/"+stem+".spec:"+(i+1)};
    if (name!=="@" && !flags.includes("-noname")) rows.set(name,row);
    if (ordinal!=="@") rows.set("#"+ordinal,row);
  }
  return rows;
}

export function importCatalog(wine,x86,stems) {
  // Eager imports of known Windows functions can stay dormant until called.
  // Keep data imports, missing third-party DLLs and unknown symbols strict.
  const known=[];
  for (const stem of stems) {
    const functions=[];
    for (const [key,{type}] of wineSpec(join(wine,"dlls"),stem,x86)) {
      // Wine generates callable fail-on-use entries for "stub" too.
      // The PE32 loader reserves the same delayed fault for these names,
      // without advertising the symbols to GetProcAddress.
      if ((x86 && type==="stub") || ["stdcall","cdecl","varargs","thiscall","fastcall"].includes(type))
        functions.push(key.startsWith("#") ? Number(key.slice(1)) : key);
    }
    if (!functions.length) throw Error("No functions in "+stem+".spec");
    known.push([stem+".dll",functions]);
  }
  const name=x86 ? "wow64Imports" : "amd64Imports";
  return "const "+name+" = new Map("+
    JSON.stringify(known)+".map(([dll,keys])=>[dll,new Set(keys)]));\n";
}

export const desktopImports = [
  "kernel32", "msvcrt", "ucrtbase", "secur32", "gdi32", "user32", "comctl32", "dwmapi", "shell32", "gdiplus", "winmm",
  "msimg32", "windowscodecs", "opengl32", "vulkan-1", "dsound", "oleacc", "dinput8", "usp10", "xinput9_1_0",
  "setupapi", "cfgmgr32", "winhttp", "wininet", "wintrust", "mpr", "avicap32", "ncrypt", "dbghelp", "comdlg32", "uxtheme",
  "ws2_32", "wsock32", "advapi32", "ole32", "oleaut32", "shlwapi", "crypt32", "imm32", "version",
];
