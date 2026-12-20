import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf } from "../../build-tools.js";

export function writeUcrtStartup(wine, work, wineFunction) {
  const data = join(wine, "dlls/msvcrt/data.c");
  const environ = join(wine, "dlls/msvcrt/environ.c");
  const kernel = join(wine, "dlls/kernelbase/process.c");
  const thread = join(wine, "dlls/msvcrt/thread.c");
  const errno = join(wine, "dlls/msvcrt/errno.c");
  const exit = join(wine, "dlls/msvcrt/exit.c");
  const except = join(wine, "dlls/msvcrt/except.c");
  const exceptionAbi = join(wine, "dlls/msvcrt/cppexcept.h");
  const header = readFileSync(exceptionAbi,"utf8");
  const destructor = indexOf(header,"static inline void call_dtor(");
  const body = readFileSync(except,"utf8");
  const amd64Handler = indexOf(body,"EXCEPTION_DISPOSITION WINAPI __C_specific_handler(",
    indexOf(body,"#ifdef __x86_64__\n\nEXCEPTION_DISPOSITION WINAPI __C_specific_handler"));
  writeFileSync(join(work,"wine-ucrt-handler.inc"), [
    wineFunction(join(wine,"dlls/msvcrt/cxx.h"),"cxx_rva"),
    wineFunction(exceptionAbi,"is_cxx_exception"), header.slice(destructor,indexOf(header,"\n}",destructor)+2),
    wineFunction(except,"__DestructExceptionObject"),
    body.slice(amd64Handler,indexOf(body,"\n}",amd64Handler)+2),
  ].join("\n\n"));
  writeFileSync(join(work, "wine-ucrt-throw.inc"), [
    wineFunction(join(wine, "dlls/msvcrt/cxx.h"), "cxx_rva_base"),
    wineFunction(join(wine, "dlls/msvcrt/cpp.c"), "_CxxThrowException"),
  ].join("\n\n"));
  writeFileSync(join(work, "wine-ucrt-purecall.inc"),
    ["_set_purecall_handler", "_get_purecall_handler", "_purecall"].map(name => wineFunction(exit, name)).join("\n\n"));
  // Guest PE modules stay mapped until process exit. Wine's pre-140
  // trampoline therefore supplies the same module-lifetime guarantee.
  const threadFuncs = ["_endthreadex", "_beginthreadex_trampoline", "_beginthreadex"];
  writeFileSync(join(work, "wine-ucrt-thread.inc"), [
    ...["__doserrno", "msvcrt_set_errno"].map(name => wineFunction(errno, name)),
    ...threadFuncs.map(name => wineFunction(thread, name)
      .replace(/#if _MSVCR_VER >= 140\n[\s\S]*?#endif\n/g, ""))
  ].join("\n\n"));
  const dirs=join(wine,"dlls/msvcrt/dir.c");
  const files=join(wine,"dlls/msvcrt/file.c");
  const fileText=readFileSync(files,"utf8").replaceAll("\r\n","\n");
  const statStart=indexOf(fileText,"int CDECL _wstat64(");
  const open=wineFunction(files,"_wsopen_dispatch");
  const setup=open.slice(0,indexOf(open,"  if (!(oflags & _O_BINARY)"))
    .replace("DWORD sharing, type;", "DWORD sharing;").replace("  int wxflag;\n","")
    .replace("  wxflag = split_oflags(oflags);",
      "  if (!MSVCRT_CHECK_PMT((oflags & (_O_WRONLY|_O_RDWR))!=(_O_WRONLY|_O_RDWR))) return EINVAL;\n"+
      "  if (oflags&(_O_WTEXT|_O_U16TEXT|_O_U8TEXT)) return *_errno()=ENOSYS;")
    .replace("      return EINVAL;\n  }\n\n  if (!(pmode & ~MSVCRT_umask & _S_IWRITE))",
      "      return *_errno()=EINVAL;\n  }\n\n  if ((oflags&_O_CREAT) && !(pmode & ~MSVCRT_umask & _S_IWRITE))");
  const create=indexOf(open,"  hand = CreateFileW(path, access, sharing,");
  writeFileSync(join(work,"wine-ucrt-open.inc"),[
    "static int MSVCRT_umask;",
    wineFunction(files,"_umask"),
    setup + open.slice(create,indexOf(open,"\n  }",create)+4) + "\n"+
      "  if (!(oflags&(_O_BINARY|_O_TEXT)) && MSVCRT__fmode!=_O_BINARY) oflags|=_O_TEXT;\n"+
      "  *fd=_open_osfhandle((intptr_t)hand,oflags);\n"+
      "  if (*fd>=0) return 0;\n"+
      "  CloseHandle(hand);\n"+
      "  return *_errno();\n}",
    ...["_wsopen_s","_wsopen","_sopen_dispatch","_sopen_s","_sopen","_open","_wopen","_creat","_wcreat"].map(name =>
      wineFunction(files,name)),
  ].join("\n\n"));
  const statVariants=["32","32i64","64i32"];
  writeFileSync(join(work,"wine-ucrt-stat.inc"),[
    ...fileText.split("\n").filter(line =>
      /^#define (ALL_S_|TOUL)|^static const ULONGLONG WC(?:EXE|BAT|CMD|COM)/.test(line)),
    ...statVariants.map(suffix => wineFunction(files,"msvcrt_stat64_to_stat"+suffix)),
    // Preserve 64-bit timestamps and the UCRT creation time, including
    // before 1970 and after the ULONG range used by the older CRT.
    fileText.slice(statStart,indexOf(fileText,"\n}",statStart)+2).replace("  DWORD dw;\n", "")
      .replace("  plen = wcslen(path);",
        "  if (!MSVCRT_CHECK_PMT(path && buf)) return -1;\n  plen = wcslen(path);")
      .replace(/  RtlTimeToSecondsSince1970\(\(LARGE_INTEGER \*\)&hfi\.ftLastAccessTime,[\s\S]*?buf->st_mtime = buf->st_ctime = dw;/,
        "  buf->st_atime = crt_stat_time(hfi.ftLastAccessTime);\n"+
        "  buf->st_mtime = crt_stat_time(hfi.ftLastWriteTime);\n"+
        "  buf->st_ctime = crt_stat_time(hfi.ftCreationTime);"),
    wineFunction(files,"_stat64"),
    ...statVariants.flatMap(suffix => ["_stat","_wstat","_fstat"].map(prefix =>
      wineFunction(files,prefix+suffix).replace("    int ret;", "    int ret;\n    if (!MSVCRT_CHECK_PMT(buf!=NULL)) return -1;"))),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-ucrt-path.inc"),[
    wineFunction(dirs,"_wchdir"),
    wineFunction(dirs,"_wgetcwd").replace("if (dir_len < 1)","if (dir_len < 1 || dir_len >= MAX_PATH)"),
    wineFunction(files,"_wunlink"),wineFunction(files,"_wremove"),
    wineFunction(files,"_wrename"),wineFunction(dirs,"_wrmdir"),
    wineFunction(dirs,"_wsplitpath_s"),
    wineFunction(dirs,"_wmakepath_s"),
    wineFunction(dirs,"_wfullpath").replace("      size = MAX_PATH;",
      "      if (!buffer) { *_errno() = ENOMEM; return NULL; }\n      size = MAX_PATH;")
      .replace("GetFullPathNameW(relPath,size,","GetFullPathNameW(relPath,min(size,MAXDWORD),"),
    ...["get_aw_cp","convert_acp_utf8_to_wcs","convert_wcs_to_acp_utf8","wstrdupa_utf8","astrdupw_utf8"].map(name =>
      // Precomposed output is the Win32 default and the guest conversion mode.
      wineFunction(join(wine,"dlls/msvcrt/msvcrt.h"),name).replace("MB_PRECOMPOSED","0")),
    "#define MSVCRT_R_OK 4\n#define MSVCRT_W_OK 2",
    ...["_waccess","_access","_waccess_s","_access_s","_unlink","remove","_mktemp_s","_wmktemp_s"].map(name=>
      wineFunction(files,name)),
    ...["_wmkdir","_mkdir","_chdir","_rmdir","_getcwd"].map(name=>wineFunction(dirs,name)),
    wineFunction(dirs,"_fullpath").replace("convert_wcs_to_acp_utf8(abs_pathW, abs_path, size);",
      "convert_wcs_to_acp_utf8(abs_pathW, abs_path, len);"),
    // The compact UCRT locale is single-byte. Keep the Wine path scan's
    // SBCS branch and never apply a host DBCS interpretation to guest bytes.
    wineFunction(dirs,"_splitpath_s").replace(
      "        if (_ismbblead((unsigned char)*p))\n        {\n            p++;\n            continue;\n        }\n",""),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-ucrt-getenv.inc"),[
    wineFunction(environ,"env_get_index").replace("!strnicmp(", "!_strnicmp("),
    wineFunction(environ,"getenv_helper"),
    wineFunction(environ,"getenv").replace("ret = getenv_helper(name);",
      "ret = env_init(FALSE, FALSE) ? NULL : getenv_helper(name);"),
    wineFunction(environ,"getenv_s").replace("e = getenv_helper(varname);",
      "e = env_init(FALSE, FALSE) ? NULL : getenv_helper(varname);"),
    wineFunction(environ,"_dupenv_s"),
    wineFunction(environ,"wenv_get_index").replace("!wcsnicmp(", "!_wcsnicmp("),
    ...["wgetenv_helper","_wgetenv","_wdupenv_s","_wgetenv_s"].map(name => wineFunction(environ,name)),
    wineFunction(data,"msvcrt_wstrdupa").replace("MB_PRECOMPOSED","0"),
    ...["__p__environ","__p__wenviron"].map(name=>wineFunction(data,name)),
    ...["env_set","putenv_helper","msvcrt_astrdupw","wputenv_helper","_putenv","_wputenv","_putenv_s","_wputenv_s"]
      .map(name=>wineFunction(environ,name).replace(/\b(wcsdup|strdup)\(/g,"_$1(")
        .replace("    *weq = 0;", "    if (!weq || !eq || weq==*wenv) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }\n    *weq = 0;")),
  ].join("\n\n"));
  let environment=wineFunction(environ,"env_init")
    .replace("        char *ptr;", "        char *ptr;\n        if (!environ_strings) return -1;")
    .replace("        wchar_t *wptr;", "        wchar_t *wptr;\n        if (!wenviron_strings) return -1;")
    .replace(/\b(wcsdup|strdup)\(/g,"_$1(");
  // Preserve the initial environment if we cannot duplicate every entry.
  for (const [type,prefix,dup] of [["char","","_strdup"],["wchar_t","w","_wcsdup"]]) {
    const current="MSVCRT__"+prefix+"environ",initial="MSVCRT___"+prefix+"initenv";
    const start=indexOf(environment,"        "+current+" = malloc((i + 1)");
    const end=indexOf(environment,"\n    }",start);
    environment=environment.slice(0,start)+
      `        ${type} **copy = malloc((i + 1) * sizeof(*copy));
        if (!copy) return -1;
        for (i = 0; ${initial}[i]; i++)
            if (!(copy[i] = ${dup}(${initial}[i])))
            {
                while (i) free(copy[--i]);
                free(copy);
                return -1;
            }
        copy[i] = NULL;
        ${current} = copy;`+environment.slice(end);
  }
  writeFileSync(join(work, "wine-ucrt-env-length.inc"), wineFunction(kernel, "get_env_length"));
  writeFileSync(join(work, "wine-ucrt-env.inc"),environment);
  const funcs = ["build_argv", "cmdline_to_argv", "__p___argc", "__p___argv", "__p___wargv",
    "_get_initial_narrow_environment", "_get_initial_wide_environment",
    "_get_narrow_winmain_command_line", "_get_wide_winmain_command_line"];
  writeFileSync(join(work, "wine-ucrt-startup.inc"), funcs.map(name => {
    const fn = wineFunction(data, name);
    if (name === "build_argv" || name === "cmdline_to_argv") {
      const line = indexOf(fn, "    argv = HeapAlloc(");
      const end = indexOf(fn, "\n", line) + 1;
      return fn.slice(0, end) + "    if (!argv) return NULL;\n" + fn.slice(end);
    }
    if (name.endsWith("_winmain_command_line")) {
      const wide = name.includes("_wide_");
      const variant = wide ? "wide" : "narrow", type = wide ? "wchar_t" : "char";
      const assignment = "  s = GetCommandLine" + (wide ? "W" : "A") + "();\n";
      const pos = indexOf(fn, assignment) + assignment.length;
      return (fn.slice(0, pos) + "  if (!s) return NULL;\n" + fn.slice(pos))
        .replace("  static " + type + " *" + variant + "_command_line;\n", "")
        .replace("  if (" + variant + "_command_line)\n      return " + variant + "_command_line;\n\n", "")
        .replace("return " + variant + "_command_line = s;", "return s;");
    }
    return fn;
  }).join("\n\n"));
}
