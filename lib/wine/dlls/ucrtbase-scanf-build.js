import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeUcrtScanf(wine, work, wineFunction) {
  const dir = join(wine,"dlls/msvcrt");
  const source = readText(join(dir,"scanf.c"));
  const start = indexOf(source,"static int char2digit(");
  const end = indexOf(source,"/* vfscanf_l */",start);
  writeFileSync(join(work,"wine-ucrt-scanf-digits.inc"),source.slice(start,end));

  let template = readText(join(dir,"scanf.h"));
  // The published UCRT option selects legacy wide destinations for plain
  // %s, %c and scansets. Narrow string scanning follows Wine's defaults.
  template = template.replace(/(vswscanf(?:_s)?_l\(const wchar_t \*file, [^\n]*), va_list ap\)/g,
    "$1, BOOL legacy_wide, va_list ap)");
  template = template.replace("else goto widecharstring;\n#else /* WIDE_SCANF */\n\t\t    else goto charstring;",
    "else if (legacy_wide) goto widecharstring;\n\t\t    else goto charstring;\n#else /* WIDE_SCANF */\n\t\t    else goto charstring;");
  template = template.replace("else goto widecharacter;\n#else /* WIDE_SCANF */\n\t\t    else goto character;",
    "else if (legacy_wide) goto widecharacter;\n\t\t    else goto character;\n#else /* WIDE_SCANF */\n\t\t    else goto character;");
  template = template.replace("                    width *= 10;\n                    width += *format++ - '0';",
    "                    int digit = *format++ - '0';\n                    width = width > (INT_MAX - digit) / 10 ? INT_MAX : width * 10 + digit;");
  template = template.replace("	    /* read type */", "            if (!*format) break;\n	    /* read type */");
  template = template.replace(/((?:\*sptr_beg = sptr|\*pstr = str);\n#ifdef SECURE\n +unsigned size = suppress \? UINT_MAX : va_arg\(ap, unsigned\);)/g,
    (line, setup) => setup + "\n                    if (!suppress && !MSVCRT_CHECK_PMT(size && " +
      (setup.startsWith("*sptr_beg") ? "sptr" : "str") + ")) return rd;");
  template = template.replace("*sptr++ = _CHAR2SUPPORTED_(nch);",
    "if (!scan_store_narrow(sptr, nch, sizeof(_CHAR_) > 1)) { *sptr_beg = 0; return rd; }\n" +
    "                            ++sptr;");
  template = template.replace("*str++ = _CHAR2SUPPORTED_(nch);",
    "if (!scan_store_narrow(str, nch, sizeof(_CHAR_) > 1)) return rd;\n                            ++str;");

  const setStart = indexOf(template,"\t    case '[': {");
  const setEnd = indexOf(template,"            default:",setStart);
  const set = template.slice(setStart,setEnd)
    .replace("                    _CHAR_ *str = suppress ? NULL : va_arg(ap, _CHAR_*);\n                    _CHAR_ *sptr = str;",
      `                    BOOL wide = l_prefix || w_prefix;
#ifdef WIDE_SCANF
                    wide = wide || (!h_prefix && legacy_wide);
#endif
                    void *str = NULL;
                    if (!suppress) {
                        if (wide) str = va_arg(ap, wchar_t *);
                        else str = va_arg(ap, char *);
                    }`)
    .replace("unsigned size = suppress ? UINT_MAX : va_arg(ap, unsigned);",
      "unsigned size = suppress ? UINT_MAX : va_arg(ap, unsigned);\n" +
      "                    if (!suppress && !MSVCRT_CHECK_PMT(size && str)) return rd;")
    .replace("Mask = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, _BITMAPSIZE_/8);",
      "Mask = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, _BITMAPSIZE_/8);\n" +
      "                    if (!Mask) { *_errno() = ENOMEM; return rd; }")
    .replace("                    /* read until char is not suitable */",
      "                    if (!*format) { HeapFree(GetProcessHeap(), 0, Mask); return rd; }\n" +
      "                    /* read until char is not suitable */")
    .replace(/\s*if\(!invert\) \{[^]*?(?=\n +st\+\+;)/,
      `
                        if (invert ? RtlAreBitsSet(&bitMask, nch, 1) : RtlAreBitsClear(&bitMask, nch, 1)) break;
                        if (!suppress && (size <= 1 || !scan_store(str, st, wide, nch, sizeof(_CHAR_) > 1))) {
                            scan_store(str, 0, wide, 0, FALSE);
                            HeapFree(GetProcessHeap(), 0, Mask);
                            return rd;
                        }`)
    .replace(/                        if\(size>1\) size--;\n                        else \{[^]*?\n                        \}/,"                        --size;")
    .replace("if (!suppress) *sptr = 0;","if (st && !suppress) scan_store(str, st, wide, 0, FALSE);");
  template = template.slice(0,setStart) + set + template.slice(setEnd);
  writeFileSync(join(work,"wine-ucrt-scanf.inc"),template);
  writeFileSync(join(work,"wine-ucrt-legacy-scanf.inc"),
    wineFunction(join(dir,"scanf.c"),"sscanf") + "\n\n" +
    wineFunction(join(dir,"scanf.c"),"sscanf_s") + "\n\n" +
    wineFunction(join(dir,"scanf.c"),"swscanf_s")
      .replace("vswscanf_s_l(str, format, NULL, valist)",
        "__stdio_common_vswscanf(_CRT_INTERNAL_SCANF_LEGACY_WIDE_SPECIFIERS | _CRT_INTERNAL_SCANF_SECURECRT, str, SIZE_MAX, format, NULL, valist)") + "\n\n" +
    wineFunction(join(dir,"scanf.c"),"_snwscanf_s")
      .replace("vsnwscanf_s_l(input, length, format, NULL, valist)",
        "__stdio_common_vswscanf(_CRT_INTERNAL_SCANF_LEGACY_WIDE_SPECIFIERS | _CRT_INTERNAL_SCANF_SECURECRT, input, length, format, NULL, valist)"));
}
