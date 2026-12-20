import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeUcrtPrintf(wine, work, wineFunction) {
  const msvcrt = join(wine, "dlls/msvcrt");
  writeFileSync(join(work,"wine-ucrt-file-mode.inc"), wineFunction(join(msvcrt,"file.c"),"msvcrt_get_flags"));
  writeFileSync(join(work,"wine-ucrt-buffer-pointers.inc"),
    ["_get_stream_buffer_pointers","feof","ferror","fgets"].map(name =>
      wineFunction(join(msvcrt,"file.c"),name)
        .replace("{", "{\n    file=crt_stream(file);")
        .replaceAll("_IOEOF","crt_file_eof").replaceAll("_IOERR","crt_file_error")
        .replaceAll("EOF","CRT_EOF").replaceAll("_fgetc_nolock","crt_file_getc")
    ).join("\n\n"));
  writeFileSync(join(work,"wine-ucrt-puts.inc"), wineFunction(join(msvcrt,"file.c"),"puts")
    .replace("    size_t len", "    compact_file *output = &crt_standard[1];\n    size_t len")
    .replaceAll("stdout", "output")
    .replace("_fwrite_nolock(s, sizeof(*s), len, output)", "crt_file_write(output, s, len)")
    .replace('_fwrite_nolock("\\n",1,1,output)', 'crt_file_write(output, "\\n", 1)')
    .replaceAll("EOF", "CRT_EOF"));
  writeFileSync(join(work,"wine-ucrt-legacy-file.inc"),["fopen","vfprintf","fprintf"].map(name =>
    wineFunction(join(msvcrt,"file.c"),name)
      .replaceAll("FILE", "compact_file")
      .replace("vfprintf_helper(0, file, format, NULL, valist)",
        "__stdio_common_vfprintf(_CRT_INTERNAL_PRINTF_LEGACY_WIDE_SPECIFIERS, file, format, NULL, valist)")
  ).join("\n\n"));
  const wcs = join(msvcrt, "wcs.c");
  const conversion = ["_wctomb_s_l", "_wctomb_l", "wctomb", "wcrtomb"].map(name =>
    wineFunction(wcs, name).replace("*s = 0;", "*s = (mbstate_t){0};"));
  conversion[0] = conversion[0].slice(0, indexOf(conversion[0], "    perror =")) +
    "    return crt_wctomb_utf8(len,mbchar,size,wch);\n}";
  const mbtowc = wineFunction(join(msvcrt, "mbcs.c"), "_mbtowc_l");
  conversion.push(mbtowc.slice(0, indexOf(mbtowc, "    if(n>=2")) +
    "    return crt_mbtowc_utf8(dst,str,n);\n}");
  writeFileSync(join(work, "wine-ucrt-printf-convert.inc"), conversion.join("\n\n"));

  const template = readText(join(msvcrt, "printf.h"));
  const allocation = "tmp = HeapAlloc(GetProcessHeap(), 0, max_len);";
  indexOf(template, allocation);
  writeFileSync(join(work, "wine-ucrt-printf.h"),
    template.replace('#include "bnum.h"', '#include "wine-ucrt-bnum.h"')
      .replace(allocation, "tmp = HeapAlloc(GetProcessHeap(), 0, (size_t)max_len * sizeof(APICHAR));"));

  const header = readText(join(msvcrt, "msvcrt.h"));
  const argStart = indexOf(header, "typedef int (*puts_clbk_a)");
  const argEnd = indexOf(header, "extern char* __cdecl __unDName", argStart);
  const optionsStart = indexOf(header, "#define UCRTBASE_PRINTF_MASK");
  const optionsEnd = indexOf(header, "#define UCRTBASE_SCANF_MASK", optionsStart);
  const source = readText(wcs);
  const flagEnd = indexOf(source, "} pf_flags;");
  const flags = source.slice(source.lastIndexOf("typedef struct", flagEnd), flagEnd + "} pf_flags;".length);
  writeFileSync(join(work, "wine-ucrt-printf-data.inc"),
    header.slice(argStart, argEnd) + header.slice(optionsStart, optionsEnd) + flags);

  writeFileSync(join(work, "wine-ucrt-printf-functions.inc"), [
    "arg_clbk_valist", "puts_clbk_str_c99_a", "puts_clbk_str_c99_w",
    "_vsnprintf", "_vsnwprintf",
    "__stdio_common_vsprintf", "__stdio_common_vswprintf",
    "vsnprintf_s_l_opt", "vsnwprintf_s_l_opt",
    "__stdio_common_vsnprintf_s", "__stdio_common_vsnwprintf_s",
    "_snprintf_s",
    "__stdio_common_vsprintf_s", "__stdio_common_vswprintf_s", "_snwprintf_s", "swprintf_s",
  ].map(name => {
    const fn=wineFunction(wcs,name);
    if (name==="_snwprintf_s")
      return fn.replace("_vsnwprintf_s_l(str, len, count, format, NULL, valist)",
        "__stdio_common_vsnwprintf_s(_CRT_INTERNAL_PRINTF_LEGACY_WIDE_SPECIFIERS, str, len, count, format, NULL, valist)");
    if (name==="swprintf_s")
      return fn.replace("_vsnwprintf_s(str, numberOfElements, INT_MAX, format, ap)",
        "__stdio_common_vswprintf_s(_CRT_INTERNAL_PRINTF_LEGACY_WIDE_SPECIFIERS, str, numberOfElements, format, NULL, ap)");
    if (name==="_snprintf_s")
      return fn.replace("_vsnprintf_s_l(str, len, count, format, NULL, valist)",
        "__stdio_common_vsnprintf_s(0, str, len, count, format, NULL, valist)");
    if (name==="__stdio_common_vsnprintf_s" || name==="__stdio_common_vsnwprintf_s")
      return fn.replace("    if (options & ~UCRTBASE_PRINTF_MASK)",
        "    if (!MSVCRT_CHECK_PMT(format != NULL)) return -1;\n" +
        "    if (!str && !sizeOfBuffer && !count) return 0;\n" +
        "    if (!MSVCRT_CHECK_PMT(str && sizeOfBuffer && sizeOfBuffer <= INT_MAX)) return -1;\n" +
        "    if (options & ~UCRTBASE_PRINTF_MASK)");
    if (name==="__stdio_common_vswprintf_s")
      return fn.replace("    return __stdio_common_vsnwprintf_s(options, str, INT_MAX, count, format, locale, valist);",
        "    if (!MSVCRT_CHECK_PMT(str && count && count <= INT_MAX && format)) return -1;\n" +
        "    int ret = vsnwprintf_s_l_opt(str, count, count - 1, format, options & UCRTBASE_PRINTF_MASK, locale, valist);\n" +
        "    if (ret < 0) str[0] = 0;\n" +
        "    return ret;");
    if (name!=="__stdio_common_vsprintf_s") return fn;
    return fn.replace("    return vsnprintf_s_l_opt(str, INT_MAX, count, format, options & UCRTBASE_PRINTF_MASK, locale, valist);",
      "    if (!MSVCRT_CHECK_PMT(str && count && count <= INT_MAX && format)) return -1;\n"+
      "    int ret = vsnprintf_s_l_opt(str, INT_MAX, count, format, options & UCRTBASE_PRINTF_MASK, locale, valist);\n"+
      "    if (ret < 0) str[0] = 0;\n"+
      "    return ret;");
  }).join("\n\n"));
}
