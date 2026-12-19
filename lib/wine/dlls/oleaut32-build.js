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
  const marshal = read("usrmarshal.c");
  // Keep Wine's NDR32 representation, sizing, marshaling and ownership.
  // The reader also handles odd byte lengths and NDR64 conformant counts.
  writeFileSync(join(work, "wine-bstr-rpc.inc"), license(marshal) +
    marshal.slice(indexOf(marshal, "/* BSTR */"), indexOf(marshal, "unsigned char * WINAPI BSTR_UserUnmarshal(")) +
    wineFunction(join(sourcePath, "usrmarshal.c"), "BSTR_UserFree") + "\n");
  writeFileSync(join(work, "wine-variant-lifetime.inc"), license(variant) + variant.slice(
    indexOf(variant, "static inline HRESULT VARIANT_ValidateType("),
    indexOf(variant, "/******************************************************************************\n *    VariantChangeType"),
  ));
  const variantPath = join(sourcePath, "variant.c");
  writeFileSync(join(work, "wine-variant-coercion.inc"), license(variant) +
    wineFunction(variantPath, "VARIANT_Coerce") + "\n" +
    wineFunction(variantPath, "VARIANT_CoerceArray") + "\n" +
    variant.slice(indexOf(variant, "HRESULT WINAPI DECLSPEC_HOTPATCH VariantChangeType("),
      indexOf(variant, "/**********************************************************************\n *              VarCat")).replaceAll("fabs(", "__builtin_fabs("));
  const vartypePath = join(sourcePath, "vartype.c");
  // VARIANT conversion uses the guest CRT's existing C-locale formatter.
  const vartype = read("vartype.c")
    .replace("  _locale_t locale;\n", "")
    .replace('  if (!(locale = _create_locale(LC_ALL, "C"))) return E_OUTOFMEMORY;\n', "")
    .replaceAll("_swprintf_l(buff, ARRAY_SIZE(buff),", "automation_swprintf(buff, ARRAY_SIZE(buff),")
    .replaceAll(", locale, ndigits, dblIn)", ", ndigits, dblIn)")
    .replace("labs(wcstol(", "__builtin_labs(wcstol(")
    .replace("  _free_locale(locale);", "")
    .replace("  WCHAR lpDecimalSep[16];", '  WCHAR lpDecimalSep[16] = L".";')
    .replace("  buff[len] = 0;", "  if (len < 0 || len >= ARRAY_SIZE(buff)) return DISP_E_OVERFLOW;\n  buff[len] = 0;");
  writeFileSync(join(work, "wine-vartype.c"), vartype);
  // Keep the 96-bit arithmetic and floating-point conversions together.
  // The PE32 DLL has no dependency on the Automation locale formatter or
  // IDispatch coercion. Those two input paths use the full VARIANT engine.
  const decimalStart = indexOf(vartype, "/* DECIMAL\n");
  const decimalEnd = indexOf(vartype, "/* BOOL\n", decimalStart);
  writeFileSync(join(work, "wine-decimal.c"), [
    vartype.slice(0, indexOf(vartype, "static inline void VARIANT_CopyData(")),
    vartype.slice(decimalStart, decimalEnd)
      .replace(wineFunction(vartypePath, "VarDecFromStr"), "")
      .replace(wineFunction(vartypePath, "VarDecFromDisp"), ""),
    ...["VarR4FromDec", "VarR8FromDec", "VarDateFromDec", "VarBoolFromDec"].map(
      name => wineFunction(vartypePath, name)),
  ].join("\n\n"));
  const locale = readText(join(wine, "dlls/kernelbase/locale.c"));
  const formats = locale.slice(indexOf(locale, "static void grouping_to_string("),
    indexOf(locale, "/* get the length of a date/time formatting pattern */"));
  writeFileSync(join(work, "wine-oleaut-number-format.inc"), license(locale) +
    formats.replaceAll("const NLS_LOCALE_DATA *locale,", "LCID lcid,")
      .replaceAll("get_locale_info( locale, 0,", "GetLocaleInfoW( lcid,")
      .replaceAll("lstrcpynW( buffer, num, len );", "automation_copy_number(buffer, num, len);")
      .replace("DWORD digits, lzero, order;", "DWORD digits = 0, lzero = 1, order = 1;")
      .replace("DWORD digits, lzero, pos_order, neg_order;",
        "DWORD digits = 0, lzero = 1, pos_order = 0, neg_order = 0;")
      .replace("const WCHAR *decimal_sep = fmt_decimal, *thousand_sep = fmt_thousand, *symbol = fmt_symbol;",
        "const WCHAR *decimal_sep = fmt_decimal, *thousand_sep = fmt_thousand, *symbol = fmt_symbol;\n    fmt_symbol[0] = 0;")
      .replaceAll("    flags &= LOCALE_NOUSEROVERRIDE;",
        "    grouping[0] = fmt_decimal[0] = fmt_thousand[0] = fmt_neg[0] = 0;\n    flags &= LOCALE_NOUSEROVERRIDE;"));
  writeFileSync(join(work, "wine-oleaut-memory.inc"), [
    ...["memcpy", "memmove", "memcmp", "memset_aligned_32", "memset"].map(
      (name) => wineFunction(join(wine, "dlls/ntdll/string.c"), name),
    ),
    ...["wcslen", "wcscpy", "wcscmp", "wcsncmp", "wcschr", "wcscat", "wcsspn"].map(
      (name) => wineFunction(join(wine, "dlls/ntdll/wcstring.c"), name),
    ),
  ].join("\n\n"));

  const exports = automationExports(read("oleaut32.spec"), false);
  // AMD64 Windows exports these additional NDR64 routines by name and ordinal.
  exports.push("BSTR_UserFree64 @144", "BSTR_UserMarshal64 @145",
    "BSTR_UserSize64 @151", "BSTR_UserUnmarshal64 @300");
  writeFileSync(join(work, "oleaut32.def"), "LIBRARY oleaut32.dll\nEXPORTS\n" + exports.join("\n") + "\n");
  writeFileSync(join(work, "oleaut-combase.def"),
    "LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\nCoTaskMemFree\nCoTaskMemRealloc\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "oleaut-combase.def", "-l", "oleaut-combase.lib");
  for (const [name, names] of [
    ["ntdll", ["RtlDowncaseUnicodeChar"]],
    ["ucrtbase", ["ceil", "floor", "pow", "fmod", "wcstol", "wcstoul", "__stdio_common_vswprintf"]],
  ]) {
    writeFileSync(join(work, `oleaut-${name}.def`), `LIBRARY ${name}.dll\nEXPORTS\n${names.join("\n")}\n`);
    run("dlltool", "-m", "i386:x86-64", "-d", `oleaut-${name}.def`, "-l", `oleaut-${name}.lib`);
  }
  const resources = read("oleaut32.rc");
  const language = indexOf(resources, "LANGUAGE LANG_ENGLISH");
  writeFileSync(join(work, "oleaut32-strings.rc"),
    read("resource.h") + "\n#include <windows.h>\n" +
    resources.slice(language, indexOf(resources, "LANGUAGE LANG_NEUTRAL", language)));
  run("rc", "/fo", "oleaut32-strings.res", "--", "oleaut32-strings.rc");

  compileAutomation(run, wine, work, false);
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
    "/out:oleaut32.dll", "/implib:oleaut32.lib", "/def:oleaut32.def", "oleaut32.obj",
    "oleaut-safearray.obj", "oleaut-vartype.obj", "oleaut32-strings.res", "oleaut-combase.lib",
    "oleaut-ntdll.lib", "oleaut-ucrtbase.lib", "kernel32.lib", "advapi32.lib");
  copyFileSync(join(work, "oleaut32.dll"), join(out, "oleaut32.dll"));
}

function automationExports(spec, i386) {
  // Compile Wine's full SafeArray implementation, including the VARIANT and COM
  // element ownership paths. Use Wine's spec as the source of public ordinals.
  return spec.split(/\r?\n/).flatMap((line) => {
    const forward = /^(\d+) stdcall -import ((?:Create|Get|Set)ErrorInfo)\(/.exec(line);
    if (forward) return [`${forward[2]}=ole32.${forward[2]} @${forward[1]}`];
    const match = /^(\d+) stdcall (\w+)\s*\(/.exec(line);
    if (!match) return [];
    const [, ordinal, name] = match;
    const selected = /^(?:SafeArray|Sys(?:Re)?AllocString|SysString)/.test(name) ||
      /^(?:SysFreeString|VariantInit|VariantClear|VariantCopy|VariantCopyInd|SetOaNoCache|BstrFromVector|VectorFromBstr)$/.test(name);
    const coercionOrRpc = /^(?:BSTR_User\w+|VariantChangeType(?:Ex)?|VarParseNumFromStr|VarNumFromParseNum|VarUI4FromStr|VarBstrCmp|LoadRegTypeLib|QueryPathOfRegTypeLib)$/.test(name);
    // The CLR uses the ordinal imports of the native DECIMAL conversions.
    const decimal = /^VarDec(?:From(?:U?I[1248]|R[48]|Date|Cy|Bool)|Add|Sub|Div|Mul|Abs|Neg|Fix|Int|Round|Cmp|CmpR8)$/.test(name) ||
      /^Var(?:R[48]|Bool|Date)FromDec$/.test(name);
    return selected || decimal || (!i386 && coercionOrRpc) ? [`${name} @${ordinal}`] : [];
  });
}

function compileAutomation(run, wine, work, i386) {
  const sourcePath = join(wine, "dlls/oleaut32");
  const prefix = i386 ? "i386-" : "";
  const cc = (...args) => run("cc", "-target", i386 ? "x86-windows-gnu" : "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-fno-builtin", "-fno-stack-protector", "-iquote", work,
    "-idirafter", join(wine, "include"), "-iquote", sourcePath, ...args);
  const port = join(import.meta.dirname, "oleaut32-port.h");
  cc("-include", port, "-c", join(sourcePath, "safearray.c"), "-o", prefix + "oleaut-safearray.obj");
  cc("-include", port, "-c", join(import.meta.dirname, "oleaut32.c"), "-o", prefix + "oleaut32.obj");
  cc("-include", port, "-ffunction-sections", "-fdata-sections", "-c",
    i386 ? "wine-decimal.c" : "wine-vartype.c", "-o", prefix + "oleaut-vartype.obj");
}

// The PE32 build shares Wine's generated BSTR and VARIANT sources with PE32+.
// Compile them for the guest ABI so nested pointers and ownership stay in x86.
export function buildOleaut32I386(run, wine, work, out) {
  const spec = readText(join(wine, "dlls/oleaut32/oleaut32.spec"));
  writeFileSync(join(work, "i386-oleaut32.def"),
    "LIBRARY oleaut32.dll\nEXPORTS\n" + automationExports(spec, true).join("\n") + "\n");
  compileAutomation(run, wine, work, true);
  run("lld-link", "/machine:x86", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
    "/safeseh:no", "/base:0x65900000", "/out:i386-oleaut32.dll", "/implib:i386-oleaut32.lib",
    "/def:i386-oleaut32.def", "i386-oleaut32.obj", "i386-oleaut-safearray.obj",
    "i386-oleaut-vartype.obj", "i386-kernel32.lib", "i386-ole32.lib");
  copyFileSync(join(work, "i386-oleaut32.dll"), join(out, "i386-oleaut32.dll"));
}
