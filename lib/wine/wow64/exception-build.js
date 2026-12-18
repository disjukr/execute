import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,readText} from "../../build-tools.js";

// i386 MinGW does not emit the MSVC exception tables used by __try.
// Wine's register save, frame stack and unwind target use FS:0 directly.
export function writePageFaultFrame(wine,work) {
  const crt=join(wine,"libs/winecrt0");
  const jump=readText(join(crt,"setjmp.c"));
  const seh=readText(join(crt,"exception.c"));
  const section=(source,start,end)=>{
    const at=indexOf(source,start);
    return source.slice(at,indexOf(source,end,at));
  };
  writeFileSync(join(work,"wine-i386-except.inc"),[
    section(jump,"__ASM_GLOBAL_FUNC( __wine_setjmpex,","\n#elif defined(__arm64ec__)"),
    section(seh,"__ASM_GLOBAL_FUNC( __wine_rtl_unwind,","\n#elif defined(__x86_64__)"),
    section(seh,"static void DECLSPEC_NORETURN unwind_target(void)","\nDWORD __cdecl __wine_exception_handler("),
    section(seh,"DWORD __cdecl __wine_exception_handler_page_fault(","\nDWORD __cdecl __wine_exception_handler_all("),
  ].join("\n"));
}
