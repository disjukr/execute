import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { writeKernelbaseSort } from "./kernelbase-sort-build.js";

export function writeKernelbaseLocale(wine,work,wineFunction,section) {
  const name = "dlls/kernelbase/locale.c";
  const path = join(wine,name);
  const source = readFileSync(join(wine,"nls/locale.nls"));
  const start = source.readUInt32LE(16);
  const end = source.readUInt32LE(20);
  const locale = source.subarray(start,end);
  const defaultLCID = 0x0409;
  const index = locale.readUInt32LE(0x2c);
  let defaultOffset;
  for (let i=0;i<locale.readUInt16LE(0x1e);++i) {
    const item = index+i*8;
    if (locale.readUInt32LE(item)!==defaultLCID) continue;
    defaultOffset = locale.readUInt32LE(0x24) + locale.readUInt16LE(item+4)*locale.readUInt16LE(0x22);
    break;
  }
  if (defaultOffset===undefined) throw Error("Missing the guest default locale in Wine's locale.nls");
  writeFileSync(join(work,"kernelbase-locale-data.nls"),locale);
  writeFileSync(join(work,"kernelbase-charmaps.nls"),source.subarray(end,source.readUInt32LE(24)));
  writeFileSync(join(work,"kernelbase-normalization.nls"),readFileSync(join(wine,"nls/normnfc.nls")));
  writeFileSync(join(work,"kernelbase-locale-data.s"),[
    '.section .rdata,"dr"',
    ".p2align 2",
    ".globl execute_locale_table",
    "execute_locale_table:",
    '.incbin "kernelbase-locale-data.nls"',
    ".p2align 2",
    ".globl execute_sort_data",
    "execute_sort_data:",
    '.incbin "kernelbase-sort-data.nls"',
    ".p2align 2",
    ".globl execute_charmaps",
    "execute_charmaps:",
    '.incbin "kernelbase-charmaps.nls"',
    ".p2align 2",
    ".globl execute_normalization",
    "execute_normalization:",
    '.incbin "kernelbase-normalization.nls"',
    "",
  ].join("\n"));
  writeFileSync(join(work,"wine-kernelbase-locale-data.inc"),[
    `#define EXECUTE_LOCALE_DATA_LCID ${defaultLCID}`,
    `#define EXECUTE_DEFAULT_LOCALE_OFFSET ${defaultOffset}`,
    `#define EXECUTE_LCID_OFFSET ${index}`,
    `#define EXECUTE_LCNAME_OFFSET ${locale.readUInt32LE(0x30)}`,
    `#define EXECUTE_LOCALE_STRINGS_OFFSET ${locale.readUInt32LE(0x40)}`,
  ].join("\n"));

  const adapt = input => input
    .replaceAll("memcpy(", "locale_copy(")
    .replaceAll("swprintf(", "locale_printf(")
    .replaceAll("wcstol(", "locale_reg_signed(")
    .replaceAll("wcschr(", "locale_find_wide(")
    .replaceAll("wcscpy(", "locale_wide_copy(")
    .replaceAll("wcslen(", "locale_wide_length(")
    .replaceAll("wcsncmp(", "locale_wide_compare(")
    .replaceAll("lstrcpynW(", "locale_copy_limit(")
    .replaceAll("NlsValidateLocale(", "guest_validate_locale(");
  const functions = names => names.split(" ").map(name=>adapt(wineFunction(path,name))).join("\n\n");
  function formatter(name) {
    return functions(name)
      .replace(", output[256]", ", *output")
      .replace("    SYSTEMTIME time;", "    SYSTEMTIME time;\n    SIZE_T capacity;")
      .replace('if (flags & DATE_USE_ALT_CALENDAR) FIXME( "alt calendar not supported\\n" );',
        "if (flags & DATE_USE_ALT_CALENDAR) { SetLastError( ERROR_NOT_SUPPORTED ); return 0; }")
      .replace(/^(\s*)(get_locale_info\( locale, 0, LOCALE_\w+ \| override, fmt, ARRAY_SIZE\(fmt\) \));/gm,
        "$1if (!$2) return 0;")
      .replace("    for (p =", "    if (!(output = locale_format_buffer( format, &capacity ))) return 0;\n\n    for (p =")
      .replaceAll("ARRAY_SIZE(output)", "capacity")
      .replace(/^(\s*)p \+= (locale_printf\([\s\S]*?\));/gm,
        "$1ret = $2;\n$1if (ret < 0) goto overflow;\n$1p += ret;")
      .replace(/^(\s*)p \+= ((?:get_locale_info|locale_return_string)\([\s\S]*?\)) - 1;/gm,
        "$1ret = $2;\n$1if (!ret) goto overflow;\n$1p += ret - 1;")
      .replace("p += (count > 1) ? ret - 1 : 1;", "if (!ret) goto overflow;\n            p += (count > 1) ? ret - 1 : ret > 1;")
      .replace("if (!len) return ret;", "if (len) locale_copy_limit( buffer, output, len );\n    HeapFree( GetProcessHeap(), 0, output );\n    if (!len) return ret;")
      .replace("\n    locale_copy_limit( buffer, output, len );", "")
      .replace(/\n    return ret;\n}$/, "\n    return ret;\n\noverflow:\n    HeapFree( GetProcessHeap(), 0, output );\n    SetLastError( ERROR_INSUFFICIENT_BUFFER );\n    return 0;\n}");
  }
  const wide = join(wine,"dlls/ntdll/wcstring.c");
  const wideFunctions = Object.entries({wcschr:"locale_find_wide",wcscpy:"locale_wide_copy",
    wcslen:"locale_wide_length",wcsncmp:"locale_wide_compare"}).map(([original,replacement])=>
    "static "+wineFunction(wide,original).replace(new RegExp("\\b"+original+"\\("),replacement+"("));
  const intl = section(name,"struct registry_entry\n",'entry_syearmonth         = { L"sYearMonth" };');
  writeFileSync(join(work,"wine-kernelbase-locale-functions.inc"),[
    readFileSync(path,"utf8").split("#include")[0],
    ...wideFunctions,
    intl,
    functions("get_locale_data compare_locale_names find_lcname_entry find_lcid_entry get_locale_by_name"),
    "static "+functions("NlsValidateLocale"),
    functions("locale_return_data locale_return_string locale_return_number"),
    '#include "kernelbase-locale-registry.h"',
    functions("locale_return_reg_number locale_return_grouping locale_return_strarray locale_return_strarray_concat find_format get_locale_sortname"),
    functions("get_locale_info").replace(/return locale_return_number\( (\w+)\[val\],/g,
      "if (val >= ARRAY_SIZE($1)) break;\n        return locale_return_number( $1[val],"),
    functions("GetLocaleInfoW GetLocaleInfoEx LocaleNameToLCID GetUserDefaultLCID")
      .replace("    return get_locale_info( locale, lcid, info, buffer, len );",
        "    if (len < 0 || (len && !buffer))\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return 0;\n    }\n    return get_locale_info( locale, lcid, info, buffer, len );"),
    functions("LCIDToLocaleName").replace("    if (!locale)",
      "    if (!locale || count < 0 || (count && !name))"),
    functions("GetSystemDefaultUILanguage").replace("RtlpQueryDefaultUILanguage( &lang, TRUE );",
      "lang = LANGIDFROMLCID( system_lcid );"),
    "static "+adapt(wineFunction(wide,"wcsspn")).replace("wcsspn(","locale_span("),
    functions("ResolveLocaleName").replace("wcsspn(","locale_span(")
      .replace("    if (!locale)", "    if (len < 0 || (len && !buffer)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }\n    if (!locale)"),
    functions("get_pattern_len"),
    formatter("get_date_format"),
    formatter("get_time_format"),
    functions("GetDateFormatW GetTimeFormatW"),
  ].join("\n\n"));
  writeKernelbaseSort(wine,work,wineFunction,section);
}
