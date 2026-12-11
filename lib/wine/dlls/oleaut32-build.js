import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildOleaut32(zig, wine, work, out, wineFunction) {
  const run = (...args) => runCommand([zig, ...args], work);
  const sourcePath = join(wine, "dlls/oleaut32");
  const read = (file) => readText(join(sourcePath, file));
  const oleaut = read("oleaut.c");
  const variant = read("variant.c");
  const license = (source) => source.slice(0, indexOf(source, "#include"));
  copyFileSync(join(wine, "include/oleauto.h"), join(work, "wine-oleauto.h"));
  const bstr = oleaut.slice(
    indexOf(oleaut, "/******************************************************************************", indexOf(oleaut, "WINE_DECLARE_DEBUG_CHANNEL(heap);")),
    indexOf(oleaut, "/***********************************************************************\n *\t\tRegisterActiveObject"),
  );
  // COMBASE's task allocator directly uses the process heap in this runtime.
  const allocator = indexOf(bstr, "static inline IMalloc *get_malloc(void)");
  const allocatorEnd = indexOf(bstr, "\n}", allocator) + 2;
  let bstrPort = bstr.slice(0, allocator) + bstr.slice(allocatorEnd);
  for (const [original, replacement] of [
    ["    IMalloc *malloc = get_malloc();\n", ""],
    ["IMalloc_GetSize(malloc, bstr)", "HeapSize(GetProcessHeap(), 0, bstr)"],
    ["alloc_size == ~0UL", "alloc_size == (SIZE_T)-1"],
    ["lstrlenW(str)", "wcslen(str)"],
    [',\n      0, 0, { (DWORD_PTR)(__FILE__ ": bstr_cache") }', ""],
  ]) {
    const offset = indexOf(bstrPort, original);
    bstrPort = bstrPort.slice(0, offset) + replacement + bstrPort.slice(offset + original.length);
  }
  writeFileSync(join(work, "wine-bstr.inc"), license(oleaut) + bstrPort);
  writeFileSync(join(work, "wine-variant-lifetime.inc"), license(variant) + variant.slice(
    indexOf(variant, "static inline HRESULT VARIANT_ValidateType("),
    indexOf(variant, "/******************************************************************************\n *    VariantChangeType"),
  ));
  const vartype = read("vartype.c");
  const fromVartype = (...names) => names.map(
    (name) => wineFunction(join(sourcePath, "vartype.c"), name),
  ).join("\n\n");
  writeFileSync(join(work, "wine-variant-coercion.inc"), license(variant) + variant.slice(
      indexOf(variant, "/* The localised characters that make up a valid number */"),
      indexOf(variant, "/**********************************************************************\n *              VarCat"),
    ) + "\n" + license(vartype) +
    vartype.slice(indexOf(vartype, "#define CY_MULTIPLIER"), indexOf(vartype, "/* Copy data")) +
    fromVartype("VARIANT_CopyData", "VARIANT_NumberFromBstr", "VarCyFromR8", "VarUI4FromStr"));
  writeFileSync(join(work, "wine-oleaut-memory.inc"), [
    ...["memcpy", "memmove", "memset_aligned_32", "memset"].map(
      (name) => wineFunction(join(wine, "dlls/ntdll/string.c"), name),
    ),
    ...["wcslen", "wcscpy", "wcsncmp"].map(
      (name) => wineFunction(join(wine, "dlls/ntdll/wcstring.c"), name),
    ),
  ].join("\n\n"));

  // Compile Wine's full SafeArray implementation, including the VARIANT and COM
  // element ownership paths. Use Wine's spec as the source of public ordinals.
  const exports = read("oleaut32.spec").split(/\r?\n/).flatMap((line) => {
    const forward = /^(\d+) stdcall -import ((?:Create|Get|Set)ErrorInfo)\(/.exec(line);
    if (forward) return [`${forward[2]}=ole32.${forward[2]} @${forward[1]}`];
    const match = /^(\d+) stdcall (\w+)\(/.exec(line);
    if (!match) return [];
    const [, ordinal, name] = match;
    const selected = /^(?:SafeArray|Sys(?:Re)?AllocString|SysString)/.test(name) ||
      /^(?:SysFreeString|VariantInit|VariantClear|VariantCopy|VariantCopyInd|VarParseNumFromStr|VarNumFromParseNum|VarUI4FromStr|SetOaNoCache|BstrFromVector|VectorFromBstr)$/.test(name);
    return selected ? [`${name} @${ordinal}`] : [];
  });
  writeFileSync(join(work, "oleaut32.def"), "LIBRARY oleaut32.dll\nEXPORTS\n" + exports.join("\n") + "\n");
  writeFileSync(join(work, "oleaut-combase.def"),
    "LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\nCoTaskMemFree\nCoTaskMemRealloc\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "oleaut-combase.def", "-l", "oleaut-combase.lib");

  const cc = (...args) => run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-fno-builtin", "-fno-stack-protector", "-iquote", work,
    "-idirafter", join(wine, "include"), "-iquote", sourcePath, ...args);
  const port = join(import.meta.dirname, "oleaut32-port.h");
  cc("-include", port, "-c", join(sourcePath, "safearray.c"), "-o", "oleaut-safearray.obj");
  cc("-include", port, "-c", join(import.meta.dirname, "oleaut32.c"), "-o", "oleaut32.obj");
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
    "/out:oleaut32.dll", "/implib:oleaut32.lib", "/def:oleaut32.def", "oleaut32.obj",
    "oleaut-safearray.obj", "oleaut-combase.lib", "kernel32.lib");
  copyFileSync(join(work, "oleaut32.dll"), join(out, "oleaut32.dll"));
}
