import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildSechost(zig, wine, work, out, wineFunction) {
  const source = readText(join(wine, "dlls/sechost/security.c"));
  const declarations = source.slice(indexOf(source, "static const struct"),
    indexOf(source, "static void print_string("));
  let parser = source.slice(indexOf(source, "static BOOL get_computer_sid("),
    indexOf(source, "\n}", indexOf(source, "BOOL WINAPI DECLSPEC_HOTPATCH ConvertStringSecurityDescriptorToSecurityDescriptorW(")) + 2);
  function adapt(original, replacement, count = 1) {
    for (let start = 0; count > 0; count--) {
      const offset = indexOf(parser, original, start);
      parser = parser.slice(0, offset) + replacement + parser.slice(offset + original.length);
      start = offset + replacement.length;
    }
  }
  // The guest is AMD64, so Wine's Win9x version check never applies.
  adapt("    if (GetVersion() & 0x80000000)\n    {\n        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);\n        return FALSE;\n    }\n", "", 2);
  adapt("*GetSidSubAuthorityCount(&local)", "local.SubAuthorityCount");
  adapt("        if (token_count >= 3)\n            return GetSidLengthRequired( token_count - 2 );",
    "        if (token_count >= 3 && token_count <= SID_MAX_SUB_AUTHORITIES + 2)\n" +
    "            return GetSidLengthRequired( token_count - 2 );");
  adapt("    return GetSidLengthRequired( 0 );", "    return 0;");
  adapt("    if (!pisid) /* Simply compute the size */",
    "    if (!*size)\n    {\n        SetLastError( ERROR_INVALID_SID );\n        return FALSE;\n    }\n" +
    "    if (!pisid) /* Simply compute the size */");
  adapt("        *result = wcstoul( string + 2, (WCHAR**)&string, 16 );",
    "        const WCHAR *digits = string + 2;\n" +
    "        *result = wcstoul( digits, (WCHAR**)&string, 16 );\n" +
    "        if (string == digits) return FALSE;");
  adapt("        *result = wcstoul( string, (WCHAR**)&string, 10 );",
    "        const WCHAR *digits = string;\n" +
    "        *result = wcstoul( digits, (WCHAR**)&string, 10 );\n" +
    "        if (string == digits) return FALSE;");
  adapt("    *sid = LocalAlloc( 0, size );", "    SID *parsed = LocalAlloc( 0, size );\n" +
    "    if (!parsed)\n    {\n        SetLastError( ERROR_NOT_ENOUGH_MEMORY );\n        return FALSE;\n    }");
  adapt("    if (!parse_sid( string, NULL, *sid, &size ))\n    {\n        LocalFree( *sid );\n        return FALSE;\n    }",
    "    if (!parse_sid( string, NULL, parsed, &size ))\n    {\n        LocalFree(parsed);\n        return FALSE;\n    }\n    *sid = parsed;");
  adapt("        else if (*string == 'A')", "        else if (*string == 'A' && string[1])");
  adapt("        if (*lptoken)\n            lptoken--;",
    "        if (*lptoken)\n        {\n" +
    "            if (lptoken == string)\n            {\n" +
    "                SetLastError( ERROR_INVALID_PARAMETER );\n                goto out;\n            }\n" +
    "            lptoken--;\n        }");
  adapt("                *size += bytes;", "                if (bytes > MAXDWORD - *size)\n                {\n" +
    "                    SetLastError( ERROR_INVALID_PARAMETER );\n                    goto out;\n                }\n" +
    "                *size += bytes;", 4);
  adapt("        length += acesize;", "        if (acesize > 0xffff - length) goto err;\n        length += acesize;");
  adapt("    psd = *sd = LocalAlloc( GMEM_ZEROINIT, size );", "    psd = LocalAlloc( LMEM_ZEROINIT, size );");
  adapt("    if (ret_size) *ret_size = size;", "    *sd = psd;\n    if (ret_size) *ret_size = size;");
  const service = join(wine, "dlls/sechost/service.c");
  // The guest has no svcctl RPC endpoint. Use Wine's exception translation
  // for a failed binding and for attempts to close an unbound context.
  function serviceCall(name, failure) {
    const body = wineFunction(service, name);
    const start = indexOf(body, "    __TRY");
    const end = indexOf(body, "    __ENDTRY") + "    __ENDTRY".length;
    return (body.slice(0,start) + "    err = map_exception_code( " + failure + " );" + body.slice(end))
      .replace("SC_RPC_HANDLE handle", "SC_HANDLE handle");
  }
  writeFileSync(join(work, "wine-sechost-sddl.inc"), [
    source.slice(0, indexOf(source, "#include")),
    declarations,
    parser,
    wineFunction(join(wine, "dlls/sechost/security.c"), "print_string"),
    wineFunction(join(wine, "dlls/ntdll/sec.c"), "RtlSubAuthoritySid"),
    wineFunction(join(wine, "dlls/ntdll/sec.c"), "RtlSubAuthorityCountSid"),
    wineFunction(join(wine, "dlls/kernelbase/security.c"), "GetSidSubAuthority"),
    wineFunction(join(wine, "dlls/kernelbase/security.c"), "GetSidSubAuthorityCount"),
    wineFunction(join(wine, "dlls/advapi32/registry.c"), "RegOpenKeyW"),
    wineFunction(service, "map_exception_code"),
    wineFunction(service, "set_error"),
    serviceCall("OpenSCManagerW", "RPC_S_SERVER_UNAVAILABLE"),
    serviceCall("CloseServiceHandle", "RPC_S_INVALID_BINDING"),
  ].join("\n"));

  const security=join(wine,"dlls/sechost/security.c");
  const numericSid=wineFunction(security,"print_sid_numeric")
    .replace("    WCHAR buf[26];\n","")
    .replace(/    swprintf\( buf,[\s\S]*?\);\n    print_string\(buf, -1, pwptr, plen\);/,
      '    print_string(L"S-", 2, pwptr, plen);\n'+
      '    print_sid_decimal(pisid->Revision, pwptr, plen);\n'+
      '    print_string(L"-", 1, pwptr, plen);\n'+
      '    print_sid_decimal(MAKELONG(MAKEWORD(pisid->IdentifierAuthority.Value[5], pisid->IdentifierAuthority.Value[4]),\n'+
      '                                MAKEWORD(pisid->IdentifierAuthority.Value[3], pisid->IdentifierAuthority.Value[2])), pwptr, plen);')
    .replace(/        swprintf\( buf,[^\n]*\n        print_string\(buf, -1, pwptr, plen\);/,
      '        print_string(L"-", 1, pwptr, plen);\n'+
      '        print_sid_decimal(pisid->SubAuthority[i], pwptr, plen);');
  const convertSid=wineFunction(security,"ConvertSidToStringSidW")
    .replace("    len = 0;", "    if (!pstr) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }")
    .replace("    print_sid_numeric( sid, &wptr, NULL );",
      "    if (!wstr) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }\n    print_sid_numeric( sid, &wptr, NULL );");
  writeFileSync(join(work,"wine-sechost-print-sid.inc"),[numericSid,convertSid].join("\n\n"));

  const wcstring = join(wine, "dlls/ntdll/wcstring.c");
  const stringSource = readText(wcstring);
  const wcstoulStart = indexOf(stringSource, "__msvcrt_ulong __cdecl wcstoul(");
  writeFileSync(join(work, "wine-sechost-string.inc"), [
    wineFunction(join(wine, "dlls/ntdll/string.c"), "memcpy"),
    ...["_wcsnicmp", "wcslen", "wcsncmp", "wctoint"].map(name => wineFunction(wcstring, name)),
    stringSource.slice(wcstoulStart, indexOf(stringSource, "\n}", wcstoulStart) + 2),
  ].join("\n\n"));
  writeFileSync(join(work, "sechost.def"), "LIBRARY sechost.dll\nEXPORTS\n" +
    "ConvertStringSecurityDescriptorToSecurityDescriptorW @1\nConvertStringSidToSidW @2\n" +
    "GetSidSubAuthority @3\nGetSidSubAuthorityCount @4\nRegOpenKeyW @5\n" +
    "CreateProcessAsUserW=kernel32.CreateProcessAsUserW @6\nDecryptFileW @7\nDuplicateEncryptionInfoFile @8\n" +
    "OpenSCManagerW @9\nCloseServiceHandle @10\n" +
    "LsaLookupOpenLocalPolicy @11\nLsaLookupGetDomainInfo @12\n" +
    "LsaLookupClose @13\nLsaLookupFreeMemory @14\nConvertSidToStringSidW @15\n" +
    "QueryTransientObjectSecurityDescriptor @16\nFreeTransientObjectSecurityDescriptor @17\n" +
    "RegisterTraceGuidsA=advapi32.RegisterTraceGuidsA @18\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c", join(import.meta.dirname, "sechost.c"), "-o", "sechost.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:sechost.dll", "/def:sechost.def", "sechost.obj", "kernelbase.lib", "kernel32.lib");
  copyFileSync(join(work, "sechost.dll"), join(out, "sechost.dll"));
}
