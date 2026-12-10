import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeUcrtLocale(wine, work, wineFunction) {
  const path = file => join(wine, "dlls/msvcrt", file);
  const ctype = readText(path("ctype.c"));
  const ctypeStart = indexOf(ctype, "/* Some abbreviations");
  const ctypeEnd = indexOf(ctype, "WORD *MSVCRT__pwctype", ctypeStart);
  const locale = readText(path("locale.c"));
  const conventionsStart = indexOf(locale, "static char cloc_dec_point[]");
  const conventionsEnd = indexOf(locale, "/* Friendly country strings", conventionsStart);
  const source = readText(path("msvcrt.h"));
  const fpStart = indexOf(source, "enum fpmod {");
  const fpEnd = indexOf(source, "struct fpnum fpnum_parse", fpStart);
  writeFileSync(join(work, "wine-ucrt-locale-data.inc"),
    ctype.slice(ctypeStart, ctypeEnd) + locale.slice(conventionsStart, conventionsEnd) +
    source.slice(fpStart, fpEnd));
  copyFileSync(path("bnum.h"), join(work, "wine-ucrt-bnum.h"));

  const funcs = [
    ["ctype.c", "_isctype_l _isctype _isspace_l isalpha isdigit isspace isxdigit tolower"],
    ["wcs.c", "_iswctype_l _iswdigit_l _iswspace_l iswdigit iswspace _towlower_l _wcsicmp_l _wcsicmp"],
    ["locale.c", "localeconv ___lc_codepage_func _configthreadlocale"],
    ["string.c", "_strnicmp_l _strnicmp _strtoi64_l _strtoi64 _strtoui64_l _strtoui64"],
    ["wcs.c", "wctoint _wcstoi64_l _wcstoi64 _wcstol_l wcstol _wtol_l _wtol"],
    ["string.c", "fpnum fpnum_double hex2int fpnum_parse16 bnum_to_mant fpnum_parse_bnum fpnum_parse strtod_str_get strtod_str_unget strtod_helper _strtod_l strtod"],
  ].flatMap(([file, names]) => names.split(" ").map(name => {
    const fn = wineFunction(path(file), name);
    // Preserve Wine's branches for the built-in C locale. Other locale
    // objects require Wine's locale creation and NLS mapping infrastructure.
    if (name === "_isctype_l")
      return fn.slice(0, indexOf(fn, "\n  if (locinfo->mb_cur_max")) + "\n  return 0;\n}";
    if (name === "tolower")
      return fn.replace(/    if\(initial_locale\)\n +/, "    ").replace(/\n    return _tolower_l\(c, NULL\);/, "");
    if (name === "_towlower_l") {
      const start = indexOf(fn, "        if(c >= 'A'");
      const end = indexOf(fn, "\n    }", start);
      return fn.slice(0, indexOf(fn, "\n{")) + "\n{\n" + fn.slice(start, end) + "\n}";
    }
    if (name === "_wcsicmp_l")
      return fn.replace("    _locale_tstruct tmp = {0};\n", "")
        .replace("    if(!locale)\n        locale = get_current_locale_noalloc(&tmp);\n\n", "")
        .replace("    free_locale_noalloc(&tmp);\n", "");
    if (name === "_strnicmp_l") {
      const declarations = indexOf(fn, "    pthreadlocinfo locinfo;");
      const validate = indexOf(fn, "    int c1, c2;", declarations);
      const locale = indexOf(fn, "    if(!locale)", validate);
      const compare = indexOf(fn, "        do {", locale);
      const end = indexOf(fn, "\n    }", compare);
      return fn.slice(0, declarations) + fn.slice(validate, locale) +
        fn.slice(compare, end).replace(/^    /gm, "") + "\n}";
    }
    if (name === "fpnum_parse") {
      const start = indexOf(fn, "        BYTE bnum_data[");
      const end = indexOf(fn, "\n    } else {", start);
      return fn.slice(0, indexOf(fn, "    if(!ldouble)")) +
        fn.slice(start, end).replace(/^    /gm, "") + "\n}";
    }
    return fn;
  }));
  writeFileSync(join(work, "wine-ucrt-locale.inc"), funcs.join("\n\n"));
}
