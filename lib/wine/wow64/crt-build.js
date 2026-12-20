// Compile cdecl code inside PE32: initializer callbacks and pointer arrays
// cannot be executed or traversed by the AMD64 C runtime.
import {writeUcrtLocale} from "../dlls/ucrtbase-locale-build.js";
import {join} from "node:path";
import {wineSpec} from "../spec.js";
import {writeFileSync} from "node:fs";
import {indexOf,readText} from "../../build-tools.js";

export function buildCrt32(wine,work,out,runZig,wineFunction) {
  // Keep the public lock numbers and the CRT's lazy, recursive lock table
  // together. Guest critical sections do not carry Wine's debug list.
  const locks=readText(join(wine,"dlls/msvcrt/lock.c"));
  const table=locks.slice(indexOf(locks,"typedef struct"),indexOf(locks,"#if _MSVCR_VER == 110"))
    .replace("InitializeCriticalSectionEx( &(lock_table[ locknum ].crit), 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO );",
             "InitializeCriticalSection( &lock_table[ locknum ].crit );")
    .replace(/^  lock_table.*\.crit\.DebugInfo->Spare.*\n/gm,"");
  writeFileSync(join(work,"wine-msvcrt32-lock.inc"),[
    readText(join(wine,"dlls/msvcrt/mtdll.h")),table,wineFunction(locks,"msvcrt_free_locks"),
  ].join("\n"));
  const sections=[
    ["ntdll/string.c","memcpy memmove memcmp memset strlen strcpy strcmp strncmp strchr strncpy memchr strcat strrchr strstr"],
    ["ntdll/string.c","_ultoa"],
    ["msvcrt/misc.c","rand srand"],
    ["msvcrt/cpp.c","__std_type_info_compare __std_type_info_hash __std_type_info_destroy_list"],
    ["msvcrt/math.c","_clearfp _control87 _controlfp _fpclass _finite _isnan __setusermatherr"],
    ["msvcrt/wcs.c","wcslen wcscmp wcsncmp wcscpy wcscat wcschr wcsrchr wcsstr _wcsdup wcstok_s wcsnlen"],
    ["msvcrt/heap.c","_callnewh _set_new_handler _query_new_handler _set_new_mode _query_new_mode malloc calloc free realloc operator_new operator_delete"],
    ["msvcrt/string.c","_strdup strnlen"],
    ["msvcrt/data.c","_initterm _initterm_e _configure_narrow_argv _configure_wide_argv"],
    ["msvcrt/exit.c","__dllonexit _set_purecall_handler _get_purecall_handler _purecall"],
  ];
  const names=("atoi atol _atoi64 strtol strtoul wcstol wcstoul _wtoi _wtol _wtoi64 _wcstoi64 _wcstoui64 "+
    "_strnicmp _stricmp toupper tolower isalnum isalpha isdigit isspace isxdigit "+
    "iswalpha iswspace iswdigit iswpunct iswctype towlower towupper _wcsicmp _wcsnicmp _wcslwr _wcslwr_s strtod atof").split(" ");
  const selection=new Set([...names,...("_strnicmp_l _atoi_l _atol_l _strtoi64_l _strtol_l _strtoul_l _isctype_l _isctype _isspace_l "+
    "wctoint _wcstoi64_l _wcstol_l _wtol_l _wtoi_l _wtoi64_l _wcstoui64_l _wcstoul_l "+
    "_towlower_l _towupper_l _wcsicmp_l _wcsnicmp_l _wcslwr_s_l _iswctype_l _iswalpha_l _iswspace_l _iswdigit_l _iswpunct_l "+
    "fpnum fpnum_double hex2int fpnum_parse16 bnum_to_mant fpnum_parse_bnum fpnum_parse "+
    "strtod_str_get strtod_str_unget strtod_helper _strtod_l").split(" ")]);
  const locale=writeUcrtLocale(wine,work,(file,name)=>wineFunction(readText(file),name),selection);
  writeFileSync(join(work,"wine-msvcrt32-locale.inc"),locale);
  const math=readText(join(wine,"dlls/msvcrt/math.c"));
  const parts=[
    ...readText(join(wine,"include/msvcrt/float.h")).match(/^#define _(?:FPCLASS|MCW|EM|RC|DN|SW|PC|IC)_.*$/gm),
    wineFunction(math,"math_error"),
    ...["get_mxcsr","set_mxcsr","_setfp_sse","_setfp","__control87_2"].map(name=>wineFunction(math,name)),
  ];
  const exit=readText(join(wine,"dlls/msvcrt/exit.c"));
  sections.push(["msvcrt/exit.c","_initialize_onexit_table _register_onexit_function _execute_onexit_table "+
    "_onexit _crt_atexit _cexit _c_exit _register_thread_local_exe_atexit_callback"]);
  for (const name of ["initialize_onexit_table","register_onexit_function","execute_onexit_table","call_atexit"])
    parts.push(wineFunction(exit,name));
  names.push("_initialize_narrow_environment");
  for (const [file,functions] of sections) {
    const source=readText(join(wine,"dlls",file));
    if (file==="ntdll/string.c" && functions.includes("memcpy")) parts.push(wineFunction(source,"memset_aligned_32"));
    for (const name of functions.split(" ")) {
      parts.push(wineFunction(source,name));
      names.push(name);
    }
  }
  const sort=readText(join(wine,"dlls/ntdll/misc.c"));
  for(const name of ["compare_wrapper","swap","small_sort","quick_sort","qsort_s","qsort","bsearch_s","bsearch"])
    parts.push(wineFunction(sort,name));
  const errors=readText(join(wine,"dlls/msvcrt/errno.c"));
  const parameters=["_invalid_parameter","_invalid_parameter_noinfo","_get_invalid_parameter_handler",
    "_set_invalid_parameter_handler","_get_thread_local_invalid_parameter_handler","_set_thread_local_invalid_parameter_handler"];
  writeFileSync(join(work,"wine-msvcrt32-parameters.inc"),parameters.map(n=>wineFunction(errors,n)).join("\n\n"));
  names.push(...parameters,"frexp");
  // Compile after the parameter handlers so invalid input follows the
  // same thread-local error path as the other checked CRT functions.
  const strings=readText(join(wine,"dlls/msvcrt/string.c"));
  const heap=readText(join(wine,"dlls/msvcrt/heap.c"));
  const copies=["memmove_s","memcpy_s","wmemmove_s","wmemcpy_s"];
  const integers=("_ltoa_s _ltow_s _itoa_s _itoa _ltoa _itow_s _itow _ltow _ultow "+
    "_ui64toa _ui64tow _i64toa _i64tow _ui64toa_s _ui64tow_s _ultoa_s _ultow_s _i64toa_s _i64tow_s").split(" ");
  writeFileSync(join(work,"wine-msvcrt32-checked.inc"),[
    ...copies.map(name=>wineFunction(heap,name)),
    ...["ltoa_helper","ltow_helper",...integers].map(name=>wineFunction(strings,name)),
  ].join("\n\n"));
  names.push(...copies,...integers);
  const env=readText(join(wine,"dlls/msvcrt/environ.c"));
  parts.push(wineFunction(env,"env_get_index").replace("strnicmp(","_strnicmp("),
    wineFunction(env,"getenv_helper"));
  names.push("__stdio_common_vsprintf","__stdio_common_vswprintf","__stdio_common_vsprintf_s",
    "__stdio_common_vswprintf_s","__stdio_common_vsnprintf_s","__stdio_common_vsnwprintf_s",
    "_vscwprintf","_vsnprintf","_vsnwprintf","_vsnwprintf_s","_snprintf_s","_snwprintf_s","swprintf_s","mbtowc");
  names.push("qsort_s","qsort","bsearch_s","bsearch","getenv","floorf","powf","round","sin","cos");
  writeFileSync(join(work,"wine-msvcrt32.inc"),parts.join("\n\n"));
  // The i386 entry point must save the caller's registers before a C
  // prologue can modify ESP. Wine's matching longjmp restores that layout.
  const except=readText(join(wine,"dlls/msvcrt/except_i386.c"));
  const jump=readText(join(wine,"include/msvcrt/setjmp.h"));
  const registers=readText(join(wine,"libs/winecrt0/setjmp.c"));
  const region=(source,start,end)=>{
    const at=source.indexOf(start),stop=source.indexOf(end,at);
    if (at<0 || stop<0) throw Error("Missing i386 CRT fragment "+start);
    return source.slice(at,stop);
  };
  writeFileSync(join(work,"wine-msvcrt32-jump.inc"),[
    region(jump,"typedef struct __JUMP_BUFFER","#define _JBLEN"),
    region(except,"typedef struct MSVCRT_EXCEPTION_FRAME","} MSVCRT_EXCEPTION_FRAME;")+"} MSVCRT_EXCEPTION_FRAME;",
    region(except,"#define MSVCRT_JMP_MAGIC","\n/*******************************************************************"),
    "DEFINE_SETJMP_ENTRYPOINT( _setjmp3 )",
    wineFunction(except,"__regs__setjmp3").replace("NtCurrentTeb()->Tib.ExceptionList","__readfsdword(0)"),
    wineFunction(except,"_global_unwind2"),
    region(registers,"__ASM_GLOBAL_FUNC( __wine_longjmp,","\n#elif defined(__arm64ec__)"),
  ].join("\n"));
  names.push("_setjmp3","longjmp","_global_unwind2","_lock","_unlock");
  // Only publish UCRT alternate spellings with the same cdecl ABI and a
  // real implementation in the PE32 runtime.
  const available=new Set([...names,"_errno","setlocale"]),alternates=[];
  for (const [name,{target,type}] of wineSpec(join(wine,"dlls"),"ucrtbase",true))
    if (type==="cdecl" && name==="_o_"+target && available.has(target))
      alternates.push(name+"="+target);
  const aliases={operator_new:"??2@YAPAXI@Z",operator_delete:"??3@YAXPAX@Z"};
  writeFileSync(join(work,"msvcrt32.def"),["LIBRARY msvcrt.dll","EXPORTS",
    ...names.map(name=>aliases[name] ? aliases[name]+"="+name : name),
    ...alternates,"_errno","setlocale","_adjust_fdiv=MSVCRT__adjust_fdiv DATA",""].join("\n"));
  runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-iquote",".","-iquote",join(wine,"libs/compiler-rt/lib/builtins"),"-c",join(import.meta.dirname,"msvcrt.c"),"-o","msvcrt32.obj");
  const musl=join(wine,"libs/musl/src");
  const mathObjects=["powf","powf_data","exp2f_data","floorf","round","frexp",
    "sin","cos","__sin","__cos","__rem_pio2","__rem_pio2_large","rint","floor","scalbn"].map(name=>{
    const object="crt32-"+name+".obj";
    runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-D_CRTBLD","-D_DOMAIN=1","-D_SING=2","-D_OVERFLOW=3","-D_UNDERFLOW=4",
      "-D__BYTE_ORDER=__BYTE_ORDER__","-D__LITTLE_ENDIAN=__ORDER_LITTLE_ENDIAN__",
      "-I",join(musl,"internal"),"-c",join(musl,"math",name+".c"),"-o",object);
    return object;
  });
  runZig("lld-link","/dll","/entry:DllMain","/machine:x86","/nodefaultlib","/safeseh:no",
    "/base:0x65800000","/def:msvcrt32.def","/implib:i386-msvcrt.lib",
    "/out:"+join(out,"i386-msvcrt.dll"),"msvcrt32.obj",...mathObjects,"i386-kernel32.lib");
}
