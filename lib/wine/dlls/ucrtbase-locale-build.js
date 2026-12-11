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
    ["ctype.c", "_isctype_l _isctype _isspace_l isalpha isalnum isupper islower isdigit isspace isxdigit isprint tolower toupper __pctype_func"],
    ["wcs.c", "_iswctype_l iswctype _iswdigit_l _iswspace_l _iswalpha_l iswalpha iswdigit iswspace iswalnum iswxdigit _towlower_l towlower _towupper_l towupper _wcslwr_s_l _wcslwr _wcsicmp_l _wcsicmp _wcsnicmp_l _wcsnicmp"],
    ["locale.c", "localeconv __lconv_init ___lc_codepage_func ___lc_collate_cp_func ___lc_locale_name_func _configthreadlocale _lock_locales _unlock_locales _Getdays _Getmonths _Gettnames _W_Getdays _W_Getmonths _W_Gettnames"],
    ["mbcs.c", "___mb_cur_max_func btowc"],
    ["string.c", "_strnicmp_l _strnicmp _stricmp _strtoi64_l _strtoi64 _strtoui64_l _strtoui64 _atoi_l _atol_l atol _strtol_l strtol _strtoul_l strtoul"],
    ["wcs.c", "wctoint _wcstoi64_l _wcstoi64 _wcstol_l wcstol _wtol_l _wtol _wtoi_l _wtoi _wtoi64_l _wtoi64 _wcstoui64_l _wcstoui64 _wcstoul_l wcstoul"],
    ["string.c", "fpnum fpnum_double hex2int fpnum_parse16 bnum_to_mant fpnum_parse_bnum fpnum_parse strtod_str_get strtod_str_unget strtod_helper _strtod_l strtod _strtof_l strtof"],
    ["wcs.c", "strtod_wstr_get strtod_wstr_unget _wcstod_l wcstod _wcstof_l wcstof _wtof"],
    ["mbcs.c", "mbrtowc _mbstowcs_l _mbstowcs_s_l _mbstowcs_s"],
    ["math.c", "lroundf"],
    ["string.c", "ltow_helper _ltow_s _itow_s _ultow_s"],
  ].flatMap(([file, names]) => names.split(" ").map(name => {
    const fn = wineFunction(path(file), name);
    // Preserve Wine's branches for the built-in C locale. Other locale
    // objects require Wine's locale creation and NLS mapping infrastructure.
    if (name === "_isctype_l")
      return fn.slice(0, indexOf(fn, "\n  if (locinfo->mb_cur_max")) + "\n  return 0;\n}";
    if (name === "tolower")
      return fn.replace(/    if\(initial_locale\)\n +/, "    ").replace(/\n    return _tolower_l\(c, NULL\);/, "");
    if (name === "toupper")
      return fn.replace(/    if\(initial_locale\)\n +/, "    ").replace(/\n    return _toupper_l\(c, NULL\);/, "");
    if (name === "_towlower_l" || name === "_towupper_l") {
      const start = indexOf(fn, name === "_towlower_l" ? "        if(c >= 'A'" : "        if(c >= 'a'");
      const end = indexOf(fn, "\n    }", start);
      return fn.slice(0, indexOf(fn, "\n{")) + "\n{\n" + fn.slice(start, end) + "\n}";
    }
    if (name === "_wcsicmp_l" || name === "_wcsnicmp_l" || name === "_wcslwr_s_l")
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
    if (name === "lroundf")
      return fn.replace("if (f != (float)(__msvcrt_long)f)", "if (!(f >= -0x1p31f && f < 0x1p31f))");
    if (name === "ltow_helper")
      return fn.replace("        val = -value;", "        val = 0u - (__msvcrt_ulong)value;");
    return fn;
  }));
  writeFileSync(join(work, "wine-ucrt-locale.inc"), funcs.join("\n\n"));
  const time=readText(path("time.c"));
  const timeConstants=time.split("\n").filter(line=>/^#define (SECSPERDAY|TICKSPERSEC|SECS_1601_TO_1970)\b/.test(line));
  writeFileSync(join(work,"wine-ucrt-epoch-time.inc"),[
    ...timeConstants, wineFunction(path("time.c"),"_time64"),
  ].join("\n"));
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
  writeFileSync(join(work,"wine-ucrt-time.inc"),portable+"\n"+wineFunction(path("time.c"),"wcsftime_helper")+
    "\n"+wineFunction(path("time.c"),"_Wcsftime"));
}
