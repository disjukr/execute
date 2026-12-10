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
}
