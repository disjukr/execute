import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { writeKernelbaseSort } from "./kernelbase-sort-build.js";
import { indexOf } from "../../build-tools.js";

export function writeKernelbaseLocale(wine,work,wineFunction,section) {
  const name = "dlls/kernelbase/locale.c";
  const path = join(wine,name);
  const source = readFileSync(join(wine,"nls/locale.nls"));
  const start = source.readUInt32LE(16);
  const end = source.readUInt32LE(20);
  const geoStart = source.readUInt32LE(24);
  const geoEnd = source.readUInt32LE(28);
  const geo = source.subarray(geoStart,geoEnd);
  const geoIdsOffset = geo.readUInt32LE(12);
  const geoIdsCount = geo.readUInt32LE(16);
  if (geo.toString("utf16le",0,8)!=="geo\0" || geoIdsOffset + geoIdsCount*104 > geo.length)
    throw Error("Invalid Wine geographic data table");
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
  writeFileSync(join(work,"kernelbase-geo-data.nls"),geo);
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
    ".globl execute_geo_table",
    "execute_geo_table:",
    '.incbin "kernelbase-geo-data.nls"',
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
    `#define EXECUTE_LCNAME_COUNT ${locale.readUInt16LE(0x28)}`,
    `#define EXECUTE_LOCALE_STRINGS_OFFSET ${locale.readUInt32LE(0x40)}`,
    `#define EXECUTE_GEO_IDS_OFFSET ${geoIdsOffset}`,
    `#define EXECUTE_GEO_IDS_COUNT ${geoIdsCount}`,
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
  function numberFormatter(name, symbolLength) {
    // Use Wine's grouping, rounding, sign and currency order rules with
    // a sized scratch buffer. A DWORD grouping can use ten decimal places.
    const code=functions(name)
      .replace(/grouping\[\d+\], output\[256\]/, "grouping[24] = {0}, *output, *end")
      .replace(/^([ \t]*)(get_locale_info\( locale, 0,[^;]*\));/gm, "$1if (!$2) return 0;")
      .replaceAll("wcscat( num,", "locale_wide_copy( num + locale_wide_length(num),");
    const start=code.indexOf("    if (!(num = format_number(");
    if (start<0) throw Error("Unexpected Wine number formatter");
    return code.slice(0,start) +
      "    if (!(output = locale_number_buffer(locale_wide_length(value), digits,\n" +
      "            locale_wide_length(decimal_sep), locale_wide_length(thousand_sep), " + symbolLength + ", &end))) return 0;\n" +
      code.slice(start)
        .replace(/output \+ ARRAY_SIZE\(output\) - \d+/, "end")
        .replaceAll("SetLastError( ERROR_INVALID_PARAMETER );",
          "HeapFree( GetProcessHeap(), 0, output );\n            SetLastError( ERROR_INVALID_PARAMETER );")
        .replace("    if (!len) return ret;\n    locale_copy_limit( buffer, num, len );",
          "    if (len) locale_copy_limit( buffer, num, len );\n    HeapFree( GetProcessHeap(), 0, output );\n    if (!len) return ret;");
  }
  const wide = join(wine,"dlls/ntdll/wcstring.c");
  const wideFunctions = Object.entries({wcschr:"locale_find_wide",wcscpy:"locale_wide_copy",
    wcslen:"locale_wide_length",wcsncmp:"locale_wide_compare"}).map(([original,replacement])=>
    "static "+wineFunction(wide,original).replace(new RegExp("\\b"+original+"\\("),replacement+"("));
  const main = join(wine,"dlls/kernelbase/main.c");
  const intl = section(name,"struct registry_entry\n",'entry_syearmonth         = { L"sYearMonth" };');
  const geoSource = readFileSync(path,"utf8");
  const geoStruct = "static const struct geo_id\n";
  const geoStructStart = indexOf(geoSource,geoStruct)+ "static const ".length;
  const geoStructEnd = indexOf(geoSource," *geo_ids;",geoStructStart);
  writeFileSync(join(work,"wine-kernelbase-geo.inc"),[
    geoSource.slice(geoStructStart,geoStructEnd)+";",
    '_Static_assert(sizeof(struct geo_id)==104,"Wine geographic data ABI");',
    "static const struct geo_id *const geo_ids = (const void *)(execute_geo_table+EXECUTE_GEO_IDS_OFFSET);",
    "static const unsigned int geo_ids_count = EXECUTE_GEO_IDS_COUNT;",
    functions("find_geo_id_entry find_locale_from_geoid"),
    functions("get_geo_info")
      .replaceAll("GetUserDefaultLangID()", "LANGIDFROMLCID( user_lcid )")
      .replaceAll("lstrlenW(", "locale_wide_length(")
      .replace("wcslwr( tmp );", "for (WCHAR *p = tmp; *p; ++p) *p = RtlDowncaseUnicodeChar( *p );")
      .replace('locale_printf( tmp, ARRAY_SIZE(tmp), L"%s-%s", tmp2, geo->iso2 );',
        'if (locale_printf( tmp, ARRAY_SIZE(tmp), L"%s-%s", tmp2, geo->iso2 ) < 0)\n' +
        "        {\n            SetLastError( ERROR_INSUFFICIENT_BUFFER );\n            return 0;\n        }")
      .replace("    locale_copy( buffer, str, min( ret, len ) * sizeof(WCHAR) );\n" +
        "    if (len < ret) SetLastError( ERROR_INSUFFICIENT_BUFFER );\n    return len < ret ? 0 : ret;",
        "    if (len < ret)\n    {\n        SetLastError( ERROR_INSUFFICIENT_BUFFER );\n        return 0;\n    }\n" +
        "    locale_copy( buffer, str, ret * sizeof(WCHAR) );\n    return ret;"),
    functions("EnumSystemGeoID"),
    functions("GetGeoInfoW").replace("    if (!ptr)", "    if (!ptr || count < 0 || (count && !data))"),
    functions("GetUserGeoID")
      .replace("    HKEY hkey;", "    DWORD bytes = sizeof(bufferW);\n    WCHAR *end;")
      .replace('        name = L"Nation";', '        name = L"Nation";\n        ret = user_locale->igeoid;')
      .replace(/    if \(!RegOpenKeyExW\([\s\S]*?(?=    return ret;)/,
        `    if (!execute_RegGetValueW( HKEY_CURRENT_USER, L"Control Panel\\\\International\\\\Geo",
            name, RRF_RT_REG_SZ, NULL, bufferW, &bytes ) &&
        bytes >= sizeof(WCHAR) && bytes <= sizeof(bufferW) &&
        !(bytes % sizeof(WCHAR)) && !bufferW[bytes / sizeof(WCHAR) - 1])
    {
        GEOID configured = locale_reg_signed( bufferW, &end, 10 );
        if (end != bufferW && !*end) ret = configured;
    }
`),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-kernelbase-locale-functions.inc"),[
    readFileSync(path,"utf8").split("#include")[0],
    ...wideFunctions,
    intl,
    functions("get_locale_data compare_locale_names find_lcname_entry find_lcid_entry get_locale_by_name"),
    functions("EnumSystemLocalesW EnumSystemLocalesEx"),
    "static "+functions("NlsValidateLocale"),
    functions("locale_return_data locale_return_string locale_return_number"),
    '#include "kernelbase-locale-registry.h"',
    functions("locale_return_reg_number locale_return_grouping locale_return_strarray locale_return_strarray_concat find_format get_locale_sortname"),
    functions("get_locale_info").replace(/return locale_return_number\( (\w+)\[val\],/g,
      "if (val >= ARRAY_SIZE($1)) break;\n        return locale_return_number( $1[val],"),
    functions("GetLocaleInfoW GetLocaleInfoEx LocaleNameToLCID IsValidLocaleName GetUserDefaultLCID")
      .replace("    return get_locale_info( locale, lcid, info, buffer, len );",
        "    if (len < 0 || (len && !buffer))\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return 0;\n    }\n    return get_locale_info( locale, lcid, info, buffer, len );"),
    functions("LCIDToLocaleName").replace("    if (!locale)",
      "    if (!locale || count < 0 || (count && !name))"),
    functions("GetSystemDefaultLCID GetSystemDefaultLangID GetUserDefaultLangID"),
    section("dlls/kernelbase/thread.c","LCID WINAPI /* DECLSPEC_HOTPATCH */ GetThreadLocale(void)","return ret;\n}"),
    functions("ConvertDefaultLocale IsValidLocale SetThreadUILanguage"),
    wineFunction(join(wine,"dlls/kernelbase/thread.c"),"SetThreadLocale"),
    functions("GetSystemDefaultUILanguage").replace("RtlpQueryDefaultUILanguage( &lang, TRUE );",
      "lang = LANGIDFROMLCID( EXECUTE_UI_LANGID );"),
    // Only the wide entry point is exported by KernelBase. Drop the two
    // ANSI callback branches, which belong to Kernel32's EnumUILanguagesA.
    "static "+functions("Internal_EnumUILanguages")
      .replace("    char nameA[LOCALE_NAME_MAX_LENGTH];", "")
      .replace(/if \(unicode\)\s*\{([^{}]+)\}\s*else\s*\{[^{}]+\}/g, "{$1}"),
    functions("EnumUILanguagesW"),
    "static "+adapt(wineFunction(wide,"wcsspn")).replace("wcsspn(","locale_span("),
    functions("ResolveLocaleName").replace("wcsspn(","locale_span(")
      .replace("    if (!locale)", "    if (len < 0 || (len && !buffer)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }\n    if (!locale)"),
    functions("get_pattern_len"),
    formatter("get_date_format"),
    formatter("get_time_format"),
    functions("GetDateFormatW GetTimeFormatW GetDateFormatEx GetTimeFormatEx"),
    functions("grouping_to_string prepend_str format_number")
      .replace("return locale_copy( end - len, str, len * sizeof(WCHAR) );",
        "locale_copy( end - len, str, len * sizeof(WCHAR) );\n    return end - len;"),
    numberFormatter("get_number_format", "0"),
    numberFormatter("get_currency_format", "locale_wide_length(symbol)"),
    functions("GetNumberFormatW GetNumberFormatEx GetCurrencyFormatW GetCurrencyFormatEx"),
    section(name,"struct calendar\n","\n};"),
    functions("get_calendar_data cal_return_number get_calendar_info GetCalendarInfoW GetCalendarInfoEx"),
    functions("get_locale_codepage").replace("ansi_cpinfo.CodePage","GetACP()"),
    functions("get_lcid_codepage").replace("ansi_cpinfo.CodePage","GetACP()"),
    functions("GetDateFormatA GetTimeFormatA")
      .replaceAll("MultiByteToWideChar( cp, 0, format, -1, formatW, ARRAY_SIZE(formatW) );",
        "if (!MultiByteToWideChar( cp, 0, format, -1, formatW, ARRAY_SIZE(formatW) )) return 0;"),
    functions("GetLocaleInfoA VerLanguageNameA VerLanguageNameW"),
    "static "+functions("Internal_EnumCalendarInfo"),
    "static "+functions("Internal_EnumTimeFormats"),
    functions("EnumCalendarInfoExW EnumCalendarInfoExEx EnumTimeFormatsW EnumTimeFormatsEx"),
    wineFunction(main,"lcid_to_rfc1766"),
    adapt(wineFunction(main,"GetAcceptLanguagesW"))
      .replace("    HKEY mykey;\n","")
      .replace("    len = mystrlen * sizeof(WCHAR);",
        "    if (mystrlen > MAXDWORD / sizeof(WCHAR)) return E_OUTOFMEMORY;\n    len = mystrlen * sizeof(WCHAR);")
      .replace("    mystr[0] = 0;", "    if (!mystr) return E_OUTOFMEMORY;\n    mystr[0] = 0;")
      .replace(/    RegOpenKeyExW\([\s\S]*?    RegCloseKey\(mykey\);/,
        "    lres = execute_RegGetValueW(HKEY_CURRENT_USER, L\"Software\\\\Microsoft\\\\Internet Explorer\\\\International\",\n" +
        "            L\"AcceptLanguage\", RRF_RT_REG_SZ, &mytype, mystr, &len);\n" +
        "    if (lres || len < sizeof(WCHAR) || len % sizeof(WCHAR) || len / sizeof(WCHAR) > mystrlen ||\n" +
        "        mystr[len / sizeof(WCHAR) - 1]) { mystr[0] = 0; lres = ERROR_INVALID_DATA; }")
      .replaceAll("lstrlenW(", "locale_wide_length(")
      .replaceAll("lstrcpyW(", "locale_wide_copy("),
  ].join("\n\n"));
  writeKernelbaseSort(wine,work,wineFunction,section);
}
