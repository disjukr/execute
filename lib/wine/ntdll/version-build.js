import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const versionExports=["RtlGetVersion","RtlGetNtVersionNumbers","RtlGetProductInfo","RtlVerifyVersionInfo","RtlGetSuiteMask",
  "RtlGetCurrentServiceSessionId","RtlImageNtHeaderEx"];

// Shared by RtlGetVersion, the process environment block and KUSER_SHARED_DATA.
export function defaultVersionProfile(source) {
  const start=indexOf(source,"    /* WIN10 */\n    {");
  return source.slice(start,indexOf(source,"\n    },",start)+6);
}

export function buildVersion(zig,wine,work) {
  const source=readText(join(wine,"dlls/ntdll/version.c"));
  function copyFunction(name) {
    const signature=indexOf(source,name+"(");
    const start=source.lastIndexOf("\n",signature)+1;
    const end=indexOf(source,"\n}",signature)+2;
    return source.slice(start,end);
  }
  writeFileSync(join(work,"ntdll-version.c"),source.slice(0,indexOf(source,"#include"))+`
#define __fastfail execute_version_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "ddk/wdm.h"
#include "layout.h"
#define TRACE(...) ((void)0)

/* Match the Wine profile used by KernelBase before manifest adjustments. */
static const RTL_OSVERSIONINFOEXW default_version =
`+defaultVersionProfile(source)+`;
static const RTL_OSVERSIONINFOEXW *const current_version=&default_version;

ULONG WINAPI RtlGetSuiteMask(void)
{
    return ((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->SuiteMask;
}

${readText(join(import.meta.dirname,"service-session.h"))}

/* RtlImageNtHeaderEx permits a caller-supplied span or
 * RTL_IMAGE_NT_HEADER_EX_FLAG_NO_RANGE_CHECK (a mapped module). */
NTSTATUS WINAPI RtlImageNtHeaderEx(ULONG flags,void *base,ULONGLONG size,IMAGE_NT_HEADERS **result)
{
    if (!result) return STATUS_INVALID_PARAMETER;
    *result=NULL;
    if ((flags & ~1u) || !base || base==(void *)-1) return STATUS_INVALID_PARAMETER;
    const IMAGE_DOS_HEADER *dos=base;
    if (!flags && size<sizeof(*dos)) return STATUS_INVALID_IMAGE_FORMAT;
    if (dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<0) return STATUS_INVALID_IMAGE_FORMAT;
    ULONG offset=dos->e_lfanew;
    if (!flags && (offset>size || size-offset<sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)))
        return STATUS_INVALID_IMAGE_FORMAT;
    if ((ULONG_PTR)base>~(ULONG_PTR)0-offset) return STATUS_INVALID_IMAGE_FORMAT;
    IMAGE_NT_HEADERS *nt=(IMAGE_NT_HEADERS *)((BYTE *)base+offset);
    if (nt->Signature!=IMAGE_NT_SIGNATURE) return STATUS_INVALID_IMAGE_FORMAT;
    *result=nt;
    return STATUS_SUCCESS;
}

static void version_copy_string(WCHAR *out,const WCHAR *text)
{
    while ((*out++=*text++)) {}
}

`+[
    copyFunction("RtlGetVersion").replace("wcscpy(","version_copy_string("),
    copyFunction("RtlGetNtVersionNumbers"),
    copyFunction("RtlGetProductInfo"),
    copyFunction("version_update_condition"),
    copyFunction("version_compare_values"),
    copyFunction("RtlVerifyVersionInfo"),
  ].join("\n\n")+"\n");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-I",join(wine,"include"),
    "-iquote",join(import.meta.dirname,"../../process"),
    "-c","ntdll-version.c","-o","ntdll-version.obj"],work);
  return "ntdll-version.obj";
}
