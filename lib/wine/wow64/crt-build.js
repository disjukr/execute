// Compile cdecl code inside PE32: initializer callbacks and pointer arrays
// cannot be executed or traversed by the AMD64 C runtime.
import {join} from "node:path";
import {writeFileSync} from "node:fs";
import {readText,indexOf} from "../../build-tools.js";

export function buildCrt32(wine,work,out,runZig,wineFunction) {
  const sections=[
    ["ntdll/string.c","memcpy memmove memcmp memset strlen strcpy strcmp strncmp strchr strncpy"],
    ["ntdll/string.c","_atoi64 atoi atol _ultoa tolower _strnicmp _stricmp"],
    ["ntdll/string.c","isalnum isalpha isdigit isspace isxdigit"],
    ["msvcrt/misc.c","rand srand"],
    ["msvcrt/math.c","_clearfp _control87 _controlfp _fpclass _finite _isnan"],
    ["msvcrt/wcs.c","wcslen"],
    ["msvcrt/heap.c","_callnewh _set_new_handler _query_new_handler _set_new_mode _query_new_mode malloc calloc free realloc operator_new operator_delete"],
    ["msvcrt/string.c","_strdup"],
    ["msvcrt/data.c","_initterm"],
    ["msvcrt/exit.c","__dllonexit"],
  ];
  const names=[];
  const math=readText(join(wine,"dlls/msvcrt/math.c"));
  const parts=[
    ...readText(join(wine,"include/msvcrt/float.h")).match(/^#define _(?:FPCLASS|MCW|EM|RC|DN|SW|PC|IC)_.*$/gm),
    ...["get_mxcsr","set_mxcsr","_setfp_sse","_setfp","__control87_2"].map(name=>wineFunction(math,name)),
  ];
  for (const [file,functions] of sections) {
    const source=readText(join(wine,"dlls",file));
    if (functions.startsWith("memcpy ")) {
      const table=indexOf(source,"static const unsigned short ctypes[257]");
      parts.push(source.slice(table,indexOf(source,"\n};",table)+3),wineFunction(source,"memset_aligned_32"));
    }
    for (const name of functions.split(" ")) {
      parts.push(wineFunction(source,name));
      names.push(name);
    }
  }
  writeFileSync(join(work,"wine-msvcrt32.inc"),parts.join("\n\n"));
  const aliases={operator_new:"??2@YAPAXI@Z",operator_delete:"??3@YAXPAX@Z"};
  writeFileSync(join(work,"msvcrt32.def"),["LIBRARY msvcrt.dll","EXPORTS",
    ...names.map(name=>aliases[name] ? aliases[name]+"="+name : name),
    "_errno","setlocale","_adjust_fdiv=MSVCRT__adjust_fdiv DATA",""].join("\n"));
  runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-iquote",".","-c",join(import.meta.dirname,"msvcrt.c"),"-o","msvcrt32.obj");
  runZig("lld-link","/dll","/entry:DllMain","/machine:x86","/nodefaultlib","/safeseh:no",
    "/base:0x65800000","/def:msvcrt32.def","/implib:i386-msvcrt.lib",
    "/out:"+join(out,"i386-msvcrt.dll"),"msvcrt32.obj","i386-kernel32.lib");
}
