import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

const here = import.meta.dirname;
const hashIds = "SHA256|SHA384|SHA512|SHA1|MD5|MD4|MD2|RNG";

export const symcryptHashObjects = ["sha256", "sha512", "sha1", "md2", "md4", "md5", "hash", "hmac",
    "libmain", "FatalIntercept", "env_windowsUserModeWin8_1", "equal", "marvin32", "selftest"];

export function buildBcrypt(zig, wine, work, out, wineFunction) {
  const path = join(wine, "dlls/bcrypt/bcrypt_main.c");
  const source = readText(path);
  const declarationsStart = indexOf(source, "#define MAGIC_ALG ");
  const algorithmsStart = indexOf(source, "enum alg_id\n{", declarationsStart);
  const hashesStart = indexOf(source, "    ALG_ID_SHA256,", algorithmsStart);
  const hashesEnd = indexOf(source, "    /* asymmetric encryption */", hashesStart);
  const hashTypes = source.slice(declarationsStart, algorithmsStart) +
    "enum alg_id\n{\n" + source.slice(hashesStart, hashesEnd) + "    ALG_ID_RNG,\n};\n\n" +
    source.slice(indexOf(source, "#define HASH_FLAG_HMAC", hashesEnd), indexOf(source, "struct des_key\n{", hashesEnd));

  const algorithmsTable = indexOf(source, "builtin_algorithms[] =");
  const algorithmsEnd = indexOf(source, "\n};", algorithmsTable);
  const algorithmsTypes = source.slice(source.lastIndexOf("static const struct", algorithmsTable),
    indexOf(source, "\n{", algorithmsTable));
  const hashAlgorithms = source.slice(algorithmsTable, algorithmsEnd).match(
    new RegExp("^    \\{ BCRYPT_(?:" + hashIds + ")_ALGORITHM,.*$", "gm"),
  );
  if (hashAlgorithms?.length !== 8) throw Error("Missing Wine BCrypt hash algorithms");

  const pseudoStart = indexOf(source, "pseudo_algorithms[] =");
  const pseudoRows = source.slice(indexOf(source, "\n{\n", pseudoStart) + 3, indexOf(source, "\n};", pseudoStart))
    .split("\n");
  const hashPseudo = new RegExp("ALG_ID_(?:" + hashIds + ")\\b");
  const pseudoAlgorithms = pseudoRows.flatMap((row, i) => hashPseudo.test(row) ? ["    [" + i + "] = " + row.trim()] : []);
  if (pseudoAlgorithms.length !== 15) throw Error("Missing Wine BCrypt hash pseudo-handles");

  const funcs = [
    "is_alg_pseudo_handle", "get_object", "get_alg_object", "get_hash_object", "create_algorithm",
    "get_dword_property", "get_generic_alg_property", "get_hash_property", "BCryptGetProperty", "BCryptGenRandom",
    "BCryptOpenAlgorithmProvider", "secure_zero", "destroy_object", "BCryptCloseAlgorithmProvider",
    "prepare_hash", "get_hash_from_alg", "create_hash", "BCryptCreateHash", "destroy_hash",
    "BCryptDestroyHash", "hash_data", "BCryptHashData", "finish_hash", "BCryptFinishHash",
  ].map(name => {
    const fn = wineFunction(path, name);
    if (name === "get_generic_alg_property") return fn.replace("lstrlenW(", "wcslen(");
    if (name === "BCryptGetProperty") {
      // This build has no key providers. All of its algorithms use Wine's generic properties.
      return fn.slice(0,indexOf(fn,"    case MAGIC_KEY:")).replace("get_alg_property( alg,", "get_generic_alg_property( alg->id,") +
        fn.slice(indexOf(fn,"    case MAGIC_HASH:"));
    }
    if (name === "get_object") {
      const pos = indexOf(fn, "    idx = (ULONG_PTR)handle >> 4;");
      return fn.slice(0, pos) + "    if (magic && magic != MAGIC_ALG) return NULL;\n" + fn.slice(pos);
    }
    if (name === "prepare_hash") {
      const pos = indexOf(fn, "\n{\n") + 3;
      return fn.slice(0, pos) + "    SymCryptInit();\n" + fn.slice(pos);
    }
    if (name === "create_hash") {
      const pos = indexOf(fn, "    if (secret &&");
      return fn.slice(0, pos) + "    if (!secret && secret_len) return STATUS_INVALID_PARAMETER;\n" + fn.slice(pos);
    }
    if (name === "BCryptHashData") {
      const pos = indexOf(fn, "    hash_data(");
      return fn.slice(0, pos) + "    if (!input && size) return STATUS_INVALID_PARAMETER;\n" + fn.slice(pos);
    }
    return fn;
  });
  writeFileSync(join(work, "wine-bcrypt-hash.inc"), [
    hashTypes,
    algorithmsTypes + "\n{\n" + hashAlgorithms.join("\n") + "\n};",
    "static const struct algorithm pseudo_algorithms[] =\n{\n" + pseudoAlgorithms.join("\n") + "\n};",
    ...funcs,
  ].join("\n\n"));

  // Keep Wine's SHA-1 calculation next to the existing guest SymCrypt
  // implementation. NTDLL supplies Unicode case mapping and SID sizing.
  writeFileSync(join(work, "wine-service-sid.inc"),
    wineFunction(join(wine, "dlls/ntdll/sec.c"), "RtlCreateServiceSid")
      .replace("    SymCryptSha1(", "    SymCryptInit();\n    SymCryptSha1("));

  const memory = join(wine, "dlls/ntdll/string.c");
  writeFileSync(join(work, "wine-bcrypt-memory.inc"), ["memchr", "memcpy", "memmove", "memcmp", "memset_aligned_32", "memset"]
    .map(name => wineFunction(memory, name)).concat(["wcscmp","wcslen"].map(name => wineFunction(join(wine, "dlls/ntdll/wcstring.c"), name))).join("\n\n"));
  const symcrypt = join(wine, "libs/symcrypt");
  const run = (...args) => runCommand([zig, ...args], work);
  const objects = [];
  function compile(path, stem) {
    const obj = stem + ".obj";
    // SymCrypt selects its scalar path when __WINE_PE_BUILD is absent.
    run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
      "-ffunction-sections", "-fdata-sections", "-D_Analysis_noreturn_=", "-D_CRTBLD",
      "-I", join(symcrypt, "inc"), "-I", join(symcrypt, "lib"), "-iquote", ".", "-c", path, "-o", obj);
    objects.push(obj);
  }
  compile(join(here, "bcrypt.c"), "bcrypt");
  for (const stem of symcryptHashObjects)
    compile(join(symcrypt, "lib", stem + ".c"), "bcrypt-" + stem);

  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/opt:ref", "/dynamicbase",
    "/out:bcrypt.dll", "/implib:bcrypt.lib", "/def:" + join(here, "bcrypt.def"), ...objects, "guest-gui.obj", "kernel32.lib", "ntdll.lib", "advapi32.lib");
  writeFileSync(join(out, "bcrypt.dll"), readFileSync(join(work, "bcrypt.dll")));
}
