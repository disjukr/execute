import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf, readText, runCommand} from "../../build-tools.js";

export const nativeLibraryExports = [
  "A_SHAInit", "A_SHAUpdate", "A_SHAFinal", "MD5Init", "MD5Update", "MD5Final",
  "memchr", "memmove_s", "strchr", "strncmp", "_ultoa", "_ui64toa", "_atoi64", "isdigit",
  "RtlRandom", "RtlRandomEx",
];

// These are NTDLL exports in their own right. The NT loader can call them
// before the application imports a CRT, so keep them independent of UCRT.
export function buildNativeLibrary(zig, wine, work) {
  const dir=join(wine,"dlls/ntdll");
  const strings=readText(join(dir,"string.c"));
  const rtl=readText(join(dir,"rtl.c"));
  function section(source,first,last="\n}") {
    const start=indexOf(source,first);
    return source.slice(start,indexOf(source,last,start)+last.length);
  }
  writeFileSync(join(work,"native-string.c"),[
    '#define _CRTBLD', '#define memmove_s header_memmove_s',
    '#include "windef.h"', '#include "winbase.h"', '#include "winnls.h"', '#include <errno.h>', '#include <string.h>',
    '#define WARN(...) ((void)0)', '#define FIXME(...) ((void)0)',
    '#undef isdigit', '#undef memmove_s',
    section(strings,"static const unsigned short ctypes[257]","\n};"),
    ...["void * __cdecl memchr(", "errno_t __cdecl memmove_s(", "char * __cdecl strchr(",
        "int __cdecl strncmp(", "LONGLONG __cdecl _atoi64("].map(start=>section(strings,start)),
    section(strings,"int __cdecl isdigit(").replace("return ctypes[c + 1]", "return c < 0 || c > 255 ? 0 : ctypes[c + 1]"),
    ...["char * __cdecl _ultoa(", "char * __cdecl _ui64toa("].map(start=>
      section(strings,start).replace("__msvcrt_ulong","ULONG").replace("\n{","\n{\n    if (!str || radix < 2 || radix > 36) return NULL;")),
    section(rtl,"ULONG WINAPI RtlRandom ("),
    section(rtl,"ULONG WINAPI RtlRandomEx("),
  ].join("\n\n"));
  const compile=(file,out)=>runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2",
    "-ffreestanding","-fno-builtin","-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__",
    "-D__fastfail=execute_"+out.replace(/[^a-z]/g,"_")+"_fastfail",
    "-I",join(wine,"include"),"-c",file,"-o",out],work);
  compile("native-string.c","native-string.obj");
  compile(join(dir,"crypt.c"),"native-hash.obj");
  return ["native-string.obj","native-hash.obj"];
}
