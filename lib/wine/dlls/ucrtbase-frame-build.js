import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf} from "../../build-tools.js";

export function writeFrameHandler(wine,work) {
  const root=join(wine,"dlls/msvcrt");
  const source=name=>readFileSync(join(root,name),"utf8");
  const eh=source("except.c"), abi=source("cppexcept.h"), types=source("cxx.h"), arch=source("except_x86_64.c");
  const part=(s,a,b)=>s.slice(indexOf(s,a),indexOf(s,b,indexOf(s,a)));
  const fn=(s,a)=>{const start=indexOf(s,a);return s.slice(start,indexOf(s,"\n}",start)+2)};
  const runtime=source("msvcrt.h");
  const signal=readFileSync(join(wine,"dlls/ntdll/signal_x86_64.c"),"utf8");
  const jumpStart=indexOf(signal,"__ASM_GLOBAL_FUNC( NTDLL__setjmpex,");
  const jumpEnd=indexOf(signal,"/***********************************************************************\n *           RtlUserThreadStart",jumpStart);
  writeFileSync(join(work,"wine-ucrt-jump.c"),[
    signal.slice(0,indexOf(signal,"#ifdef __x86_64__")),
    '#include "ntstatus.h"', '#include "windef.h"', '#include "winbase.h"', '#include "winternl.h"',
    '#include "wine/asm.h"', '#include <setjmp.h>',
    signal.slice(jumpStart,jumpEnd)
      .replaceAll("NTDLL__setjmpex","execute_crt_setjmp")
      .replaceAll("NTDLL_longjmp","execute_crt_longjmp")
      .replaceAll("longjmp_regs","execute_crt_longjmp_regs"),
  ].join("\n"));
  writeFileSync(join(work,"wine-ucrt-frame.inc"),[
    part(types,"#define CLASS_IS_SIMPLE_TYPE","#ifdef __i386__"),
    "#define RTTI_USE_RVA 1\n#define CXX_USE_RVA 1",
    part(types,"typedef void (*vtable_ptr)(void);","extern const vtable_ptr type_info_vtable;"),
    fn(types,"static inline void *cxx_rva( unsigned int"),
    part(abi,"#define CXX_FRAME_MAGIC_VC6","static inline BOOL is_cxx_exception"),
    fn(abi,"static inline void *get_this_pointer"),
    part(abi,"static inline void call_copy_ctor","\n#endif"),
    fn(abi,"static inline const cxx_type_info *find_caught_type"),
    fn(abi,"static inline void copy_exception"),
    part(runtime,"typedef struct _frame_info\n","frame_info* __cdecl _CreateFrameInfo"),
    "void __DestructExceptionObject(EXCEPTION_RECORD *);",
    fn(eh,"frame_info* CDECL _CreateFrameInfo("), fn(eh,"void CDECL _FindAndUnlinkFrame("),
    fn(eh,"BOOL __cdecl _IsExceptionObjectToBeDestroyed("),
    fn(eh,"BOOL CDECL __CxxRegisterExceptionObject("),fn(eh,"void CDECL __CxxUnregisterExceptionObject("),
    part(arch,"extern void *call_exc_handler(", "/*******************************************************************\n *\t\tlongjmp"),
    part(eh,"void *find_catch_handler(","\n#endif  /* __i386__ */"),
    "#endif",
  ].join("\n\n"));
  const frame4=source("handler4.c");
  let body=part(frame4,"typedef struct\n{\n    BYTE header;","BOOL msvcrt_init_handler4(");
  const shared=/\b(cxx_catch_ctx|cxx_rethrow_filter|cxx_catch_cleanup|cxx_is_consolidate|check_noexcept|se_translator_ctx|se_translation_filter|get_se_translator)\b/g;
  body=body.replace(shared,name=>name+"4")
    .replace("return (int)(DWORD_PTR)FlsGetValue(fls_index) - 2;",
      "return msvcrt_get_thread_data()->handler4_try_level - 2;")
    .replace("FlsSetValue(fls_index, (void*)(DWORD_PTR)(trylevel + 2));",
      "msvcrt_get_thread_data()->handler4_try_level = trylevel + 2;")
    .replace("/* Hacky way to obtain se_translator */\n","")
    .replace("return __current_exception()[-2];","return msvcrt_get_thread_data()->se_translator;");
  writeFileSync(join(work,"wine-ucrt-frame4.inc"),body);

  const cpp=source("cpp.c");
  writeFileSync(join(work,"wine-ucrt-legacy-cxx.inc"),[
    part(types,"#ifndef _WIN64\n#undef RTTI_USE_RVA","#ifndef CXX_USE_RVA\n"),
    part(types,"/* exception object */","#ifndef CXX_USE_RVA\n"),
    "extern const vtable_ptr type_info_vtable;",
    types.slice(indexOf(types,"#define CREATE_TYPE_INFO_VTABLE")),
    part(abi,"#define CREATE_EXCEPTION_OBJECT","#endif /* __MSVCRT_CPPEXCEPT_H */")
      .replace("        memcpy(this->name, str, len);", "        if (this->name) memcpy(this->name, str, len);")
      .replace("        this->do_free = TRUE;", "        this->do_free = this->name != NULL;"),
    'CREATE_TYPE_INFO_VTABLE\n#define EXCEPTION_MANGLED_NAME ".?AVexception@@"\nCREATE_EXCEPTION_OBJECT(exception)',
    fn(cpp,"exception * __thiscall exception_ctor("),
    fn(cpp,"exception * __thiscall exception_ctor_noalloc("),
    fn(cpp,"exception * __thiscall exception_default_ctor("),
    fn(cpp,"void __thiscall type_info_dtor("),
  ].join("\n\n"));
}
