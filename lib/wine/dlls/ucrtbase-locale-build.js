import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeUcrtLocale(wine, work, wineFunction, selection) {
  const path = file => join(wine, "dlls/msvcrt", file);
  const ctype = readText(path("ctype.c"));
  const ctypeStart = indexOf(ctype, "/* Some abbreviations");
  const ctypeEnd = indexOf(ctype, "WORD *MSVCRT__pwctype", ctypeStart);
  const locale = readText(path("locale.c"));
  const conventionsStart = indexOf(locale, "static char cloc_dec_point[]");
  const conventionsEnd = indexOf(locale, "/* Friendly country strings", conventionsStart);
  const source = readText(path("msvcrt.h"));
  const timeTypeStart=indexOf(source,"typedef struct __lc_time_data {");
  const timeTypeEnd=indexOf(source,"} __lc_time_data;",timeTypeStart)+"} __lc_time_data;".length;
  const timeTableStart=indexOf(locale,"__lc_time_data cloc_time_data =");
  const timeTableEnd=indexOf(locale,"\n};",timeTableStart)+3;
  const fpStart = indexOf(source, "enum fpmod {");
  const fpEnd = indexOf(source, "struct fpnum fpnum_parse", fpStart);
  writeFileSync(join(work, "wine-ucrt-locale-data.inc"),
    ctype.slice(ctypeStart, ctypeEnd) + locale.slice(conventionsStart, conventionsEnd) +
    source.slice(fpStart, fpEnd)+"\n"+source.slice(timeTypeStart,timeTypeEnd)+"\nstatic "+
    locale.slice(timeTableStart,timeTableEnd));
  copyFileSync(path("bnum.h"), join(work, "wine-ucrt-bnum.h"));

  const funcs = [
    ["ctype.c", "iswascii _isctype_l _isctype _isspace_l isalpha isalnum isupper islower isdigit isspace isxdigit isprint tolower toupper __pctype_func __isascii wctype"],
    ["wcs.c", "_iswctype_l iswctype _iswalnum_l iswalnum _iswalpha_l iswalpha _iswblank_l iswblank _iswcntrl_l iswcntrl _iswdigit_l iswdigit _iswgraph_l iswgraph _iswlower_l iswlower _iswprint_l iswprint _iswpunct_l iswpunct _iswspace_l iswspace _iswupper_l iswupper _iswxdigit_l iswxdigit"],
    ["wcs.c", "_towlower_l towlower _towupper_l towupper _wcslwr_s_l _wcslwr_s _wcslwr _wcsupr_s_l _wcsupr_s _wcsupr_l _wcsupr _wcsicmp_l _wcsicmp _wcsnicmp_l _wcsnicmp"],
    ["locale.c", "localeconv __lconv_init ___lc_codepage_func ___lc_collate_cp_func ___lc_locale_name_func _configthreadlocale _lock_locales _unlock_locales _Getdays _Getmonths _Gettnames _W_Getdays _W_Getmonths _W_Gettnames"],
    ["mbcs.c", "___mb_cur_max_func btowc"],
    ["string.c", "_strnicmp_l _strnicmp _stricmp_l _stricmp _strtoi64_l _strtoi64 _strtoui64_l _strtoui64 _atoi_l _atol_l atol _strtol_l strtol _strtoul_l strtoul"],
    ["wcs.c", "wctoint _wcstoi64_l _wcstoi64 _wcstol_l wcstol _wtol_l _wtol _wtoi_l _wtoi _wtoi64_l _wtoi64 _wcstoui64_l _wcstoui64 _wcstoul_l wcstoul"],
    ["string.c", "fpnum fpnum_double hex2int fpnum_parse16 bnum_to_mant fpnum_parse_bnum fpnum_parse strtod_str_get strtod_str_unget strtod_helper _strtod_l strtod _strtof_l strtof"],
    ["wcs.c", "strtod_wstr_get strtod_wstr_unget _wcstod_l wcstod _wcstof_l wcstof _wtof wcsrtombs_l wcsrtombs_s_l wcstombs_s wcstombs"],
    ["mbcs.c", "mbrtowc _mbstowcs_l _mbstowcs_s_l _mbstowcs_s mbstowcs"],
    ["locale.c", "_wsetlocale"],
    ["math.c", "lroundf lround llroundf llround lrint lrintf"],
    ["string.c", "ltow_helper _ltow _ltow_s _swab _itow_s _ultow_s _ultoa _ultoa_s _itow _ui64tow _i64tow_s"],
    ["string.c", "ltoa_helper _ltoa_s _ltoa _itoa_s"],
    ["string.c", "atof _atoi64 _memicmp_l _memicmp"],
    ["mbcs.c", "u_strcmp _mbscmp_l _mbscmp _mbstrlen_l _mbstrlen"],
  ].flatMap(([file, names]) => names.split(" ").filter(name => !selection || selection.has(name)).map(name => {
    const fn = wineFunction(path(file), name);
    // C and en-US.UTF8 share the initial single-byte tables. The wide case
    // functions can use Wine's LCMapStringW branch for the UTF-8 locale.
    if (name === "_isctype_l")
      return fn.slice(0, indexOf(fn, "\n  if (locinfo->mb_cur_max")) + "\n  return 0;\n}";
    if (name === "tolower")
      return fn.replace(/    if\(initial_locale\)\n +/, "    ").replace(/\n    return _tolower_l\(c, NULL\);/, "");
    if (name === "toupper")
      return fn.replace(/    if\(initial_locale\)\n +/, "    ").replace(/\n    return _toupper_l\(c, NULL\);/, "");
    if (name === "_mbscmp_l")
      return fn.replace("  pthreadmbcinfo mbcinfo;\n\n","")
        .replace(/  mbcinfo = [\s\S]*?(?=  return u_strcmp)/,"");
    if (name === "_mbstrlen_l")
      return fn.slice(0,indexOf(fn,"\n{"))+"\n{\n    return strlen(str);\n}";
    if (name === "_wcsicmp_l" || name === "_wcsnicmp_l" || name === "_wcslwr_s_l" || name === "_wcsupr_s_l")
      return fn.replace(/^ +_locale_tstruct tmp = \{0\};\n/m, "")
        .replace(/^ +if\s*\(!locale\)\n +locale = get_current_locale_noalloc\(&tmp\);\n\n/m, "")
        .replace(/^ +free_locale_noalloc\(&tmp\);\n/gm, "");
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
    if (name === "mbrtowc") {
      const single=indexOf(fn,"    if(locinfo->mb_cur_max == 1) {");
      const convert=indexOf(fn,"    if(len > 0)",single);
      return (fn.slice(0,single) + "    tmpstr[len++] = *str;\n\n" + fn.slice(convert))
        .replace("    mbstate_t s = (state ? *state : 0);\n","")
        .replace("    if(state)\n        *state = s;\n","");
    }
    if (name === "_mbstowcs_l") {
      const single=indexOf(fn,"        if(!wcstr)");
      const end=indexOf(fn,"        return i;",single)+"        return i;".length;
      return fn.slice(0,indexOf(fn,"    pthreadlocinfo locinfo;"))+
        "    size_t i;\n"+fn.slice(indexOf(fn,"\n    if(!mbstr)"),indexOf(fn,"\n    if(!locale)"))+
        "\n"+fn.slice(single,end).replace(/^    /gm,"")+"\n}";
    }
    if (name === "_mbstowcs_s_l")
      return fn.replace("    if (!MSVCRT_CHECK_PMT(wcstr != NULL))","    if (!MSVCRT_CHECK_PMT(wcstr != NULL && size != 0))");
    if (name === "wcsrtombs_l") {
      const single=indexOf(fn,"        size_t i;");
      const end=indexOf(fn,"        return i;",single)+"        return i;".length;
      return fn.slice(0,indexOf(fn,"    pthreadlocinfo locinfo;"))+
        fn.slice(single,end).replace(/^    /gm,"")+"\n}";
    }
    if (name === "wcsrtombs_s_l")
      return fn.replace("    if (!MSVCRT_CHECK_PMT(mbstr != NULL))","    if (!MSVCRT_CHECK_PMT(mbstr != NULL && size != 0))");
    // Validate the floating value before casting. INT64_MAX cannot be
    // represented exactly as a double, so the upper bound is exclusive.
    if (name === "llround")
      return fn.replace("if (d != (double)(__int64)d)", "if (!(d >= -0x1p63 && d < 0x1p63))");
    if (name === "llroundf")
      return fn.replace("if (f != (float)(__int64)f)", "if (!(f >= -0x1p63f && f < 0x1p63f))");
    if (name === "lround")
      return fn.replace("if (d != (double)(__msvcrt_long)d)", "if (!(d >= -0x1p31 && d < 0x1p31))");
    if (name === "lrint" || name === "lrintf") {
      // Do not cast out-of-range floats while testing the Wine error path.
      const v=name==="lrint" ? "d" : "f";
      return fn.replace("rintf(x)", "rint(x)").replace(/if \(\([^]*?\) \{/,
        "if (!("+v+" >= -0x1p31 && "+v+" < 0x1p31)) {");
    }
    if (name === "lroundf")
      return fn.replace("if (f != (float)(__msvcrt_long)f)", "if (!(f >= -0x1p31f && f < 0x1p31f))");
    if (name === "_ui64tow")
      return fn.replace("    pos = &buffer[64];", "    if (!MSVCRT_CHECK_PMT(str && radix >= 2 && radix <= 36)) return NULL;\n    pos = &buffer[64];");
    if (name === "_i64tow_s")
      return fn.replace("        val = -value;", "        val = 0ULL - (unsigned __int64)value;");
    if (name === "ltow_helper" || name === "ltoa_helper")
      return fn.replace("        val = -value;", "        val = 0u - (__msvcrt_ulong)value;");
    return fn;
  }));
  if (selection) return funcs.join("\n\n");
  writeFileSync(join(work, "wine-ucrt-locale.inc"), funcs.join("\n\n"));
  const time=readText(path("time.c"));
  const timeConstants=time.split("\n").filter(line=>/^#define (SECSPERDAY|TICKSPERSEC|TICKSPERMSEC|SECS_1601_TO_1970)\b/.test(line));
  writeFileSync(join(work,"wine-ucrt-epoch-time.inc"),[
    ...timeConstants, wineFunction(path("time.c"),"_time64"), wineFunction(path("time.c"),"_time32"),
  ].join("\n"));
  const timezone=join(wine,"dlls/kernelbase/locale.c");
  const monthStart=indexOf(time,"static const int MonthLengths[2][12]");
  const monthEnd=indexOf(time,"\n};",monthStart)+3;
  writeFileSync(join(work,"wine-ucrt-localtime.inc"),[
    ...time.split("\n").filter(line=>/^#define (TICKS_1601_TO_1970)\b/.test(line)),
    ...source.split("\n").filter(line=>/^#define _MAX__TIME64_T\b/.test(line)),
    time.slice(monthStart,monthEnd),
    ...["compare_tzdate","daylight_lt_std","get_timezone_id","SystemTimeToTzSpecificLocalTime"].map(name=>
      wineFunction(timezone,name)
        .replace("BOOL WINAPI DECLSPEC_HOTPATCH SystemTimeToTzSpecificLocalTime","static BOOL crt_system_time_to_zone")
        .replace(/    TIME_ZONE_INFORMATION tzinfo;\n/,"")
        .replace(/    if \(!info\)\n    \{[\s\S]*?\n    \}\n\n/,"")),
    wineFunction(path("time.c"),"write_invalid_msvcrt_tm"),
    time.slice(indexOf(time,"int MSVCRT___daylight"),
      indexOf(time,"static TIME_ZONE_INFORMATION tzi = {0};")+"static TIME_ZONE_INFORMATION tzi = {0};".length),
    wineFunction(path("time.c"),"_tzset")
      .replace('    char *tz = getenv("TZ");','    char zone[128];\n    char *tz = crt_zone_env(zone, ARRAY_SIZE(zone));')
      .replace("if(tz && tz[0])","if(tz && strlen(tz) >= 3)")
      .replace("        memset(&tzi, 0, sizeof(tzi));","        crt_clear_time_zone(&tzi);\n        MSVCRT__dstbias = -3600;")
      .replaceAll("lstrcpynA","crt_copy_zone_name")
      .replace("strtol(tz, &tz, 10)*3600","crt_zone_part(tz, &tz, 24)*3600")
      .replace("strtol(tz+1, &tz, 10)*60","crt_zone_part(tz+1, &tz, 59)*60")
      .replace("strtol(tz+1, &tz, 10);","crt_zone_part(tz+1, &tz, 59);")
      .replace("GetTimeZoneInformation(&tzi)","crt_guest_time_zone(&tzi)"),
    wineFunction(path("time.c"),"_tzset_init"),
    wineFunction(path("time.c"),"is_dst")
      .replace("SystemTimeToTzSpecificLocalTime","crt_system_time_to_zone")
      .replaceAll("memset(&tmp, 0, sizeof(tmp));","crt_clear_time_zone(&tmp);"),
    time.slice(indexOf(time,"#if _MSVCR_VER == 0\n#define MIN_GMTIME64_TIME"),
      indexOf(time,"static inline BOOL IsLeapYear")),
    ...["_gmtime64_s","_gmtime64","_gmtime32_s","_gmtime32","mktime_helper","_mktime64","_mktime32",
      "_mkgmtime64","_mkgmtime32","_difftime64","_difftime32","_ftime64","_ftime64_s","_timespec64_get",
      "__p__daylight","__p__timezone","__p__dstbias"].map(name=>wineFunction(path("time.c"),name)
        .replace("    if(_gmtime64_s", "    if(!data->time_buffer) return NULL;\n    if(_gmtime64_s")
        .replace("    ret = mstm->tm_year", "    if (!mstm) { *_errno() = EINVAL; return -1; }\n    ret = (__time64_t)mstm->tm_year")
        .replace("GetTimeZoneInformation( &tzinfo)", "crt_guest_time_zone(&tzinfo)")),
    wineFunction(path("time.c"),"_localtime64_s")
      .replace("int CDECL _localtime64_s","static int crt_localtime")
      .replace("    _tzset_init();\n",""),
    wineFunction(path("time.c"),"_localtime64")
      .replace("    if(_localtime64_s", "    if(!data->time_buffer) return NULL;\n    if(_localtime64_s"),
  ].join("\n\n"));
  const timeStart=indexOf(time,"#define strftime_str(");
  const timeEnd=indexOf(time,"static size_t strftime_helper(",timeStart);
  const wideTime=time.slice(timeStart,timeEnd);
  const tzStart=indexOf(wideTime,"#if _MSVCR_VER>=140\nstatic inline BOOL strftime_tzdiff");
  const tzEnd=indexOf(wideTime,"static size_t strftime_impl",tzStart);
  let portable=wideTime.slice(0,tzStart)+wideTime.slice(tzEnd);
  const abbreviationStart=indexOf(portable,"        case 'z':");
  const abbreviationEnd=indexOf(portable,"        case 'U':",abbreviationStart);
  portable=portable.slice(0,abbreviationStart)+"        case 'z':\n        case 'Z':\n"+
    "            *_errno() = ENOSYS;\n            goto einval_error;\n"+portable.slice(abbreviationEnd);
  writeFileSync(join(work,"wine-ucrt-time.inc"),[portable,
    ...["wcsftime_helper","_Wcsftime","wcsftime"].map(name=>wineFunction(path("time.c"),name)),
  ].join("\n"));
}
