import { cpSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";
import { symcryptHashObjects } from "./bcrypt-build.js";

const here = import.meta.dirname;

// The guest provider only accepts CRYPT_VERIFYCONTEXT. Exclude persistent
// keysets, including rsaenh's implicit registry writes when keys are imported.
function verificationProvider(path) {
  let source = readText(path);
  function replaceBlock(start, end, replacement = "") {
    const begin = indexOf(source, start);
    source = source.slice(0, begin) + replacement + source.slice(indexOf(source, end, begin), source.length);
  }
  replaceBlock("static LPCSTR map_key_spec_to_key_pair_name(", "static void release_key_container_keys(");
  replaceBlock("    if (!(pKeyContainer->dwFlags & CRYPT_VERIFYCONTEXT))", "    free( pKeyContainer );",
    "    release_key_container_keys(pKeyContainer);\n");
  replaceBlock("        /* The new key container has to be inserted", "    }\n\n    return hKeyContainer;");
  replaceBlock("static BOOL read_key_value(", "static BOOL build_hash_signature(");
  replaceBlock("    CHAR szKeyContainerName[MAX_PATH];", "    if (*phProv != (HCRYPTPROV)INVALID_HANDLE_VALUE) {",
    "    if (!(dwFlags & CRYPT_VERIFYCONTEXT) || (pszContainer && *pszContainer)) return FALSE;\n" +
    '    *phProv = new_key_container("", dwFlags, pVTable);\n');
  replaceBlock("    if (fStoreKey)\n", "\n}");
  replaceBlock("        case PP_ENUMCONTAINERS:", "        case PP_ENUMALGS:",
    "        case PP_ENUMCONTAINERS: SetLastError(ERROR_NO_MORE_ITEMS); return FALSE;\n");
  replaceBlock("        case PP_KEYSET_SEC_DESCR:", "        default:",
    "        case PP_KEYSET_SEC_DESCR: SetLastError(NTE_BAD_KEYSET); return FALSE;\n");
  replaceBlock("    case PP_KEYSET_SEC_DESCR:\n    {", "\n    default:",
    "    case PP_KEYSET_SEC_DESCR: SetLastError(NTE_BAD_KEYSET); return FALSE;");
  // Request the padding at once. Only zero bytes need a second trip across
  // the web boundary. Never use an incomplete result on a failed RNG call.
  source = source.replace("    abBuffer[1] = RSAENH_PKC_BLOCKTYPE;",
      "    abBuffer[1] = RSAENH_PKC_BLOCKTYPE;\n    if (!RtlGenRandom(abBuffer + 2, dwBufferLen - dwDataLen - 3)) return FALSE;")
    .replace("do RtlGenRandom(&abBuffer[i], 1); while (!abBuffer[i]);",
      "while (!abBuffer[i]) if (!RtlGenRandom(&abBuffer[i], 1)) return FALSE;")
    .replace("    RtlGenRandom(pbSeed, dwHashLen);", "    if (!(result = RtlGenRandom(pbSeed, dwHashLen))) goto done;")
    .replace("                RtlGenRandom(pCryptKey->abKeyValue, RSAENH_MAX_KEY_SIZE);",
      "                if (!RtlGenRandom(pCryptKey->abKeyValue, RSAENH_MAX_KEY_SIZE)) {\n" +
      "                    RSAENH_CPDestroyKey(hProv, *phKey);\n                    *phKey=0;\n                    return FALSE;\n                }");
  return source.replace('        FIXME("unimplemented parameter %08lx\\n", dwParam);', "        SetLastError(NTE_BAD_TYPE);");
}

export function buildCryptsp(zig, wine, work, out) {
  const dir = join(wine, "dlls/rsaenh");
  const symcrypt = join(wine, "libs/symcrypt");
  const provider = ["handle", "implglue", "rsaenh"].map(name =>
    (name === "rsaenh" ? verificationProvider(join(dir, name + ".c")) : readText(join(dir, name + ".c")))
      .replaceAll('#include "wine/debug.h"', "")
      .replaceAll('#include "rpcproxy.h"', "")
      .replace(/^    lpTable->mutex\.DebugInfo->Spare\[0\] = .*;$/gm, "")
      .replaceAll("RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO", "0")
      .replaceAll("lstrcpynA(", "provider_copy(")
  );
  const header = readText(join(wine, "include/wincrypt.h"));
  provider.unshift(header.slice(indexOf(header, "typedef struct _VTableProvStruc {"),
    indexOf(header, "*PVTableProvStruc;") + "*PVTableProvStruc;".length));
  writeFileSync(join(work, "wine-rsaenh.inc"), provider.join("\n\n"));
  // The PE linker cannot merge multiple weak references to a callback.
  // implglue supplies this function unconditionally for the guest provider.
  const include = join(work, "cryptsp-include");
  cpSync(join(symcrypt, "inc"), include, {recursive: true});
  writeFileSync(join(include, "symcrypt.h"), readText(join(symcrypt, "inc/symcrypt.h"))
    .replace("SYMCRYPT_WEAK_SYMBOL\nSymCryptCallbackRandom(", "SymCryptCallbackRandom("));
  const run = (...args) => runCommand([zig, ...args], work);
  const objects = symcryptHashObjects.map(stem => "bcrypt-" + stem + ".obj");
  function compile(path, stem) {
    const obj = "cryptsp-" + stem + ".obj";
    run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
      "-ffunction-sections", "-fdata-sections", "-D_Analysis_noreturn_=", "-D_CRTBLD", "-DNDEBUG", "-include", "stdint.h",
      "-I", include, "-I", join(symcrypt, "lib"), "-iquote", ".", "-iquote", dir,
      "-c", path, "-o", obj);
    objects.push(obj);
  }
  compile(join(here, "cryptsp.c"), "provider");
  for (const stem of ["aes-c", "aes-default", "aes-default-bc", "aes-key", "blockciphermodes", "ghash", "gcm", "ScsTable",
    "ec_internal_curve_params", "recoding", "3des", "DesTables", "AesTables", "rc2", "rc4", "a_dispatch", "crt", "gen_int",
    "fdef_general", "fdef_int", "fdef_mod", "fdef369_mod", "modexp", "primes", "rsakey", "scsTools"])
    compile(join(symcrypt, "lib", stem + ".c"), stem);
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib", "/opt:ref", "/dynamicbase",
    "/out:cryptsp.dll", "/implib:cryptsp.lib", "/def:" + join(here, "cryptsp.def"), ...objects,
    "kernel32.lib", "ntdll.lib", "bcrypt.lib");
  writeFileSync(join(out, "cryptsp.dll"), readFileSync(join(work, "cryptsp.dll")));
}
