import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

// Use only the read-only defaults installed by Wine for a new prefix. The
// browser never needs to read or write the machine's Windows product policy.
export function buildWinePolicy(zig,wine,work) {
  const inf=readText(join(wine,"loader/wine.inf.in")).replaceAll("\r","");
  const start=indexOf(inf,"\n[LicenseInformation]\n")+"\n[LicenseInformation]\n".length;
  const lines=inf.slice(start,indexOf(inf,"\n[",start)).split("\n").filter(s=>s && !s.startsWith(";"));
  if (!lines.length) throw Error("Missing Wine LicenseInformation defaults");
  const entries=lines.map(line=>{
    const m=/^HKLM,Software\\Wine\\LicenseInformation,"([a-zA-Z0-9-]+)",(?:0x10001,(0x[0-9a-fA-F]+|[0-9]+)|,"([a-zA-Z0-9-]*)")$/.exec(line);
    if (!m) throw Error("Review Wine LicenseInformation entry "+line);
    const [,name,dword,string]=m;
    if (dword===undefined) return '    {L"'+name+'",REG_SZ,L"'+string+'",sizeof(L"'+string+'")},';
    if (Number(dword)>0xffffffff) throw Error("Invalid Wine policy DWORD");
    return '    {L"'+name+'",REG_DWORD,&(const DWORD){'+Number(dword)+'u},sizeof(DWORD)},';
  });
  const registry=readText(join(wine,"dlls/ntdll/unix/registry.c"));
  const nt=registry.slice(indexOf(registry,"NTSTATUS WINAPI NtQueryLicenseValue("));
  // Keep Wine's status / size reporting. The prefix is immutable, so use the
  // build-time data directly instead of opening a server key and allocating
  // a temporary KEY_VALUE_PARTIAL_INFORMATION for every query.
  const validate=nt.slice(indexOf(nt,"    if (!name ||"),indexOf(nt,"    info_length ="));
  const report=nt.slice(indexOf(nt,"            if (type) *type"),indexOf(nt,"        NtClose("));
  writeFileSync(join(work,"wine-policy.c"),[
    registry.slice(0,indexOf(registry,"*/")+2),
    "#define __fastfail execute_policy_header_fastfail",
    '#include "ntstatus.h"', '#include "windef.h"', '#include "winternl.h"',
    'static const struct policy_value { const WCHAR *name; ULONG Type; const void *Data; ULONG DataLength; } values[] = {',
    ...entries, "};",
    nt.slice(0,indexOf(nt,"    static const WCHAR nameW[]")),
    validate,
    "    if (name->Length & 1) return STATUS_INVALID_PARAMETER;",
    "    for (unsigned i=0; i<sizeof(values)/sizeof(*values); ++i)",
    "    {",
    "        const struct policy_value *info = &values[i];",
    "        unsigned j=0;",
    "        while (j<name->Length/sizeof(WCHAR) && info->name[j])",
    "        {",
    "            WCHAR a=name->Buffer[j], b=info->name[j];",
    "            if (a>='A' && a<='Z') a+='a'-'A';",
    "            if (b>='A' && b<='Z') b+='a'-'A';",
    "            if (a!=b) break;",
    "            ++j;",
    "        }",
    "        if (!info->name[j] && j*sizeof(WCHAR)==name->Length)",
    "        {",
    "            NTSTATUS status = length<info->DataLength ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;",
    "            if (!status && !data) return STATUS_ACCESS_VIOLATION;",
    report.replace("memcpy(","__builtin_memcpy(").replace(/(\s*)\}\s*$/, "\n            return status;\n        }"),
    "    }",
    "    return STATUS_OBJECT_NAME_NOT_FOUND;",
    "}",
    "extern __typeof__(NtQueryLicenseValue) ZwQueryLicenseValue __attribute__((alias(\"NtQueryLicenseValue\")));",
  ].join("\n"));
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-I",join(wine,"include"),
    "-c","wine-policy.c","-o","wine-policy.obj"],work);
  return "wine-policy.obj";
}
