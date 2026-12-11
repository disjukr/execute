import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const versionExports=["RtlGetVersion","RtlVerifyVersionInfo"];

export function buildVersion(zig,wine,work) {
  const source=readText(join(wine,"dlls/ntdll/version.c"));
  function copyFunction(name) {
    const signature=indexOf(source,name+"(");
    const start=source.lastIndexOf("\n",signature)+1;
    const end=indexOf(source,"\n}",signature)+2;
    return source.slice(start,end);
  }
  const profile=indexOf(source,"    /* WIN10 */\n    {");
  const profileEnd=indexOf(source,"\n    },",profile)+6;
  writeFileSync(join(work,"ntdll-version.c"),source.slice(0,indexOf(source,"#include"))+`
#define __fastfail execute_version_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#define TRACE(...) ((void)0)

/* Match the Wine profile used by KernelBase before manifest adjustments. */
static const RTL_OSVERSIONINFOEXW default_version =
`+source.slice(profile,profileEnd)+`;
static const RTL_OSVERSIONINFOEXW *const current_version=&default_version;

static void version_copy_string(WCHAR *out,const WCHAR *text)
{
    while ((*out++=*text++)) {}
}

`+[
    copyFunction("RtlGetVersion").replace("wcscpy(","version_copy_string("),
    copyFunction("version_update_condition"),
    copyFunction("version_compare_values"),
    copyFunction("RtlVerifyVersionInfo"),
  ].join("\n\n")+"\n");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-I",join(wine,"include"),
    "-c","ntdll-version.c","-o","ntdll-version.obj"],work);
  return "ntdll-version.obj";
}
