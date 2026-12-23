import {prepareWininet} from "./wininet-build.js";
import {writeMediaFoundation} from "./mfplat-build.js";
import { readFileSync, readdirSync, writeFileSync } from "node:fs";
import { writeUcrtLocale } from "./ucrtbase-locale-build.js";
import { prepareNetapi } from "./netapi32-build.js";
import { writeUcrtPrintf } from "./ucrtbase-printf-build.js";
import { writeUcrtScanf } from "./ucrtbase-scanf-build.js";
import { writeUcrtStartup } from "./ucrtbase-startup-build.js";
import { writeFrameHandler } from "./ucrtbase-frame-build.js";
import { writeKernelbaseLocale } from "./kernelbase-locale-build.js";
import { buildBcrypt } from "./bcrypt-build.js";
import { writeWaveOutput } from "./wave-build.js";
import { buildCryptsp } from "./cryptsp-build.js";
import {buildKernelbaseSoftwareRaise} from "../ntdll/software-raise-build.js";
import {buildUser32Case} from "./user32-case-build.js";
import {writeUIFonts} from "./gdi-ui-fonts-build.js";
import { writeWindowsTheme } from "./windows-theme-build.js";
import { buildOleaut32 } from "./oleaut32-build.js";
import { prepareOleacc } from "./oleacc-build.js";
import { buildUiautomationcore } from "./uiautomationcore-build.js";
import { buildSechost } from "./sechost-build.js";
import {buildWinsock} from "./winsock-build.js";
import { buildVersion } from "./version-build.js";
import { buildFullDwrite } from "./dwrite/build.js";
import { buildDwrite } from "./dwrite-build.js";
import { buildUrlmon } from "./urlmon-build.js";
import { guestDeleteTree } from "./registry-build.js";
import { writeMsctf } from "./msctf-build.js";
import { writeLanguageProfiles } from "./elscore-build.js";
import { buildPngReader } from "./png-read-build.js";
import { prepareWicStream } from "./windowscodecs-build.js";
import { prepareGdiplusBitmap } from "./gdiplus-bitmap-build.js";
import { prepareImeWindows } from "./imm32-build.js";
import { prepareEnhancedMetafiles } from "./gdi-emf-build.js";
import { buildWinspool } from "../print/build-runtime.js";
import { join } from "node:path";
import { pinnedDocumentHeader,pinnedStockFolderHeader } from "../shell-image-lists/pinned-resource.mjs";
import { prepareDirectInput } from "./dinput8-build.js";
import { buildHid } from "./hid-build.js";
import { ctypeArrays, extractWineCtype } from "./ctype-build.js";
import { readText, runCommand, indexOf, readWords } from "../../build-tools.js";
// Build the AMD64 GUI DLLs from Wine 11.23 source and the browser display port.

const here = import.meta.dirname;
function wineFunction(source, name) {
  const text = readText(source);
  const start = new RegExp("^[A-Za-z_][\\w *]+\\b" + name + "[ \\t]*\\(", "m").exec(text);
  if (!start) {
    throw new Error(`Missing Wine function ${name} in ${source}`);
  }
  const line = text.slice(start.index, text.indexOf("\n", start.index));
  if (/\{[^{}]*\}\s*$/.test(line)) return line;
  const end = indexOf(text, "\n}", start.index + start[0].length) + 2;
  return text.slice(start.index, end);
}
export function buildGui(zig, wine, work, out, {scaledDibFixture=false,shellAssociationsOnly=false,storageRecent=false,shellImageLists=false,shellIconAppend=false,shellRecentIcon=false,shellIconStates=false,shellIconAsync=false,shellRecentStates=false,shellStockFolderCache=false,user32NotifyFixture=false,wineGdiWindowFixture=false,visibleChildWindowsFixture=false,compactGdiAlphaFixture=false,gdiDisplayMetricsFixture=false,printerMetricsFixture=false,upDownUser32Fixture=false,ownerModalUser32Fixture=false,editUser32Fixture=false, childPositionFixture=false,modelessDialogFixture=false}={}) {
  function runZig(...args) {
    runCommand([zig, ...args], work);
  }
  function library(name, sources, imports, assetName = name, extra = null) {
    const parts = [];
    for (const [path, names] of sources) {
      parts.push(
        ...names
          .trim()
          .split(/\s+/)
          .map((n) => {
            const source = wineFunction(join(wine, "dlls", path), n);
            if (name==="gdi32" && n==="get_dc_ptr") return source
              .replace("dc->thread = GetCurrentThreadId();", "dc->thread = GetCurrentThreadId();\n        refresh_window_dc( dc );");
            if (name==="crypt32" && n==="CryptHashCertificate2") return source
              .replace("    if ((status = BCryptOpenAlgorithmProvider",
                "    if (!pwszCNGHashAlgid || !pcbComputedHash || (!pbEncoded && cbEncoded) || pvReserved || dwFlags)\n" +
                "    { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }\n" +
                "    if ((status = BCryptOpenAlgorithmProvider")
              .replace("        status = ERROR_MORE_DATA;", "        *pcbComputedHash = hash_len;\n        status = ERROR_MORE_DATA;");
            if (name==="imm32" && n==="ImmLockIMC") return source.replace("    imc_select_ime( imc );", "");
            if (name==="imm32" && n==="ImmGetCompositionStringT") return source
              // The guest stores Unicode strings even when the caller uses ANSI.
              .replace("    struct ime *ime;", "")
              .replace(/    if \(!\(ime = imc_select_ime\( data \)\)\)[\s\S]*?src_unicode = ime_is_unicode\( ime \);/, "    src_unicode = TRUE;")
              .replace("    if (!data)", "    if (dwBufLen > INT_MAX || (dwBufLen && !lpBuf)) return IMM_ERROR_GENERAL;\n    if (!data)")
              // ANSI clause offsets are relative to the corresponding reading string.
              .replace(/(dw(Comp|Result)ReadClauseLen,\s*compdata \+ compstr->dw)\2StrOffset/g, "$1$2ReadStrOffset")
              .replace("compdata = ImmLockIMCC(", "compdata = (LPBYTE)lock_composition(")
              .replace("    compstr = (LPCOMPOSITIONSTRING)compdata;", "    if (!compdata) return IMM_ERROR_GENERAL;\n    compstr = (LPCOMPOSITIONSTRING)compdata;");
            if (name==="secur32" && n==="GetUserNameExW") return source
              .replace("    switch (NameFormat)", "    if (!nSize) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }\n    switch (NameFormat)")
              .replace("if (lstrlenW(samname) < *nSize)", "if (lpNameBuffer && (ULONG)lstrlenW(samname) < *nSize)")
              .replace("lstrcpyW(lpNameBuffer, samname);","copy_account(lpNameBuffer, samname);");
            if (name==="shlwapi" && n==="PathRemoveFileSpecA") return source
              .replace("if (root_end[1] != '?')","if (*root_end && root_end[1] != '?')")
              .replace("ptr = StrRChrA(root_end, NULL, '\\\\');","ptr = path_last_separator(root_end);")
              .replace("if (ptr[-1] == '\\\\') --ptr;","");
            if (name==="shlwapi" && n==="PathStripPathA") return source
              .replace("strlen(filename)","lstrlenA(filename)");
            if (name !== "ucrtbase") return source;
            // Wine normally flushes on detach. The compact CRT owns its
            // streams until the guest completes _cexit, including atexit.
            if (n==="_cexit") return source.replace("  call_atexit();","  call_atexit();\n  fflush(NULL);");
            if (path==="msvcrt/wcs.c" && n==="wcsnlen")
              return source.replace("{","{\n    if (maxlen>=128) { unsigned r=bulk_memory(BULK_FIND_WORD,s,0,maxlen); if (r) return r-1; }");
            if (path!=="ntdll/string.c") return source;
            // Keep short calls in the guest. Wine memcpy also supports overlap.
            const move = "if (n<=32) return copy_small(dst,src,n);\n    " +
              "if (n>=256 && bulk_memory(BULK_MOVE,dst,(uintptr_t)src,n)) return dst;";
            const fast = {
              memchr: "if (n>=256) { unsigned r=bulk_memory(BULK_FIND_BYTE,ptr,(unsigned char)c,n); if (r) return r>n ? NULL : (char *)ptr+(r-1); }",
              strnlen: "if (len>=256) { unsigned r=bulk_memory(BULK_FIND_BYTE,str,0,len); if (r) return r-1; }",
              memcpy: move,
              memmove: move,
              memset: "if (n>=512 && bulk_memory(BULK_SET,dst,(unsigned char)c,n)) return dst;",
              memcmp: "if (n>=256) { int r=bulk_memory(BULK_COMPARE,ptr1,(uintptr_t)ptr2,n); if (r) return r-2; }",
            }[n];
            return fast ? source.replace("{", "{\n    "+fast) : source;
          }),
      );
    }
    writeFileSync(
      join(work, ["user32","imm32","gdiplus","shcore","crypt32"].includes(name) ? `wine-${name}.inc` : "wine-functions.inc"),
      parts.join("\n\n"),
    );
    const fileName=extra ? assetName : name;
    const def=extra ? join(work,fileName+".def") : join(here,name+".def");
    if (extra)
      writeFileSync(def,readText(join(here,name+".def"))+"\n"+extra.exportLine+"\n");
    runZig(
      "cc",
      "-target",
      "x86_64-windows-gnu",
      "-O2",
      "-ffreestanding",
      "-fno-builtin",
      "-fno-stack-protector",
      "-iquote",
      ".",
      // Wine's inlined memset writes overlapping integer words into STATSTG.
      // Keep subsequent field stores after the full clear at every alignment.
      ...(name === "shcore" ? ["-fno-strict-aliasing"] : []),
      // Keep leaf functions off the guest stack. Win64 unwind data
      // describes the remaining non-leaf frames without a fixed RBP.
      ...(name === "ucrtbase" ? ["-fomit-frame-pointer", "-funwind-tables"] : []),
      ...(["rpcrt4", "crypt32"].includes(name) ? ["-fms-extensions", "-fexceptions"] : []),
      ...(["gdi32","gdiplus","imm32","pdh"].includes(name) ? ["-idirafter", join(wine, "include")] : []),
      ...(extra?.defines ?? []),
      "-c",
      join(here, name + ".c"),
      "-o",
      fileName + ".obj",
    );
    runZig(
      "lld-link",
      "/machine:x64",
      "/dll",
      ["gdiplus", "cfgmgr32", "ucrtbase", "imm32", "msctf", "xinput9_1_0", "avrt"].includes(name) ? "/entry:DllMain" : "/noentry",
      "/nodefaultlib",
      "/dynamicbase",
      "/out:" + fileName + ".dll",
      "/implib:" + fileName + ".lib",
      "/def:" + def,
      fileName + ".obj",
      ...imports,
    );
    writeFileSync(join(out, assetName + ".dll"), readFileSync(join(work, fileName + ".dll")));
  }
  writeFileSync(join(work,"wine-shell-folder-path.inc"),
    wineFunction(join(wine,"dlls/shell32/shellpath.c"),"SHGetFolderPathEx")
      .replaceAll("CoTaskMemFree(", "shell_item_task_free(")
      .replaceAll("lstrcpyW(", "shell_strcpy(").replaceAll("lstrlenW(", "shell_strlen("));
  // Keep Shell32 usable in console processes that have not loaded User32.
  const iconImports=`    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) user = LoadLibraryW(L"user32.dll");
    if (!user) return 0;
    int (WINAPI *metrics)(int) = (void *)GetProcAddress(user, "GetSystemMetrics");
    UINT (WINAPI *extract)(LPCWSTR,int,int,int,HICON *,UINT *,UINT,UINT) =
            (void *)GetProcAddress(user, "PrivateExtractIconsW");
    if (!metrics || !extract) return 0;
`;
  writeFileSync(join(work,"wine-extract-icon.inc"),[
    wineFunction(join(wine,"dlls/shell32/shell32_main.c"),"ExtractIconW")
      .replace("    UINT cx =", iconImports+"    UINT cx =")
      .replaceAll("GetSystemMetrics(", "metrics(").replaceAll("PrivateExtractIconsW(", "extract("),
    wineFunction(join(wine,"dlls/shell32/iconcache.c"),"ExtractAssociatedIconW")
      .replace("    HICON hIcon = NULL;", "    HICON hIcon = NULL;\n    if (!lpIconPath) return NULL;")
      .replace("if( hIcon == (HICON)1 )", "if( *lpIconPath )")
      .replace("FindExecutableW(", "shell_find_associated_program(")
      .replace("lstrcpyW(", "shell_strcpy(").replace("LoadIconW(", "shell_load_fallback_icon("),
    wineFunction(join(wine,"dlls/shell32/iconcache.c"),"ExtractAssociatedIconA")
      .replace("    INT len =", "    if (!lpIconPath) return NULL;\n    INT len =")
      .replace("    WCHAR *lpIconPathW =", "    if (!len || len > MAX_PATH) return NULL;\n    WCHAR *lpIconPathW =")
      .replace("malloc(", "HeapAlloc(GetProcessHeap(),0,").replace("free(", "HeapFree(GetProcessHeap(),0,"),
    wineFunction(join(wine,"dlls/user32/exticon.c"),"PrivateExtractIconExW")
      .replace("PrivateExtractIconExW","ExtractIconExW")
      .replace(/\{\s+DWORD cyicon/, "{\n"+iconImports+"    DWORD cyicon")
      .replace("HICON hIcon[2];","HICON hIcon[2]={0};")
      .replaceAll("GetSystemMetrics(", "metrics("),
    wineFunction(join(wine,"dlls/shell32/iconcache.c"),"ExtractIconExA")
      .replace("malloc(", "HeapAlloc(GetProcessHeap(),0,").replace("free(", "HeapFree(GetProcessHeap(),0,"),
  ].join("\n"));
  const associationsPath=join(wine,"dlls/shell32/assoc.c");
  const associations=readText(associationsPath);
  const startRegistration=indexOf(associations,"typedef struct\n{\n  IApplicationAssociationRegistration ");
  const endRegistration=indexOf(associations,"\n};",indexOf(associations,"static const IApplicationAssociationRegistrationVtbl"))+3;
  writeFileSync(join(work,"wine-association-registration.inc"),[
    associations.slice(startRegistration,indexOf(associations,"} IApplicationAssociationRegistrationImpl;")+
      "} IApplicationAssociationRegistrationImpl;".length),
    associations.slice(indexOf(associations,"static inline IApplicationAssociationRegistrationImpl *impl_from_"),endRegistration)
      .replaceAll("IsEqualGUID(", "shell_is_equal_id(")
      .replace("&IID_IUnknown", "&shell_iunknown")
      .replace("&IID_IApplicationAssociationRegistration", "&shell_association_registration")
      .replaceAll("CoTaskMemAlloc(", "SHAlloc(").replaceAll("CoTaskMemFree(", "SHFree(")
      .replace("if(!association)", "if(!query || !association)")
      .replace(/if\(type == AT_URLPROTOCOL\)\s+swprintf[^;]+;\s+else if\(type == AT_MIMETYPE\)\s+swprintf[^;]+;\s+else/,
               "if (!shell_association_path(path,type,query))"),
    wineFunction(associationsPath,"ApplicationAssociationRegistration_Constructor"),
    wineFunction(associationsPath,"SHCreateAssociationRegistration"),
  ].join("\n\n"));
  // Use Wine's queued shell operations, PIDLs and ordered progress callbacks.
  // The guest provider moves individual files on one volume. Keep directory
  // merging and UI outside the supported copy engine.
  const operations=readText(join(wine,"dlls/shell32/shlfileop.c"));
  const queue=operations.slice(indexOf(operations,"enum copy_engine_opcode"),
    indexOf(operations,"static HRESULT copy_engine_merge_dir("));
  const methods=operations.slice(indexOf(operations,"static inline struct file_operation *impl_from_IFileOperation"));
  writeFileSync(join(work,"wine-shell-queue.inc"),
    readText(join(wine,"include/wine/list.h"))+"\n"+queue
      .replaceAll("CoTaskMemFree(", "shell_item_task_free(")
      .replaceAll("wcsdup(", "shell_move_strdup("));
  writeFileSync(join(work,"wine-shell-operation.inc"),methods
    .replace("static const IFileOperationVtbl", "static IFileOperationVtbl")
    .replaceAll("IsEqualIID(", "shell_is_equal_id(")
    .replaceAll("&IID_IUnknown", "&shell_iunknown")
    .replaceAll("&IID_IFileOperation,", "&shell_ifileoperation,")
    .replace("if (!sink)\n        return E_INVALIDARG;", "if (!cookie) return E_POINTER;\n    if (!sink) return E_INVALIDARG;")
    .replace("op_sink->cookie = ++operation->next_cookie;", "*cookie = op_sink->cookie = ++operation->next_cookie;"));
  const shellSources=[["shcore/main.c","CommandLineToArgvW"],["shell32/shellole.c","DragAcceptFiles"]];
  const shellImports=["guest-gui.obj","kernel32.lib","ntdll.lib","advapi32.lib"];
  if (shellAssociationsOnly) {
    // Separate test output; preserve the same normal Shell32 source,
    // Wine fragments and peer imports, except the verified ordinal leaf.
    runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector",...(shellRecentIcon ? ["-DEXECUTE_SHELL_RECENT_ICON"] : []),
      "-c",join(here,"../shell-associations/shell-associations.c"),"-o","shell-associations.obj");
    const extraObjects=["shell-associations.obj"];
    if (shellImageLists || shellRecentIcon) {
      if (shellImageLists) writeFileSync(join(work,"wine-document-bytes.h"),pinnedDocumentHeader(wine));
      if (shellStockFolderCache) writeFileSync(join(work,"wine-stock-folder-bytes.h"),pinnedStockFolderHeader(wine));
      for (const name of shellImageLists ? ["icon32","owned-pair"] : ["icon32"]) {
        runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
          "-fno-stack-protector","-I",work,
          ...(shellIconAppend && name==="owned-pair" ? ["-DEXECUTE_SHELL_PE_ICON_APPEND"] : []),
          ...(shellStockFolderCache && name==="owned-pair" ? ["-DEXECUTE_SHELL_STOCK_FOLDER_CACHE"] : []),
          ...(shellIconAsync && name==="owned-pair" ? ["-DEXECUTE_SHELL_PE_ICON_ASYNC"] : []),
          "-c",join(here,"../shell-image-lists/"+name+".c"),"-o",name+".obj");
        extraObjects.push(name+".obj");
      }
    }
    if (shellIconAppend || shellRecentIcon) {
      runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-c",join(here,"../shell-pe-icon/extractor.c"),"-o","shell-pe-icon-extractor.obj");
      extraObjects.push("shell-pe-icon-extractor.obj");
    }
    if (shellIconStates) {
      runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-c",join(here,"../shell-pe-icon/states.c"),"-o","shell-pe-icon-states.obj");
      extraObjects.push("shell-pe-icon-states.obj");
    }
    return library("shell32",shellSources,[...shellImports,...extraObjects],"shell32",
      {exportLine:"AssocGetPropListForExt @778 NONAME\nSHAddDefaultPropertiesByExt @317"+
        (storageRecent ? "\nStorageRecordRecent @903 NONAME" : "")+
        (shellImageLists ? "\nShell_GetImageLists @71\nExecuteTestRetireShellImageLists @2085" : "")+
        (shellIconAppend ? "\nExecuteTestAppendPeImageListIcon @2088" : "")+
        (shellIconStates ? "\nExecuteTestCreateShellVisualStates @2090" : "")+
        (shellIconAsync ? "\nExecuteTestQueueIconCompletion @2091\nExecuteTestPumpIconCompletion @2092" : "")+
        (shellRecentStates ? "\nExecuteTestDesignateRecentVisualStates @2093" : "")+
        (shellStockFolderCache ? "\nExecuteTestGetPinnedStockFolderIndex @2094" : ""),
       defines:[...(storageRecent ? ["-DEXECUTE_STORAGE_RECENT_DIAGNOSTIC"] : []),
                ...(shellRecentIcon ? ["-DEXECUTE_SHELL_RECENT_ICON"] : []),
                ...(shellRecentStates ? ["-DEXECUTE_SHELL_RECENT_STATES"] : [])]});
  }
  // Private Wine layouts must match the code that allocates and indexes the tables.
  function section(path, first, last) {
    const text = readText(join(wine, path));
    const start = indexOf(text, first);
    return text.slice(start, indexOf(text, last, start) + last.length);
  }
  const ntgdi = "include/ntgdi.h";
  const privateServices = "dlls/win32u/ntgdi_private.h";
  const driver = "include/wine/gdi_driver.h";
  const types = [
    section(ntgdi, "typedef struct _GDI_HANDLE_ENTRY", "*PGDI_SHARED_MEMORY;"),
    section(ntgdi, "typedef struct DC_ATTR", "} DC_ATTR;"),
    section(driver, "typedef struct gdi_physdev", "} *PHYSDEV;"),
    section(driver, "struct gdi_image_bits\n", "\n};"),
    section(driver, "struct brush_pattern\n", "\n};"),
    section("include/wine/server_protocol.h", "struct ratio\n", "\n};"),
    section(privateServices, "struct gdi_obj_funcs\n", "} DC;"),
    section("dlls/win32u/brush.c", "typedef struct\n", "} BRUSHOBJ;"),
  ];
  writeFileSync(join(work, "wine-gdi-types.h"), types.join("\n"));
  // Use the pinned region algorithms as a unit; only the HWND/DPI server
  // integration is omitted. Keep Wine's license header on the generated file.
  const region = readText(join(wine, "dlls/win32u/region.c"));
  const regionCode = indexOf(region, "static BOOL REGION_DeleteObject");
  const windowMirror = indexOf(region, "\nBOOL mirror_window_region(");
  const windowMirrorEnd = indexOf(region, "\n}", windowMirror) + 2;
  writeFileSync(join(work, "wine-region.inc"), [
    region.slice(0, indexOf(region, "#if 0")),
    section(privateServices, "#define RGN_DEFAULT_RECTS", "} WINEREGION;"),
    wineFunction(join(wine, privateServices), "region_find_pt"),
    wineFunction(join(wine, privateServices), "order_rect"),
    region.slice(regionCode, windowMirror),
    region.slice(windowMirrorEnd),
  ].join("\n"));
  const clip = join(wine, "dlls/win32u/clipping.c");
  writeFileSync(join(work, "wine-clipping.inc"), [
    readText(clip).slice(0, indexOf(readText(clip), "#if 0")),
    wineFunction(join(wine, "dlls/win32u/win32u_private.h"), "intersect_rect"),
    wineFunction(join(wine, "dlls/win32u/mapping.c"), "muldiv"),
    ...("get_dc_device_rect get_clip_rect create_default_clip_region NtGdiExtSelectClipRgn " +
      "NtGdiOffsetClipRgn NtGdiExcludeClipRect NtGdiIntersectClipRect NtGdiPtVisible NtGdiGetAppClipBox")
      .split(" ").map(name => wineFunction(clip, name)),
  ].join("\n"));
  // Extract only Wine's lexical Windows DOS classifier and collapse logic.
  const dosPath = join(wine, "dlls/ntdll/path.c");
  const dosSource = readText(dosPath);
  writeFileSync(join(work, "wine-dos-full-path.inc"), [
    dosSource.slice(0, indexOf(dosSource, "#include")),
    wineFunction(dosPath, "RtlDetermineDosPathNameType_U").replace(
      "RTL_PATH_TYPE WINAPI RtlDetermineDosPathNameType_U", "static enum full_path_type full_path_dos_type"),
    wineFunction(dosPath, "collapse_path").replace("collapse_path", "full_path_collapse")
      .replaceAll("wcslen", "full_path_length").replaceAll("memmove", "full_path_move")
      .replace("max( 1, mark )", "(mark ? mark : 1)"),
  ].join("\n\n"));
  const pathcch = join(wine, "dlls/kernelbase/path.c");
  const pathcchSource = readText(pathcch);
  function adaptPathCch(name, from, to) {
    const source = wineFunction(pathcch, name);
    indexOf(source, from);
    return source.replace(from, to);
  }
  writeFileSync(join(work, "wine-pathcch.inc"), [
    pathcchSource.slice(0, indexOf(pathcchSource, "#include")),
    // Exact Wine dependency, private to this lexical slice.
    wineFunction(join(wine, "dlls/kernelbase/string.c"), "StrRChrW").replace(/^WCHAR /, "static WCHAR "),
    ...("is_drive_spec is_prefixed_unc is_prefixed_disk is_prefixed_volume get_next_segment get_root_end " +
      "PathAllocCanonicalize PathAllocCombine PathCchAddBackslashEx " +
      "PathCchCanonicalize PathCchCanonicalizeEx PathCchCombine PathCchCombineEx " +
      "PathCchIsRoot PathCchRemoveFileSpec PathCchSkipRoot PathCchStripPrefix PathCchStripToRoot PathIsUNCEx")
      .split(" ").map(name => wineFunction(pathcch, name)),
    wineFunction(pathcch, "PathCchFindExtension").replace(/^HRESULT /, "static HRESULT "),
    wineFunction(pathcch, "PathCchAddExtension"),
    wineFunction(pathcch, "PathCchRemoveExtension"),
    wineFunction(pathcch, "PathCchRenameExtension"),
    wineFunction(pathcch, "PathIsUNCW"),
    wineFunction(pathcch, "PathIsUNCServerW"),
    wineFunction(join(wine, "dlls/kernelbase/string.c"), "StrChrW").replace(/^WCHAR /, "static WCHAR "),
    wineFunction(pathcch, "PathFindFileNameW"),
    wineFunction(pathcch, "PathFindExtensionW"),
    wineFunction(pathcch, "PathFindNextComponentW"),
    wineFunction(pathcch, "PathRemoveFileSpecW"),
    wineFunction(pathcch, "PathGetDriveNumberW"),
    wineFunction(pathcch, "PathIsFileSpecW"),
    wineFunction(pathcch, "PathIsRelativeW"),
    wineFunction(pathcch, "PathIsUNCServerShareW").replace(/^BOOL /, "static BOOL "),
    wineFunction(pathcch, "PathStripToRootW"),
    wineFunction(pathcch, "PathAddBackslashW"),
    wineFunction(pathcch, "PathCanonicalizeW").replace(/^BOOL /, "static BOOL "),
    // Wine's backslash helper may append to a 259-character directory before
    // the combined-length check. Reserve that temporary NUL before rejecting it.
    adaptPathCch("PathCombineW", "WCHAR tmp[MAX_PATH];", "WCHAR tmp[MAX_PATH + 1];")
      .replaceAll("ARRAY_SIZE(tmp)", "MAX_PATH")
      .replace("lstrlenW(tmp) + lstrlenW(file) >= MAX_PATH", "lstrlenW(file) >= MAX_PATH - lstrlenW(tmp)"),
    wineFunction(pathcch, "PathAppendW"),
    wineFunction(pathcch, "PathCommonPrefixW"),
    pathcchSource.slice(indexOf(pathcchSource,"#define PATH_CHAR_CLASS_LETTER"),
                        indexOf(pathcchSource,"BOOL WINAPI PathIsValidCharA(")),
    ...["PathIsValidCharW","PathIsValidCharA","PathIsRootW","PathGetArgsW","PathSkipRootW",
        "PathRemoveBackslashW","PathIsSameRootW","PathQuoteSpacesW","PathUnquoteSpacesW",
        "PathRemoveBlanksW"].map(name=>wineFunction(pathcch,name)),
    wineFunction(pathcch, "PathIsPrefixW"),
    wineFunction(pathcch, "PathStripPathW"),
    // Append commits only the result string, not unused bytes of the heap buffer.
    adaptPathCch("PathCchAppendEx", "memcpy(path1, result, size * sizeof(WCHAR))", "path_copy(path1, result)"),
    // Don't probe the element just outside the claimed capacity if there's no NUL.
    adaptPathCch("PathCchRemoveBackslashEx", " && !path[path_length]", ""),
  ].join("\n\n"));
  const heapMemory = join(wine, "dlls/kernelbase/memory.c");
  const heapMemorySource = readText(heapMemory);
  const heapEntry = indexOf(heapMemorySource, "struct rtl_heap_entry\n");
  const heapEntryEnd = indexOf(heapMemorySource, "#define RTL_HEAP_ENTRY_LFH", heapEntry);
  const heapWalk = wineFunction(heapMemory, "HeapWalk");
  indexOf(heapWalk, "set_ntstatus(");
  writeFileSync(join(work, "wine-heap-walk.inc"), [
    heapMemorySource.slice(0, indexOf(heapMemorySource, "#include")),
    heapMemorySource.slice(heapEntry, indexOf(heapMemorySource, "\n", heapEntryEnd)),
    '_Static_assert(sizeof(struct rtl_heap_entry) == 0x30 && sizeof(PROCESS_HEAP_ENTRY) == 0x28, "AMD64 heap walk ABI");',
    '_Static_assert(offsetof(struct rtl_heap_entry, Region) == 0x18 && offsetof(PROCESS_HEAP_ENTRY, Region) == 0x10, "AMD64 heap walk region offsets");',
    heapWalk.replaceAll("set_ntstatus(", "set_heap_ntstatus("),
  ].join("\n\n"));
  const locale = join(wine, "dlls/kernelbase/locale.c");
  const localeSource = readText(locale);
  let findOrdinal = wineFunction(locale, "FindStringOrdinal");
  // The documented negative sentinel is only -1; validate before subtraction.
  // Widen the candidate count so a counted INT_MAX source with an empty value
  // doesn't overflow when Wine adds one for the trailing insertion position.
  for (const [before, after] of [
    ["if (!src || !val)", "if (!src || !val || src_size < -1 || val_size < -1)"],
    ["INT offset, inc, count;", "INT offset, inc;\n    LONGLONG count;"],
    ["? src_size + 1 : 1", "? (LONGLONG)src_size + 1 : 1"],
  ]) {
    indexOf(findOrdinal, before);
    findOrdinal = findOrdinal.replace(before, after);
  }
  writeFileSync(join(work, "wine-ordinal.inc"), [
    localeSource.slice(0, indexOf(localeSource, "#include")),
    wineFunction(locale, "CompareStringOrdinal"),
    findOrdinal,
  ].join("\n\n"));
  const ctype = extractWineCtype(readFileSync(join(wine, "nls/sortdefault.nls")));
  let stringType = wineFunction(locale, "GetStringTypeW");
  for (const [before, after] of [
    ["if (!src)", "if (!src || !chartype || (const void *)src == (const void *)chartype)"],
    ["if (count == -1) count = lstrlenW(src) + 1;",
      "SIZE_T remaining = count < 0 ? lstrlenW(src) + 1 : (SIZE_T)count;"],
    ["while (count--)", "while (remaining--)"],
  ]) {
    indexOf(stringType, before);
    stringType = stringType.replace(before, after);
  }
  writeFileSync(join(work, "wine-ctype.inc"), [
    localeSource.slice(0, indexOf(localeSource, "#include")),
    ctypeArrays(ctype),
    wineFunction(locale, "get_char_type"),
    stringType,
    wineFunction(locale, "IsCharAlphaW"),
    wineFunction(locale, "IsCharAlphaNumericW"),
    wineFunction(locale, "IsCharLowerW"),
    wineFunction(locale, "IsCharUpperW"),
    wineFunction(locale, "IsCharAlphaNumericA")
      .replace("DWORD reslen;\n    RtlMultiByteToUnicodeN( &wc, sizeof(WCHAR), &reslen, &c, 1 );",
        "int reslen = MultiByteToWideChar(CP_ACP, 0, &c, 1, &wc, 1);"),
  ].join("\n\n"));
  const scriptsDirectory=join(wine,"dlls/dwrite");
  const scripts=readText(join(scriptsDirectory,"scripts.c"));
  const analyzer=readText(join(scriptsDirectory,"analyzer.c"));
  const scriptProperties=analyzer.slice(indexOf(analyzer,"dwritescripts_properties[Script_LastId+1]"),
    indexOf(analyzer,"const char *debugstr_sa_script"));
  const scriptTags=Array.from(scriptProperties.matchAll(/\/\* ([A-Za-z]{4}) \*\/ \{ 0x/g),match=>match[1]);
  const scriptIds=readText(join(scriptsDirectory,"scripts.h"));
  if (scriptTags.length!==Number(/Script_LastId = (\d+)/.exec(scriptIds)?.[1])+1)
    throw Error("Wine Unicode script tags do not match its table");
  writeFileSync(join(work,"wine-string-scripts.inc"),[
    scriptIds,
    scripts.replace('#include "windef.h"',"").replace("const unsigned short","static const unsigned short"),
    wineFunction(join(scriptsDirectory,"dwrite_private.h"),"get_table_entry_32"),
    "static const char script_tags[][5] = {"+scriptTags.map(tag=>JSON.stringify(tag)).join(",")+"};",
    "static const unsigned short script_order[] = {"+[
      scriptTags.indexOf("Zyyy"),scriptTags.indexOf("Zinh"),
      ...scriptTags.map((tag,id)=>({tag,id})).filter(({tag})=>!["Zzzz","Zyyy","Zinh"].includes(tag))
        .sort((a,b)=>a.tag<b.tag ? -1 : a.tag>b.tag ? 1 : 0).map(({id})=>id),
      scriptTags.indexOf("Zzzz"),
    ].join(",")+"};",
  ].join("\n"));
  const privateTypes = readText(join(wine, "include/winternl.h"));
  const start = indexOf(privateTypes, "typedef struct _CPTABLEINFO");
  const end = indexOf(privateTypes, ";", indexOf(privateTypes, "} CPTABLEINFO", start)) + 1;
  const caseData = readFileSync(join(wine, "nls/l_intl.nls"));
  const caseWords = readWords(caseData);
  const upper = caseWords.slice(2, 1 + caseWords[1]);
  const softwareRaiseObject=buildKernelbaseSoftwareRaise(zig,wine,work);
  // Use Wine's process-local standard-handle slots with the exact guest
  // TEB/PEB ABI. This is not console setup, inheritance, or an I/O bridge.
  writeFileSync(join(work, "kernelbase-std-handle.c"),
    '#define _KERNEL32_\n#include "winternl.h"\n#include "winbase.h"\n' +
    wineFunction(join(wine, "dlls/kernelbase/process.c"), "GetStdHandle") + "\n" +
    wineFunction(join(wine, "dlls/kernelbase/process.c"), "SetStdHandle") + "\n");
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-fno-builtin", "-fno-stack-protector", "-Werror", "-I", join(wine, "include"),
    "-c", "kernelbase-std-handle.c", "-o", "kernelbase-std-handle.obj");
  const kernelbase = (name, names) => names.split(" ")
    .map(symbol => wineFunction(join(wine, "dlls/kernelbase", name + ".c"), symbol))
    .join("\n\n");
  const processSource = readText(join(wine, "dlls/kernelbase/process.c"));
  const attributeTypesStart = indexOf(processSource, "struct proc_thread_attr\n");
  const attributeTypesEnd = indexOf(processSource, "\n};", indexOf(processSource, "struct _PROC_THREAD_ATTRIBUTE_LIST\n"));
  const condrv = readText(join(wine,"include/wine/condrv.h"));
  const params = indexOf(condrv,"struct condrv_output_params\n");
  writeFileSync(join(work,"wine-console-params.inc"),
    condrv.slice(params,indexOf(condrv,"\n};",indexOf(condrv,"enum char_info_mode",params))+3));
  const rectApis=kernelbase("console","ReadConsoleOutputW WriteConsoleOutputW")
    .replaceAll("    if (region->Left > region->Right",
      "    if (!region || !buffer || coord.X < 0 || coord.Y < 0) return console_error(ERROR_INVALID_PARAMETER);\n" +
      "    if (region->Left > region->Right")
    .replaceAll("    region->Right = region->Left + width - 1;",
      "    if (width * height > (16 * 1024 * 1024 - 32) / sizeof(*buffer)) return console_error(ERROR_NOT_ENOUGH_MEMORY);\n" +
      "    region->Right = region->Left + width - 1;");
  writeFileSync(join(work,"wine-console-output.inc"),
    kernelbase("console","GetConsoleMode WriteConsoleW ReadConsoleInputW ReadConsoleInputA PeekConsoleInputA PeekConsoleInputW")
      .replace("length * sizeof(WCHAR)", "length")+"\n"+rectApis);
  const sync = kernelbase("sync", "get_nt_timeout get_create_object_attributes get_open_object_attributes " +
    "CreateEventW OpenEventW SetEvent ResetEvent PulseEvent CreateMutexW CreateMutexExW OpenMutexW ReleaseMutex CreateSemaphoreExW CreateSemaphoreW OpenSemaphoreW " +
    "ReleaseSemaphore CreateFileMappingW OpenFileMappingW SleepConditionVariableSRW " +
    "InitOnceBeginInitialize InitOnceComplete InitOnceExecuteOnce").replace(
      "attr->Attributes               = OBJ_OPENIF |", "attr->Attributes               = (name ? OBJ_OPENIF : 0) |")
    .replaceAll("HANDLE ret;", "HANDLE ret = NULL;");
  const searchPath = [
    ...["get_module_path_end","append_path"]
      .map(name => wineFunction(join(wine,"dlls/ntdll/loader.c"),name)),
    kernelbase("file", "contains_path append_ext find_actctx_dllpath"),
    wineFunction(join(wine,"dlls/ntdll/path.c"),"RtlDosSearchPath_U")
      .replace("ULONG WINAPI RtlDosSearchPath_U","static ULONG guest_dos_search_path")
      .replaceAll("RtlGetFullPathName_U(", "guest_get_full_path("),
    kernelbase("file","SearchPathW").replaceAll("RtlDosSearchPath_U(", "guest_dos_search_path("),
  ].join("\n\n")
    .replaceAll("RtlDetermineDosPathNameType_U(", "guest_search_path_type(")
    .replaceAll("RtlDoesFileExists_U(", "guest_file_exists(")
    .replaceAll("RtlGetSearchPath(", "guest_get_search_path(")
    .replaceAll("RtlReleasePath( dll_path );", "RtlFreeHeap( GetProcessHeap(), 0, dll_path );")
    .replace("!name[wcsspn(name, L\" \")]", "!*guest_skip_search_spaces(name)")
    .replaceAll("wcsrchr(", "guest_search_last(")
    .replaceAll("wcschr(", "guest_search_first(")
    .replace("wcsicmp( p + dirlen, L\".manifest\" )",
      "CompareStringOrdinal( p + dirlen, -1, L\".manifest\", -1, TRUE ) != CSTR_EQUAL")
    .replaceAll("lstrlenW(", "guest_wide_length(")
    .replaceAll("wcslen(", "guest_wide_length(")
    .replaceAll("lstrcpyW(", "guest_version_wide_copy(")
    .replaceAll("wcscpy(", "guest_version_wide_copy(")
    .replaceAll("lstrcatW(", "guest_search_append(")
    .replaceAll("wcscat(", "guest_search_append(")
    .replaceAll("memcpy(", "registry_copy(")
    .replaceAll("memmove(", "registry_copy(");
  writeFileSync(join(work,"wine-search-path.inc"),searchPath);
  const dosToNt = join(wine,"dlls/ntdll/path.c");
  const dosDevice = wineFunction(dosToNt,"RtlIsDosDeviceName_U")
    .replace("ULONG WINAPI RtlIsDosDeviceName_U", "static ULONG guest_dos_device")
    .replace(/    end--;[\s\S]+?while \(end >= start && \*end == ' '\) end--;/,
      "    while (end > start && end[-1] == ' ') --end;\n    if (end == start) return 0;\n    --end;")
    .replaceAll("IS_SEPARATOR(", "guest_path_separator(")
    .replaceAll("wcsicmp(", "guest_path_case_compare(")
    .replaceAll("wcsnicmp(", "guest_path_case_compare_n(");
  const convertDosPath = wineFunction(dosToNt,"RtlDosPathNameToNtPathName_U_WithStatus")
    .replace("NTSTATUS WINAPI RtlDosPathNameToNtPathName_U_WithStatus", "static NTSTATUS guest_convert_dos_path")
    .replace("memset(cd, 0, sizeof(*cd));", "cd->DosPath.Length = cd->DosPath.MaximumLength = 0;\n        cd->DosPath.Buffer = NULL;\n        cd->Handle = NULL;")
    .replace("    if (!memcmp(dos_path", "    SIZE_T length = guest_wide_length(dos_path);\n    if (length > (MAXWORD - sizeof(WCHAR)) / sizeof(WCHAR)) return STATUS_NAME_TOO_LONG;\n    if ((length >= ARRAY_SIZE(global_prefix) && !memcmp(dos_path")
    .replace("global_prefix, sizeof(global_prefix)) ||", "global_prefix, sizeof(global_prefix))) ||")
    .replace("(!memcmp(dos_path, global_prefix2", "(length > ARRAY_SIZE(global_prefix2) && !memcmp(dos_path, global_prefix2")
    .replace("ntpath->Length = wcslen(dos_path)", "ntpath->Length = length")
    .replaceAll("RtlIsDosDeviceName_U(", "guest_dos_device(")
    .replace("if ((offset = HIWORD(dosdev)))", "offset = HIWORD(dosdev);\n    if (dosdev)")
    .replaceAll("RtlGetFullPathName_U(", "guest_get_full_path(")
    .replace("if (!is_valid_directory(ptr))", "if (offset && !guest_path_is_directory(ptr))")
    .replace("            sz = guest_get_full_path(dos_path, sz, ptr, file_part);",
      "            ULONG capacity = sz;\n            sz = guest_get_full_path(dos_path, capacity, ptr, file_part);\n            if (!sz || sz >= capacity) { nts = STATUS_OBJECT_NAME_INVALID; goto out; }")
    .replaceAll("memcmp(", "guest_path_compare_bytes(")
    .replaceAll("memcpy(", "registry_copy(")
    .replaceAll("wcsicmp(", "guest_path_case_compare(")
    .replaceAll("wcsrchr(", "guest_search_last(")
    .replaceAll("wcslen(", "guest_wide_length(")
    .replaceAll("wcscpy(", "guest_version_wide_copy(")
    .replaceAll("wcscat(", "guest_search_append(");
  writeFileSync(join(work,"wine-dos-to-nt-path.inc"),[
    readText(dosToNt).split("#include")[0],dosDevice,convertDosPath,
  ].join("\n\n").replaceAll("RtlDetermineDosPathNameType_U(", "guest_search_path_type("));
  const profileFile=join(wine,"dlls/kernel32/profile.c");
  const profileText=readText(profileFile);
  const profileApi="GetPrivateProfileSectionNamesW GetPrivateProfileStringW GetPrivateProfileIntW GetPrivateProfileSectionW WritePrivateProfileStringW";
  // Keep Wine's INI parser, MRU cache, registry mappings, and save formats.
  // Use the same NT path conversion, string helpers and heap as KernelBase.
  writeFileSync(join(work,"wine-ini-profile.inc"),[
    profileText.slice(0,indexOf(profileText,"#include")),
    profileText.slice(indexOf(profileText,"static const char bom_utf8"),indexOf(profileText,"/********************* API functions")),
    ...profileApi.split(" ").map(name=>wineFunction(profileFile,name)),
  ].join("\n\n")
    .replace('strchr("!#@", *p)',"(*p=='!' || *p=='#' || *p=='@')")
    .replace("RtlDetermineDosPathNameType_U(", "guest_search_path_type(")
    .replace('(DWORD_PTR)(__FILE__ ": PROFILE_CritSect")', "0")
    .replace("RtlIsTextUnicode(buffer, *len, &flags);","flags=profile_bom(buffer,*len);")
    .replaceAll("RtlUshortByteSwap(", "__builtin_bswap16(")
    .replaceAll("ZeroMemory(","registry_zero(")
    .replaceAll("memcmp(","guest_path_compare_bytes(")
    .replaceAll("memcpy(","registry_copy(")
    .replaceAll("lstrlenW(","guest_wide_length(")
    .replaceAll("lstrcpyW(","guest_version_wide_copy(")
    .replaceAll("lstrcatW(","guest_search_append(")
    .replaceAll("lstrcpynW(","profile_copy_limit(")
    .replaceAll("wcsicmp(","guest_path_case_compare(")
    .replaceAll("wcsnicmp(","profile_compare_n(")
    .replaceAll("wcsncmp(","profile_compare_exact_n(")
    .replaceAll("wcschr(","guest_volume_chr(")
    .replaceAll("wcscmp(","profile_compare_exact(")
    .replaceAll("PathFindFileNameW(","profile_filename(")
    .replace(/\b(RegGetValueW|RegEnumValueW|RegDeleteValueW)\(/g,"execute_$1(")
    .replace("        GetWindowsDirectoryW( windirW, MAX_PATH );",
      "        UINT n=GetWindowsDirectoryW(windirW,MAX_PATH);\n"+
      "        if (!n || n>=MAX_PATH || guest_wide_length(filename)>=MAX_PATH-n-1)\n"+
      "        { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }")
    .replace("        GetFullPathNameW(filename, ARRAY_SIZE(buffer), buffer, &dummy);",
      "        DWORD n=GetFullPathNameW(filename,ARRAY_SIZE(buffer),buffer,&dummy);\n"+
      "        if (!n || n>=ARRAY_SIZE(buffer)) return FALSE;")
    .replace("    DWORD ret = 0;\n    HKEY key;\n\n    if ((key = open_file_mapping_key( filename )))",
      "    DWORD ret = 0;\n    HKEY key;\n    if (!size || !buffer) return 0;\n\n    if ((key = open_file_mapping_key( filename )))"));
  writeFileSync(join(work,"wine-named-pipes.inc"),[
    kernelbase("sync","CreateNamedPipeW")
      .replace("RtlDosPathNameToNtPathName_U(", "execute_dos_path_boolean(")
      .replace("FILE_OPEN_IF, options, pipe_type", "(open_mode & FILE_FLAG_FIRST_PIPE_INSTANCE) ? FILE_CREATE : FILE_OPEN_IF, options, pipe_type"),
    wineFunction(join(wine,"dlls/kernel32/sync.c"),"CreateNamedPipeA"),
    wineFunction(join(wine,"dlls/kernel32/sync.c"),"WaitNamedPipeA"),
    kernelbase("sync","ConnectNamedPipe DisconnectNamedPipe TransactNamedPipe")
      .replaceAll("NtFsControlFile(", "execute_fs_control("),
    kernelbase("security","ImpersonateNamedPipeClient")
      .replace("WINAPI ImpersonateNamedPipeClient(", "WINAPI execute_ImpersonateNamedPipeClient(")
      .replace("NtFsControlFile(", "execute_fs_control("),
    kernelbase("sync","GetNamedPipeInfo"),
    kernelbase("sync","SetNamedPipeHandleState")
      .replace("NtSetInformationFile(", "guest_set_pipe_information("),
    kernelbase("file","CancelIo").replace("NtCancelIoFile(", "guest_cancel_thread_io("),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-volume.inc"),[
    wineFunction(dosToNt,"RtlDosPathNameToNtPathName_U")
      .replace("RtlDosPathNameToNtPathName_U(", "execute_dos_path_boolean("),
    wineFunction(dosToNt,"RtlDosPathNameToRelativeNtPathName_U_WithStatus")
      .replace("RtlDosPathNameToRelativeNtPathName_U_WithStatus(", "execute_relative_path(")
      .replace(/        FIXME.*\n/,""),
    wineFunction(dosToNt,"RtlReleaseRelativeName")
      .replace("RtlReleaseRelativeName(", "execute_release_relative("),
    kernelbase("volume","GetVolumeInformationByHandleW GetVolumeInformationW")
      .replaceAll("NtQueryVolumeInformationFile(", "execute_query_volume(")
      .replaceAll("RtlDosPathNameToNtPathName_U(", "execute_dos_path_boolean(")
      .replace("wcschr( root,", "guest_volume_chr( root,"),
  ].join("\n\n").replaceAll("RtlDosPathNameToNtPathName_U_WithStatus(", "execute_dos_to_nt_path("));
  const virtualMemory = kernelbase("memory", "VirtualProtect VirtualProtectEx VirtualAlloc VirtualAllocEx VirtualFree VirtualFreeEx")
    .replace(/    DWORD prot;\n\n    \/\* Win9x[^\n]+\n    if \(!old_prot[^\n]+\n/, "");
  const versionPath = "dlls/kernelbase/version.c";
  const win10 = section("dlls/ntdll/version.c", "    /* WIN10 */\n    {", "\n    },")
    .replace(/    },$/,"    };");
  const version = [
    section(versionPath,"struct version_info\n","\n};"),
    section(versionPath,"static const struct version_info windows8_version_info","static RTL_OSVERSIONINFOEXW current_version;"),
    "static const RTL_OSVERSIONINFOEXW base_version =\n"+win10,
    kernelbase("version","init_current_version")
      .replace("    current_version.dwOSVersionInfoSize = sizeof(current_version);\n    if (!set_ntstatus( RtlGetVersion(&current_version) )) return FALSE;",
        "    current_version = base_version;")
      .replace("IsEqualGUID(", "guest_version_guid_equal("),
    kernelbase("version","GetVersion GetVersionExA"),
    kernelbase("version","GetVersionExW").replace("wcscpy(", "guest_version_wide_copy(")
      .replace("        return FALSE;","        SetLastError(ERROR_INSUFFICIENT_BUFFER);\n        return FALSE;"),
    ...["version_update_condition","version_compare_values","VerifyVersionInfoW","VerifyVersionInfoA"].map(name=>
      wineFunction(join(wine,"dlls/kernel32/version.c"),name)),
  ].join("\n\n");
  const localePath = join(wine, "dlls/kernelbase/locale.c");
  const localeNls = readFileSync(join(wine, "nls/locale.nls"));
  // Wine load_locale_nls uses the first character map for MAP_FOLDDIGITS.
  const digitOffset = localeNls.readUInt32LE(20);
  const digitSize = localeNls.readUInt16LE(digitOffset);
  const digitMap = readWords(localeNls.subarray(digitOffset + 2, digitOffset + 2 * digitSize));
  if (digitMap.length !== digitSize - 1 || digitSize <= 256) throw Error("Invalid Wine digit folding map");
  const formatMessages = readText(join(wine,"dlls/kernelbase/winerror.mc")).replaceAll("\r\n","\n");
  const errorHeaders = ["winerror.h","lmerr.h"].map(name=>readText(join(wine,"include",name))).join("\n");
  const errorNames = new Set(Array.from(errorHeaders.matchAll(/^#define[ \t]+(\w+)[ \t]/gm),match=>match[1]));
  const messageRecords = [];
  for (const match of formatMessages.matchAll(/^SymbolicName=(\w+)\nLanguage=ENU\n([\s\S]*?)^\.$/gm)) {
    const [,name,text] = match;
    if (!errorNames.has(name)) throw Error("Unknown Wine system message " + name);
    const codeUnits = text.split("").map(x=>x.charCodeAt(0));
    messageRecords.push("{(DWORD)" + name + ", (const WCHAR[]){" + [...codeUnits,0].join(",") + "}}");
  }
  if (!messageRecords.length) throw Error("Missing Wine Win32 system messages");
  const formatRtl = join(wine,"dlls/ntdll/rtlstr.c");
  const formatFunctions = ["add_chars","get_arg","add_format","RtlFormatMessage","RtlFormatMessageEx"]
    .map(name=>wineFunction(formatRtl,name)).join("\n\n")
    .replace(/\bRtlFormatMessageEx\b/g,"guest_format_message_ex")
    .replace(/\bRtlFormatMessage\b/g,"guest_format_message")
    .replaceAll("wcschr(", "guest_find_char(")
    .replaceAll("memcpy(", "registry_copy(").replaceAll("memmove(", "message_move(")
    .replace("_snwprintf_s(", "message_snwprintf(");
  const advSecurity = "dlls/advapi32/security.c";
  writeFileSync(join(work,"wine-advapi-accounts.inc"), [
    readText(join(wine,"include/accctrl.h")).replace("#include <wtypes.h>", ""),
    section(advSecurity,"typedef struct _AccountSid {","\n};"),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-advapi-privileges.inc"), [
    section(advSecurity,"static const WCHAR * const WellKnownPrivNames[","\n};"),
    ...["LookupPrivilegeValueW","LookupPrivilegeNameW","LookupPrivilegeValueA","LookupPrivilegeNameA"]
      .map(name => section(advSecurity,"BOOL WINAPI\n"+name+"(","\n}")
        .replace(/\b(LookupPrivilege(?:Name|Value)[AW])\(/g,"execute_$1(")
        .replace("ADVAPI_IsLocalComputer(","privilege_is_local(")
        .replace("wcsicmp(","lstrcmpiW(")
        .replace("lstrcpyW(lpName, WellKnownPrivNames[lpLuid->LowPart]);",
          "registry_copy(lpName,WellKnownPrivNames[lpLuid->LowPart],(privNameLen+1)*sizeof(WCHAR));")
        .replace("malloc(wLen * sizeof(WCHAR));","HeapAlloc(GetProcessHeap(),0,wLen * sizeof(WCHAR));")
        .replace("free(lpNameW);","HeapFree(GetProcessHeap(),0,lpNameW);")),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-set-named-security.inc"),
    wineFunction(join(wine,advSecurity),"SetNamedSecurityInfoW")
      .replace("WINAPI SetNamedSecurityInfoW(", "WINAPI execute_SetNamedSecurityInfoW(")
      .replace(/    case SE_SERVICE:[\s\S]*?    case SE_FILE_OBJECT:/, "    case SE_FILE_OBJECT:")
      .replace("get_security_file( pObjectName, access, &handle )",
        "RtlNtStatusToDosError( open_security_file( pObjectName, access, &handle ) )")
      .replace("err = SetSecurityInfo(", "err = execute_SetSecurityInfo(")
      .replace("return ERROR_SUCCESS;", "return ERROR_NOT_SUPPORTED;"));
  const trustees = section(advSecurity,"static DWORD trustee_to_sid( DWORD","\n}")
    .replace("CopySid(", "execute_CopySid(")
    .replace(/        if \(!wcscmp\([\s\S]*?else if \(!LookupAccountNameW\(/,
      "        if (!execute_LookupAccountNameW(")
    .replace(/    case TRUSTEE_IS_OBJECTS_AND_SID:[\s\S]*?    default:/,
      "    case TRUSTEE_IS_OBJECTS_AND_SID:\n    case TRUSTEE_IS_OBJECTS_AND_NAME:\n        return ERROR_NOT_SUPPORTED;\n    default:");
  const acl = wineFunction(join(wine,advSecurity),"SetEntriesInAclW")
    .replace("WINAPI SetEntriesInAclW(", "WINAPI execute_SetEntriesInAclW(")
    .replace("    if (NewAcl)\n        *NewAcl = NULL;",
      "    if (!NewAcl || (count && !pEntries) || count>0xffff) return ERROR_INVALID_PARAMETER;\n    *NewAcl=NULL;")
    .replace("ppsid = malloc(count *", "ppsid = HeapAlloc(GetProcessHeap(),0,(count ? count : 1) *")
    .replace(/\b(GetLengthSid|EqualSid)\(/g, "execute_$1(")
    .replace("    *NewAcl = LocalAlloc", "    if (acl_size > 0xffff) { ret=ERROR_ALLOTTED_SPACE_EXCEEDED; goto exit; }\n    *NewAcl = LocalAlloc")
    .replace("RtlAddAce(*NewAcl, ACL_REVISION, 1,", "RtlAddAce(*NewAcl, ACL_REVISION, MAXDWORD,")
    .replace("    free(ppsid);", "    if (ret && *NewAcl) { LocalFree(*NewAcl); *NewAcl=NULL; }\n    HeapFree(GetProcessHeap(),0,ppsid);");
  const descriptor = wineFunction(join(wine,advSecurity),"BuildSecurityDescriptorW")
    .replace("WINAPI BuildSecurityDescriptorW(", "WINAPI execute_BuildSecurityDescriptorW(")
    .replace("    if (pOldSD)", "    if (!lpdwBufferLength || !pNewSD) return ERROR_INVALID_PARAMETER;\n    *pNewSD=NULL;\n    if (pOldSD)")
    .replace("            desc_size = sizeof(desc);",
      "            if ((dacl_size && !dacl) || (sacl_size && !sacl) || (owner_size && !owner) || (group_size && !group))\n" +
      "            { LocalFree(dacl); LocalFree(sacl); LocalFree(owner); LocalFree(group); return ERROR_OUTOFMEMORY; }\n" +
      "            desc_size = sizeof(desc);")
    .replace(/desc\.(Owner|Group) = LocalAlloc\([^;]+;/g, "$&\n        if (!desc.$1) { ret=ERROR_OUTOFMEMORY; goto done; }")
    .replace("    if ((status = RtlMakeSelfRelativeSD", "    if (!*pNewSD) { ret=ERROR_OUTOFMEMORY; goto done; }\n    if ((status = RtlMakeSelfRelativeSD")
    .replaceAll("SetEntriesInAclW(", "execute_SetEntriesInAclW(")
    .replace(/\b(RtlSelfRelativeToAbsoluteSD|RtlMakeSelfRelativeSD)\(/g,"guest_$1(");
  writeFileSync(join(work,"wine-advapi-acl.inc"), [trustees,acl,
    ...["BuildExplicitAccessWithNameW","BuildTrusteeWithSidW","BuildTrusteeWithNameW"].map(name=>
      wineFunction(join(wine,advSecurity),name).replace("WINAPI "+name, "WINAPI execute_"+name)),
    section("dlls/ntdll/sec.c","#define SELF_RELATIVE_FIELD","\n"),
    ...["RtlMakeSelfRelativeSD","RtlSelfRelativeToAbsoluteSD"].map(name=>
      wineFunction(join(wine,"dlls/ntdll/sec.c"),name)
        .replace("NTSTATUS WINAPI "+name,"static NTSTATUS guest_"+name)
        .replaceAll("memcpy(", "registry_copy(").replaceAll("RtlLengthSid(", "execute_GetLengthSid(")),
    "#undef SELF_RELATIVE_FIELD", descriptor,
  ].join("\n\n"));
  // The mapping size and the data offsets must change together when adding heap IDs.
  let toolhelp=section("dlls/kernel32/toolhelp.c","static void fill_module(","    return module_nextA( hSnapshot, lpme, FALSE );\n}");
  for (const [before,after] of [
    ["    for (;;)\n    {", "    if (!*pspi) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }\n    for (;;)\n    {"],
    ["            *pspi = HeapReAlloc( GetProcessHeap(), 0, *pspi, size *= 2 );", [
      "            if (size >= 0x40000000 || !(spi=HeapReAlloc(GetProcessHeap(),0,*pspi,size*=2)))",
      "            { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }",
      "            *pspi=spi;",
    ].join("\n")],
    ["TH32CS_SNAPMODULE32)))", "TH32CS_SNAPMODULE32|TH32CS_SNAPHEAPLIST)))"],
    ["    if (fetch_module( process,", [
      "    struct toolhelp_heaps heaps;",
      "    if (!fetch_heaps(process,flags,&heaps)) return INVALID_HANDLE_VALUE;",
      "    if (fetch_module( process,",
    ].join("\n")],
    ['if (flags & TH32CS_SNAPHEAPLIST)FIXME("Unimplemented: heap list snapshot\\n");',
     "sect_size += heaps.count * sizeof(HANDLE);"],
    ["            DWORD   offset = 0;", "            DWORD   offset = fill_heaps(snap,&heaps);"],
    ["    while (num_mod--)", "    free_heaps(&heaps);\n    while (num_mod--)"],
    ["        sa.bInheritHandle", "        sa.nLength = sizeof(sa);\n        sa.bInheritHandle"],
    ["            UnmapViewOfFile( snap );\n        }", [
      "            UnmapViewOfFile( snap );",
      "        }",
      "        else if (hSnapShot) { CloseHandle(hSnapShot); hSnapShot=NULL; }",
    ].join("\n")],
  ]) {
    indexOf(toolhelp,before);
    toolhelp=toolhelp.replace(before,after);
  }
  writeFileSync(join(work, "wine-format-message.inc"), [
    section("dlls/ntdll/rtlstr.c","struct format_message_args\n","\n};"),
    "static const struct guest_system_message system_messages[] = {\n" + messageRecords.join(",\n") + "\n};",
    formatFunctions,
    wineFunction(localePath,"get_message")
      .replace("RtlFindMessage( module, RT_MESSAGETABLE, lang, id, &entry )",
        "guest_find_module_message( module, lang, id, &entry )")
      .replace("status = RtlFindMessage( kernelbase_handle, RT_MESSAGETABLE, lang, id, &entry );",
        "return guest_find_system_message( system_messages, ARRAY_SIZE(system_messages), lang, id );"),
    wineFunction(localePath,"FormatMessageW").replaceAll("RtlFormatMessage(", "guest_format_message(")
      .replace("if (!buffer)", "if (!buffer || size > UINT_MAX / sizeof(WCHAR))")
      .replace("else *(WCHAR **)buffer = HeapReAlloc( GetProcessHeap(), HEAP_REALLOC_IN_PLACE_ONLY,\n                                                      result, max( retsize, size * sizeof(WCHAR) ));",
        "else *(WCHAR **)buffer = result;")
      .replace("if (status != STATUS_BUFFER_OVERFLOW) break;", "if (status != STATUS_BUFFER_OVERFLOW || alloc > UINT_MAX / 2) break;"),
    wineFunction(localePath,"FormatMessageA").replaceAll("RtlFormatMessage(", "guest_format_message(")
      .replace("    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER)\n", "    if (!buffer && !(flags & FORMAT_MESSAGE_ALLOCATE_BUFFER))\n    {\n        SetLastError( ERROR_INVALID_PARAMETER );\n        return 0;\n    }\n\n    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER)\n"),
  ].join("\n\n"));
  const fiberSource=readText(join(wine,"dlls/kernelbase/thread.c"));
  const fiberTypes=indexOf(fiberSource,"struct fiber_actctx\n");
  const fiberAsm=indexOf(fiberSource,"#elif defined(__x86_64__)",fiberTypes);
  writeFileSync(join(work,"wine-fiber-context.inc"),
    fiberSource.slice(fiberTypes,indexOf(fiberSource,"#ifdef __i386__",fiberTypes))+
    fiberSource.slice(indexOf(fiberSource,"extern void WINAPI switch_fiber",fiberAsm),
      indexOf(fiberSource,"#elif defined(__arm__)",fiberAsm))
      .replace("__ASM_GLOBAL_FUNC( switch_fiber,", '__asm__(".text\\n\\t.globl switch_fiber\\nswitch_fiber:\\n\\t"')+
    ";\n");
  writeFileSync(join(work, "wine-kernelbase-apis.inc"), [
    readText(join(wine, "dlls/kernelbase/sync.c")).split("#include")[0],
    '#include "tlhelp32.h"',
    kernelbase("memory","UnmapViewOfFileEx"),
    ...["GetProcessWorkingSetSize","SetProcessWorkingSetSize","GetFirmwareType"].map(name=>
      wineFunction(join(wine,"dlls/kernel32/process.c"),name)),
    wineFunction(join(wine,"dlls/kernel32/process.c"),"WTSGetActiveConsoleSessionId")
      .replace(/    static int once;\s+if \(!once\+\+\) FIXME\(.*?;/,""),
    kernelbase("path","heap_strdupAtoW path_match_maskW PathMatchSpecExW PathMatchSpecW PathMatchSpecExA PathMatchSpecA")
      .replaceAll("towupper(", "RtlUpcaseUnicodeChar("),
    wineFunction(join(wine,"dlls/kernel32/process.c"),"GetSystemDEPPolicy")
      .replace("user_shared_data","((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)"),
    wineFunction(join(wine,"dlls/kernel32/process.c"),"GetProcessDEPPolicy")
      .replace("NtQueryInformationProcess( GetCurrentProcess()", "execute_query_process( process"),
    section("dlls/kernel32/toolhelp.c","struct snapshot\n{","    char        data[1];\n};")
      .replace("    char        data[1];", "    ULONG heap_pid, heap_count, heap_pos;\n    DECLSPEC_ALIGN(8) char data[1];"),
    readText(join(here,"kernelbase-toolhelp.h")),
    toolhelp,
    // Each guest process has its own control handler stack in KernelBase.
    "static CRITICAL_SECTION console_section = { .LockCount = -1 };",
    section("dlls/kernelbase/console.c","struct ctrl_handler\n{","static struct ctrl_handler *ctrl_handlers = &default_handler;")
      .replaceAll("RtlExitUserProcess(", "ExitProcess("),
    kernelbase("console","SetConsoleCtrlHandler"),
    kernelbase("console","GetConsoleInputExeNameW GetConsoleInputExeNameA")
      .replaceAll("RtlEnterCriticalSection( &console_section );",
                  "RtlEnterCriticalSection( &console_section );\n    default_input_exe();")
      .replace("lstrlenW(input_exe)", "guest_wide_length(input_exe)")
      .replace("lstrcpyW(", "guest_version_wide_copy("),
    kernelbase("console","SetConsoleInputExeNameW SetConsoleInputExeNameA"),
    wineFunction(join(wine,"dlls/kernelbase/file.c"),"FindCloseChangeNotification"),
    // The guest power namespace has no SystemBatteryState provider.
    section("dlls/kernel32/powermgnt.c","BOOL WINAPI GetSystemPowerStatus(","    ps->BatteryFullLifeTime = BATTERY_LIFE_UNKNOWN;")
      .replace("    SYSTEM_BATTERY_STATE bs;\n    NTSTATUS status;",
               "    if (!ps) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }") +
      "\n    return TRUE;\n}",
    wineFunction(join(wine, "dlls/ntdll/sync.c"), "RtlRunOnceExecuteOnce")
      .replace("DWORD WINAPI RtlRunOnceExecuteOnce", "DWORD WINAPI execute_run_once"),
    sync.replace("!RtlRunOnceExecuteOnce", "!execute_run_once"),
    kernelbase("sync","normalize_std_handle WaitForMultipleObjects WaitForMultipleObjectsEx SignalObjectAndWait"),
    wineFunction(join(wine,"dlls/kernel32/file.c"),"SetFileCompletionNotificationModes")
      .replace("NtSetInformationFile(", "guest_completion_modes("),
    kernelbase("sync","CreateIoCompletionPort PostQueuedCompletionStatus GetQueuedCompletionStatus GetQueuedCompletionStatusEx")
      .replace("NtSetInformationFile(", "guest_bind_completion(")
      .replace("NtRemoveIoCompletion(", "guest_remove_completion("),
    kernelbase("sync","CreateMutexExA CreateMutexA CreateEventExA CreateEventA OpenEventA SleepConditionVariableCS SetWaitableTimerEx"),
    kernelbase("registry","GetComputerNameExW GetComputerNameExA")
      .replace("    GetComputerNameExW( type, NULL, &lenW );",
        "    if (!len || (!name && *len)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }\n" +
        "    GetComputerNameExW( type, NULL, &lenW );")
      .replace("    switch (type)", "    if (!len) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }\n    switch (type)")
      .replace("lstrcpyW( name, buffer );","registry_copy(name,buffer,(size+1)*sizeof(WCHAR));")
      // A TCP/IP key may exist without the requested value. Preserve the
      // error and the caller's original capacity for guest_computer_name.
      .replace("if (!name) ret = ERROR_MORE_DATA;", "if (!ret && !name) ret = ERROR_MORE_DATA;")
      .replace("else if (!ret) size -= sizeof(WCHAR);", "else if (!ret && size>=sizeof(WCHAR)) size -= sizeof(WCHAR);")
      .replace("*len = size / sizeof(WCHAR);", "if (!ret || ret==ERROR_MORE_DATA) *len = size / sizeof(WCHAR);")
      .replace("    if (ret) SetLastError( ret );",
        "    if (ret==ERROR_FILE_NOT_FOUND || ret==ERROR_PATH_NOT_FOUND || ret==ERROR_INVALID_HANDLE)\n"+
        "        return guest_computer_name(type,name,len);\n    if (ret) SetLastError( ret );"),
    wineFunction(join(wine,"dlls/kernel32/computername.c"),"GetComputerNameW"),
    wineFunction(join(wine,"dlls/kernel32/computername.c"),"GetComputerNameA")
      .replace("__TRY","if (size && (*size < len || name))")
      .replace("__EXCEPT_PAGE_FAULT","else")
      .replace("__ENDTRY",""),
    kernelbase("sync","RegisterWaitForSingleObjectEx")
      .replace("if (!set_ntstatus( RtlRegisterWait( &ret, handle, callback, context, timeout, flags )))",
        "if (!RegisterWaitForSingleObject( &ret, handle, callback, context, timeout, flags ))"),
    kernelbase("locale","NormalizeString IsNormalizedString"),
    // The compact file_name_AtoW owns a heap allocation even for transient names.
    kernelbase("volume","GetDriveTypeA")
      .replace("return GetDriveTypeW( rootW );",
        "UINT type = GetDriveTypeW( rootW );\n    if (rootW) HeapFree(GetProcessHeap(), 0, rootW);\n    return type;"),
    kernelbase("memory","GetLargePageMinimum")
      .replace("user_shared_data->","((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->"),
    wineFunction(join(wine,"dlls/kernel32/sync.c"),"OpenFileMappingA"),
    wineFunction(join(wine,"dlls/kernel32/process.c"),"GetNumaNodeProcessorMask"),
    wineFunction(join(wine,"dlls/kernel32/file.c"),"FileTimeToDosDateTime")
      .replaceAll("TICKSPERSEC","10000000LL").replaceAll("TICKSPERMSEC","10000LL"),
    wineFunction(join(wine,"dlls/kernel32/path.c"),"MoveFileW"),
    kernelbase("thread","FreeLibraryAndExitThread")
      .replace("RtlExitUserThread( exit_code );", "ExitThread( exit_code );"),
    // Guests have no application compatibility policy or enabled quirks.
    kernelbase("main","QuirkIsEnabled"),
    kernelbase("thread", "rtlmode_to_win32mode GetThreadErrorMode SetThreadErrorMode"),
    kernelbase("loader", "GetCurrentActCtx AddRefActCtx ActivateActCtx CreateActCtxW DeactivateActCtx ReleaseActCtx DisableThreadLibraryCalls FindActCtxSectionStringW " +
      "QueryActCtxW GetModuleFileNameA LoadLibraryExA IsApiSetImplemented"),
    kernelbase("memory", "MapViewOfFile MapViewOfFileEx HeapSetInformation"),
    kernelbase("memory","HeapDestroy"),
    kernelbase("file","CreateFile2"),
    wineFunction(join(wine,"dlls/kernel32/sync.c"),"CreateFileMappingA"),
    kernelbase("memory", "GetWriteWatch ResetWriteWatch"),
    kernelbase("file","CancelIoEx GetOverlappedResult")
      .replace("NtCancelIoFileEx(", "guest_cancel_file_io("),
    kernelbase("file","ReadDirectoryChangesW")
      .replace("NtNotifyChangeDirectoryFile(", "guest_notify_directory(")
      .replace("invoke_completion : NULL", "completion : NULL"),
    virtualMemory,
    kernelbase("memory","VirtualLock VirtualUnlock FlushViewOfFile"),
    kernelbase("memory","ReadProcessMemory").replace("NtReadVirtualMemory(", "guest_read_memory("),
    kernelbase("process","CompareObjectHandles"),
    kernelbase("security","open_file SetFileSecurityW")
      .replaceAll("open_file(", "open_security_file(")
      .replace("WINAPI SetFileSecurityW(", "WINAPI execute_SetFileSecurityW(")
      .replace("NtSetSecurityObject(","guest_set_object_security("),
    kernelbase("security","SetKernelObjectSecurity")
      .replace("WINAPI SetKernelObjectSecurity(", "WINAPI execute_SetKernelObjectSecurity(")
      .replace("NtSetSecurityObject(", "guest_set_object_security("),
    kernelbase("debug","GetPerformanceInfo").replace("GetPerformanceInfo(", "K32GetPerformanceInfo("),
    kernelbase("debug","QueryWorkingSetEx").replace("QueryWorkingSetEx(", "K32QueryWorkingSetEx("),
    kernelbase("memory","get_firmware_table EnumSystemFirmwareTables GetSystemFirmwareTable")
      .replace("if (!(info = RtlAllocateHeap", "if (buffer_size < size || !(info = RtlAllocateHeap")
      .replace("if (buffer_size <= size) memcpy", "if (NT_SUCCESS(status) && buffer_size && buffer_size <= size) memcpy"),
    kernelbase("memory","GlobalMemoryStatusEx")
      .replace(/    static MEMORYSTATUSEX cached_status;[\s\S]*?    status->dwMemoryLoad/, `
    SYSTEM_BASIC_INFORMATION basic_info;
    VM_COUNTERS vmc;
    SYSTEM_PERFORMANCE_INFORMATION perf_info;
    if (!status || status->dwLength!=sizeof(*status)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!set_ntstatus(NtQuerySystemInformation(SystemBasicInformation,&basic_info,sizeof(basic_info),NULL)) ||
        !set_ntstatus(NtQuerySystemInformation(SystemPerformanceInformation,&perf_info,sizeof(perf_info),NULL)) ||
        !set_ntstatus(guest_query_process_memory(GetCurrentProcess(),&vmc))) return FALSE;
    status->dwMemoryLoad`)
      .replace(/    TRACE_\(virtual\)[\s\S]*?    return TRUE;/,"    return TRUE;"),
    kernelbase("memory","InitializeContext2 InitializeContext CopyContext SetXStateFeaturesMask GetXStateFeaturesMask"),
    kernelbase("memory","GetEnabledXStateFeatures GetNumaHighestNodeNumber GetNumaNodeProcessorMaskEx"),
    kernelbase("thread","call_user_apc QueueUserAPC"),
    kernelbase("thread","GetThreadGroupAffinity SetThreadGroupAffinity SetThreadIdealProcessor IsThreadAFiber"),
    '#include "kernelbase-fiber.h"',
    section("dlls/kernelbase/thread.c","LPVOID WINAPI /* DECLSPEC_HOTPATCH */ ConvertThreadToFiber(","\n}"),
    kernelbase("thread","init_fiber_context move_list relocate_thread_actctx_stack CreateFiber CreateFiberEx "+
      "ConvertThreadToFiberEx ConvertFiberToThread DeleteFiber SwitchToFiber")
      .replace("RtlCreateUserStack( stack_commit, stack_reserve, 0, 1, 1, &stack )",
        "allocate_fiber_stack( stack_commit, stack_reserve, &stack )")
      .replace("init_fiber_context( fiber );", "init_fiber_context( fiber );\n    save_fiber_controls(fiber);")
      .replace("RtlFreeUserStack( fiber->stack_allocation );", "VirtualFree(fiber->stack_allocation,0,MEM_RELEASE);")
      .replace("RtlExitUserThread( 1 );", "ExitThread( 1 );")
      .replace("/* FIXME: should save floating point context if requested in fiber->flags */",
        "save_fiber_controls(current_fiber);\n    restore_fiber_controls(new_fiber);"),
    kernelbase("thread","GetThreadPriorityBoost SetThreadPriorityBoost"),
    wineFunction(join(wine,"dlls/kernel32/thread.c"),"SetThreadAffinityMask"),
    // Use Wine's coherent AMD64 path without Unix process notifications.
    wineFunction(join(wine,"dlls/ntdll/unix/virtual.c"),"NtFlushInstructionCache")
      .replace("NtFlushInstructionCache(", "guest_flush_instruction_cache("),
    kernelbase("memory","FlushInstructionCache")
      .replace(/    CROSS_PROCESS_WORK_LIST \*list;[\s\S]*?return set_ntstatus\( NtFlushInstructionCache\(/,
        "    return set_ntstatus( guest_flush_instruction_cache("),
    kernelbase("locale", "GetStringTypeExW"),
    kernelbase("locale", "IdnToAscii IdnToUnicode IdnToNameprepUnicode")
      .replace(/DECLSPEC_HOTPATCH (Idn\w+)\(/g,"guest_$1("),
    "static const USHORT fold_digit_map[] = {" + Array.from(digitMap, String).join(",") + "};",
    section("dlls/kernelbase/locale.c", "static const WCHAR ligatures[][5] =", "\n};"),
    "casemap casemap_high table_has_high_planes put_utf16 casemap_string get_ligature expand_ligatures fold_digits fold_string FoldStringW"
      .split(" ").map(name => wineFunction(localePath, name)).join("\n\n")
      .replaceAll("lstrlenW(", "guest_wide_length(")
      .replace("memcpy( dst + pos", "registry_copy( dst + pos")
      .replace("charmaps[CHARMAP_FOLDDIGITS]", "fold_digit_map")
      .replace("!src || !srclen || dstlen", "!src || !srclen || srclen < -1 || dstlen"),
    wineFunction(join(wine, "dlls/ntdll/signal_x86_64.c"), "RtlIsProcessorFeaturePresent")
      .replace("BOOLEAN WINAPI RtlIsProcessorFeaturePresent", "static BOOLEAN WINAPI guest_processor_feature")
      .replace("user_shared_data", "((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)"),
    kernelbase("process", "DuplicateHandle IsProcessorFeaturePresent")
      .replace("RtlIsProcessorFeaturePresent( feature )", "guest_processor_feature( feature )"),
    kernelbase("loader", "DelayLoadFailureHook"),
    wineFunction(join(wine, "dlls/ntdll/wcstring.c"), "wcschr")
      .replace(/^(.*)\bwcschr\(/, "static $1 guest_find_char("),
    '#include "wine-format-message.inc"',
    wineFunction(join(wine, "dlls/ntdll/rtlstr.c"), "RtlIsTextUnicode")
      .replace("BOOLEAN WINAPI RtlIsTextUnicode", "static BOOLEAN WINAPI guest_is_text_unicode")
      .replaceAll("wcschr(", "guest_find_char("),
    wineFunction(join(wine, "dlls/advapi32/advapi.c"), "IsTextUnicode")
      .replace("WINAPI IsTextUnicode(", "WINAPI execute_IsTextUnicode(")
      .replace("RtlIsTextUnicode(", "guest_is_text_unicode("),
    wineFunction(join(wine, "dlls/advapi32/registry.c"), "RegCreateKeyW")
      .replace("WINAPI RegCreateKeyW(", "WINAPI execute_RegCreateKeyW("),
    "LSTATUS WINAPI execute_RegCreateKeyExA(HKEY,LPCSTR,DWORD,LPSTR,DWORD,REGSAM,SECURITY_ATTRIBUTES *,PHKEY,DWORD *);",
    "LSTATUS WINAPI execute_RegSetValueExA(HKEY,LPCSTR,DWORD,DWORD,const BYTE *,DWORD);",
    wineFunction(join(wine, "dlls/advapi32/registry.c"), "RegCreateKeyA")
      .replace("WINAPI RegCreateKeyA(", "WINAPI execute_RegCreateKeyA(")
      .replace("RegCreateKeyExA(", "execute_RegCreateKeyExA("),
    kernelbase("process","ExpandEnvironmentStringsA"),
    "LSTATUS WINAPI execute_RegOpenKeyExA(HKEY,LPCSTR,DWORD,REGSAM,PHKEY);",
    "LSTATUS WINAPI execute_RegQueryValueExA(HKEY,LPCSTR,DWORD *,DWORD *,BYTE *,DWORD *);",
    kernelbase("registry", "is_string apply_restrictions RegGetValueA RegGetValueW RegSetKeyValueW")
      .replace("WINAPI RegGetValueA(", "WINAPI execute_RegGetValueA(")
      .replaceAll("RegOpenKeyExA(", "execute_RegOpenKeyExA(")
      .replaceAll("RegQueryValueExA(", "execute_RegQueryValueExA(")
      .replace("WINAPI RegGetValueW(", "WINAPI execute_RegGetValueW(")
      .replace("WINAPI RegSetKeyValueW(", "WINAPI execute_RegSetKeyValueW(")
      .replaceAll("DWORD dwType, cbData", "DWORD dwType = REG_NONE, cbData")
      .replaceAll("CopyMemory(", "registry_copy(").replaceAll("ZeroMemory(", "registry_zero("),
    wineFunction(join(wine, "dlls/advapi32/registry.c"), "RegQueryValueW")
      .replace("WINAPI RegQueryValueW(", "WINAPI execute_RegQueryValueW(")
      .replace("RegOpenKeyW( hkey, name, &subkey )", "RegOpenKeyExW( hkey, name, 0, KEY_READ, &subkey )"),
    kernelbase("registry", "RegSetKeyValueA")
      .replace("WINAPI RegSetKeyValueA(", "WINAPI execute_RegSetKeyValueA(")
      .replace("RegCreateKeyExA(", "execute_RegCreateKeyExA(")
      .replace("RegSetValueExA(", "execute_RegSetValueExA("),
    ...["RegSetValueA", "RegSetValueW"].map(name =>
      wineFunction(join(wine, "dlls/advapi32/registry.c"), name)
        .replace("WINAPI "+name+"(", "WINAPI execute_"+name+"(")
        .replace("RegSetKeyValue", "execute_RegSetKeyValue")
        .replace("strlen(data)", "lstrlenA(data)")),
    ...["RegQueryInfoKeyW","RegQueryInfoKeyA"].map(name => kernelbase("registry", name)
      .replace("WINAPI "+name+"(", "WINAPI execute_"+name+"(")
      .replace("    if (!(hkey = get_special_root_hkey( hkey ))) return ERROR_INVALID_HANDLE;\n","")
      .replace("    if (class && !class_len", "    if (security) return ERROR_NOT_SUPPORTED;\n    if (class && !class_len")
      .replace(/\n    if \(security\)\n    \{[\s\S]*?\n    \}\n/,"\n")
      .replaceAll("memcpy(", "registry_copy(")),
    kernelbase("registry", "RegEnumValueW RegDeleteKeyExW RegEnumKeyExW")
      .replace(/WINAPI (RegEnumValueW|RegDeleteKeyExW|RegEnumKeyExW)\(/g,"WINAPI execute_$1(")
      .replaceAll("memcpy(", "registry_copy(")
      .replaceAll("    if (!(hkey = get_special_root_hkey( hkey ))) return ERROR_INVALID_HANDLE;\n",""),
    // Wine parses @path,-id and honors REG_MUI_STRING_TRUNCATE. Keep the
    // resource view only until the last copy, without a second module cache.
    kernelbase("registry", "load_mui_string RegLoadMUIStringW")
      .replace(/    RtlEnterCriticalSection\(&reg_mui_cs\);[\s\S]*?\/\* Load the file \*\//,
        "    {")
      .replace(/        RtlEnterCriticalSection\(&reg_mui_cs\);[\s\S]*?RtlLeaveCriticalSection\(&reg_mui_cs\);/, "")
      .replace("    else\n        RtlLeaveCriticalSection(&reg_mui_cs);\n","")
      .replace("if (!hModule)\n            return GetLastError();",
        "if (!hModule) { result=GetLastError(); goto cleanup; }")
      .replace("else result = GetLastError();","else result = ERROR_RESOURCE_NAME_NOT_FOUND;")
      .replace("RegLoadMUIStringW(","execute_RegLoadMUIStringW(")
      .replace("pwszTempBuffer = HeapAlloc(GetProcessHeap(), 0, cbData);",
        "if (cbData % sizeof(WCHAR)) return ERROR_INVALID_DATA;\n" +
        "    pwszTempBuffer = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)cbData + sizeof(WCHAR));")
      .replace("if (!cbData) goto cleanup;","if (!cbData) { result=GetLastError(); goto cleanup; }")
      .replace("uiStringId = wcstol(pComma+2, NULL, 10);",
        "if (!registry_resource_id(pComma+2,&uiStringId)) { result=ERROR_INVALID_DATA; goto cleanup; }")
      .replace("lstrcpyW(","guest_version_wide_copy(")
      .replaceAll("lstrcatW(pwszTempBuffer,","guest_version_wide_copy(pwszTempBuffer+lstrlenW(pwszTempBuffer),"),
    kernelbase("registry", "RegEnumValueA")
      .replace("RegEnumValueA(","execute_RegEnumValueA(")
      .replace("    if (!(hkey = get_special_root_hkey( hkey ))) return ERROR_INVALID_HANDLE;\n","")
      .replaceAll("memcpy(", "registry_copy(")
      .replace(/RtlUnicodeToMultiByteSize\( &len,\s*([^;]+) \);/g,"len = registry_ansi_size( $1 );")
      .replace(/RtlUnicodeToMultiByteN\( (?:\(char\*\))?(\w+), len, NULL,\s*([^;]+) \);/g,
        "registry_ansi_copy( (char *)$1, len, $2 );"),
    kernelbase("registry", "RegEnumKeyExA")
      .replace("WINAPI RegEnumKeyExA(", "WINAPI execute_RegEnumKeyExA(")
      .replace("if (reserved) return ERROR_INVALID_PARAMETER;",
        "if (reserved || !name || !name_len) return ERROR_INVALID_PARAMETER;")
      .replace("    if (!(hkey = get_special_root_hkey( hkey ))) return ERROR_INVALID_HANDLE;\n","")
      .replace("        DWORD len, cls_len;", "        DWORD len, cls_len = 0;")
      .replace("RtlUnicodeToMultiByteSize( &len, info->Name, info->NameLength );",
        "len = registry_ansi_size( info->Name, info->NameLength );")
      .replace(/RtlUnicodeToMultiByteSize\( &cls_len,[\s\S]*?info->ClassLength \);/,
        "if (info->ClassLength) cls_len = registry_ansi_size( (WCHAR *)(buf_ptr + info->ClassOffset), info->ClassLength );")
      .replace("RtlUnicodeToMultiByteN( name, len, NULL, info->Name, info->NameLength );",
        "registry_ansi_copy( name, len, info->Name, info->NameLength );")
      .replace(/RtlUnicodeToMultiByteN\( class, cls_len, NULL,[\s\S]*?info->ClassLength \);/,
        "if (cls_len) registry_ansi_copy( class, cls_len, (WCHAR *)(buf_ptr + info->ClassOffset), info->ClassLength );"),
    guestDeleteTree(kernelbase("registry", "RegDeleteKeyValueW RegDeleteValueW RegDeleteTreeW")
      .replace(/\b(RegDeleteKeyValueW|RegDeleteValueW|RegDeleteTreeW|RegQueryInfoKeyW|RegEnumKeyExW|RegDeleteKeyExW|RegEnumValueW)\(/g,
        "execute_$1(")
      .replace("    if (!(hkey = get_special_root_hkey( hkey ))) return ERROR_INVALID_HANDLE;\n", "")),
    wineFunction(join(wine,"dlls/advapi32/registry.c"),"RegDeleteKeyW")
      .replace("WINAPI RegDeleteKeyW(", "WINAPI execute_RegDeleteKeyW(")
      .replace("return RegDeleteKeyExW(", "return execute_RegDeleteKeyExW("),
    wineFunction(join(wine, "dlls/advapi32/registry.c"), "RegEnumKeyW")
      .replace("WINAPI RegEnumKeyW(", "WINAPI execute_RegEnumKeyW(")
      .replace("return RegEnumKeyExW(", "return execute_RegEnumKeyExW("),
    kernelbase("file", "SetEndOfFile SetFilePointerEx SetFilePointer CompareFileTime GetTempPath2W"),
    kernelbase("file", "GetTempPathW")
      .replace("if (ret > MAX_PATH)", "if (ret >= MAX_PATH)")
      .replace("lstrcpynW( path, tmp_path, count );", "registry_copy( path, tmp_path, ret * sizeof(WCHAR) );")
      .replace("memset( path + ret, 0, (min(count, 32767) - ret) * sizeof(WCHAR) );",
        "registry_zero( path + ret, ((count < 32767 ? count : 32767) - ret) * sizeof(WCHAR) );")
      .replace("memset( path, 0, count * sizeof(WCHAR) );", "registry_zero( path, count * sizeof(WCHAR) );"),
    kernelbase("version", "GetProductInfo"),
    kernelbase("memory", "HeapLock HeapUnlock"),
    kernelbase("memory", "PrefetchVirtualMemory DiscardVirtualMemory")
      .replace("NtSetInformationVirtualMemory(", "execute_NtSetInformationVirtualMemory("),
    kernelbase("memory", "fill_system_info GetSystemInfo GetLogicalProcessorInformation GetLogicalProcessorInformationEx"),
    ...["get_logical_processor_info", "GetActiveProcessorGroupCount", "GetActiveProcessorCount",
      "GetMaximumProcessorGroupCount", "GetMaximumProcessorCount"]
      .map(name=>wineFunction(join(wine,"dlls/kernel32/process.c"),name)),
    kernelbase("thread","SetThreadStackGuarantee GetCurrentThreadStackLimits"),
    kernelbase("thread","GetThreadTimes")
      .replace("NtQueryInformationThread( thread, ThreadTimes, &times, sizeof(times), NULL )",
        "guest_query_thread_times( thread, &times )"),
    kernelbase("thread","SetThreadDescription")
      .replace("length = description ? lstrlenW( description ) * sizeof(WCHAR) : 0;",
        "for (length = 0; description && length <= USHRT_MAX && description[length / sizeof(WCHAR)];\n" +
        "         length += sizeof(WCHAR)) {}"),
    kernelbase("thread","GetThreadDescription")
      .replace("    *description = NULL;", "    if (!description) return E_POINTER;\n    *description = NULL;")
      .replace("memcpy(*description,", "registry_copy(*description,"),
    processSource.slice(attributeTypesStart,attributeTypesEnd+3),
    processSource.match(/^static DWORD shutdown_.*;/gm).join("\n"),
    kernelbase("process","GetProcessShutdownParameters SetProcessShutdownParameters")
      .replace(/^ +FIXME\(.*\n/m,""),
    `struct guest_security_capabilities
{
    PSID app_container;
    PSID_AND_ATTRIBUTES capabilities;
    DWORD count, reserved;
};`,
    kernelbase("process","InitializeProcThreadAttributeList validate_proc_thread_attribute " +
      "UpdateProcThreadAttribute DeleteProcThreadAttributeList")
      .replace("sizeof(HPCON)", "sizeof(HANDLE)")
      // Validate and retain launch policy data. The guest process launcher
      // separately rejects extended startup attributes it cannot enforce.
      .replace("    case PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY:",
        "    case PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES:\n" +
        "        if (size != sizeof(struct guest_security_capabilities)) return ERROR_BAD_LENGTH;\n" +
        "        break;\n" +
        "    case PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY:\n" +
        "    case PROC_THREAD_ATTRIBUTE_WIN32K_FILTER:\n" +
        "    case PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY:")
      .replace("    needed = FIELD_OFFSET( struct _PROC_THREAD_ATTRIBUTE_LIST, attrs[count] );",
        "    if (!size) { SetLastError( ERROR_INVALID_PARAMETER ); return FALSE; }\n" +
        "    needed = FIELD_OFFSET( struct _PROC_THREAD_ATTRIBUTE_LIST, attrs ) +\n" +
        "             (SIZE_T)count * sizeof(struct proc_thread_attr);")
      .replace("    if (list->count >= list->size)",
        "    if (!list || (!value && size)) { SetLastError( ERROR_INVALID_PARAMETER ); return FALSE; }\n" +
        "    if (list->count >= list->size)"),
    kernelbase("process","ProcessIdToSessionId").replace("NtQueryInformationProcess(", "execute_query_process("),
    kernelbase("process","GetProcessTimes").replace("NtQueryInformationProcess(", "execute_query_process("),
    kernelbase("process","GetProcessHandleCount").replace("NtQueryInformationProcess(", "execute_query_process("),
    kernelbase("file","FindFirstFileExA FindFirstFileA FindNextFileA")
      .replace("    if (handle == INVALID_HANDLE_VALUE) return handle;",
        "    HeapFree(GetProcessHeap(),0,nameW);\n    if (handle == INVALID_HANDLE_VALUE) return handle;"),
    kernelbase("file","file_name_AtoW")
      .replace("WCHAR *file_name_AtoW(", "static WCHAR *guest_process_file_name_AtoW(")
      .replace(/    RtlInitAnsiString\( &str, name \);[\s\S]*?    else\n        status = RtlAnsiStringToUnicodeString/,
        "    pstrW = alloc ? &strW : &NtCurrentTeb()->StaticUnicodeString;\n" +
        "    status = RtlInitAnsiStringEx( &str, name );\n" +
        "    if (!status) status = RtlAnsiStringToUnicodeString"),
    kernelbase("file","CreateDirectoryA DeleteFileA GetFileAttributesA GetFileAttributesExA SetFileAttributesA GetTempFileNameA")
      .replaceAll("file_name_AtoW(", "guest_process_file_name_AtoW("),
    kernelbase("volume","GetDiskFreeSpaceExA GetVolumeInformationA")
      .replaceAll("file_name_AtoW(", "guest_process_file_name_AtoW("),
    kernelbase("process","SetEnvironmentVariableA")
      .replace("RtlCreateUnicodeStringFromAsciiz( &us_name, name );",
        "if (!RtlCreateUnicodeStringFromAsciiz( &us_name, name )) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }")
      .replace("RtlCreateUnicodeStringFromAsciiz( &us_value, value );",
        "if (!RtlCreateUnicodeStringFromAsciiz( &us_value, value )) { RtlFreeUnicodeString(&us_name); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }"),
    wineFunction(join(wine,"dlls/kernel32/path.c"),"MoveFileWithProgressA")
      .replace(/MoveFileWithProgressA\([^]*?DWORD flag \)/, "MoveFileExA( LPCSTR source, LPCSTR dest, DWORD flag )")
      .replaceAll("FILE_name_AtoW(", "guest_process_file_name_AtoW(")
      .replace("MoveFileWithProgressW( sourceW, destW, fnProgress, param, flag )","MoveFileExW( sourceW, destW, flag )"),
    wineFunction(join(wine,"dlls/kernel32/module.c"),"SetDllDirectoryA")
      .replace("FILE_name_AtoW(", "guest_process_file_name_AtoW("),
    ...["GetDllDirectoryW","GetDllDirectoryA"].map(name=>
      wineFunction(join(wine,"dlls/kernel32/module.c"),name)
        .replace("LdrGetDllDirectory(", "guest_get_dll_directory(")
        .replaceAll("FILE_name_WtoA(", "file_name_WtoA(")),
    ...["CreateWaitableTimerExA","CreateWaitableTimerA","CreateSemaphoreExA","CreateSemaphoreA",
        "OpenSemaphoreA","OpenMutexA"].map(name=>
      wineFunction(join(wine,"dlls/kernel32/sync.c"),name)),
    kernelbase("process","CreateProcessInternalA")
      .replace("CreateProcessInternalA( HANDLE token, ", "CreateProcessA( ")
      .replace("PROCESS_INFORMATION *info, HANDLE *new_token )", "PROCESS_INFORMATION *info )")
      .replace("STARTUPINFOEXW infoW;", "STARTUPINFOW infoW;")
      .replace("    desktopW.Buffer = NULL;",
        "    if (!startup_info || !info) { SetLastError( ERROR_INVALID_PARAMETER ); return FALSE; }\n" +
        "    if (flags & EXTENDED_STARTUPINFO_PRESENT) { SetLastError( ERROR_NOT_SUPPORTED ); return FALSE; }\n" +
        "    desktopW.Buffer = NULL;")
      .replaceAll("file_name_AtoW(", "guest_process_file_name_AtoW(")
      .replace("    if (startup_info->lpDesktop) RtlCreateUnicodeStringFromAsciiz( &desktopW, startup_info->lpDesktop );",
        "    if (startup_info->lpDesktop && !RtlCreateUnicodeStringFromAsciiz( &desktopW, startup_info->lpDesktop ))\n" +
        "    { SetLastError( ERROR_NOT_ENOUGH_MEMORY ); goto done; }")
      .replace("    if (startup_info->lpTitle) RtlCreateUnicodeStringFromAsciiz( &titleW, startup_info->lpTitle );",
        "    if (startup_info->lpTitle && !RtlCreateUnicodeStringFromAsciiz( &titleW, startup_info->lpTitle ))\n" +
        "    { SetLastError( ERROR_NOT_ENOUGH_MEMORY ); goto done; }")
      .replace("    memcpy( &infoW.StartupInfo, startup_info, sizeof(infoW.StartupInfo) );",
        "    registry_copy( &infoW, startup_info, sizeof(infoW) );")
      .replaceAll("infoW.StartupInfo.", "infoW.")
      // The same guest launcher applies the original flags and inheritance choice.
      .replace(/    if \(flags & EXTENDED_STARTUPINFO_PRESENT\)\n[\s\S]*?(?=done:)/,
        "    ret = CreateProcessW( app_nameW, cmd_lineW, process_attr, thread_attr, inherit,\n" +
        "                          flags, env, cur_dirW, &infoW, info );\n"),
    kernelbase("process","GetPriorityClass SetPriorityClass")
      .replace(/NtQueryInformationProcess\( process, ProcessPriorityClass,[\s\n]*&priority, sizeof\(priority\), NULL \)/,
        "guest_query_process_priority( process, &priority )")
      .replace("NtSetInformationProcess( process, ProcessPriorityClass, &ppc, sizeof(ppc) )",
        "guest_set_process_priority( process, ppc.PriorityClass )"),
    kernelbase("debug","GetProcessMemoryInfo")
      .replace("GetProcessMemoryInfo(", "K32GetProcessMemoryInfo(")
      .replace("    if (!set_ntstatus( NtQueryInformationProcess( process, ProcessVmCounters, &vmc, sizeof(vmc), NULL )))",
        "    if (!pmc) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }\n" +
        "    if (!set_ntstatus( guest_query_process_memory( process, &vmc ) ))")
      .replace("    pmc->cb = sizeof(PROCESS_MEMORY_COUNTERS);",
        "    pmc->cb = count >= sizeof(struct process_memory_counters_ex) ? sizeof(struct process_memory_counters_ex) : sizeof(*pmc);")
      .replace("    return TRUE;",
        "    if (pmc->cb == sizeof(struct process_memory_counters_ex))\n" +
        "        ((struct process_memory_counters_ex *)pmc)->private_usage = vmc.PagefileUsage;\n" +
        "    return TRUE;"),
    wineFunction(join(wine,"dlls/ntdll/time.c"),"RtlQueryUnbiasedInterruptTime")
      .replace("WINAPI RtlQueryUnbiasedInterruptTime(", "WINAPI QueryUnbiasedInterruptTime(")
      .replace("    ULONG high, low;\n\n", "")
      .replace(/    do\n    \{[\s\S]*?(?=    return TRUE;)/,
        "    /* Guest elapsed ticks use the shared monotonic process counter. */\n" +
        "    *time = GetTickCount64() * 10000;\n"),
    kernelbase("file", "NeedCurrentDirectoryForExePathW").replace("wcschr(", "guest_volume_chr("),
    kernelbase("process","IsProcessInJob"),
    ...["CreateJobObjectW","CreateJobObjectA","OpenJobObjectW","OpenJobObjectA","AssignProcessToJobObject",
        "TerminateJobObject","SetInformationJobObject","QueryInformationJobObject"]
      .map(name=>wineFunction(join(wine,"dlls/kernel32/sync.c"),name).replace("HANDLE ret;","HANDLE ret = NULL;")),
    kernelbase("locale","compare_tzdate daylight_lt_std get_timezone_id TzSpecificLocalTimeToSystemTime SystemTimeToTzSpecificLocalTime")
      .replaceAll("RtlQueryTimeZoneInformation( (RTL_TIME_ZONE_INFORMATION *)&tzinfo );",
        "if (GetTimeZoneInformation( &tzinfo )==TIME_ZONE_ID_INVALID) return FALSE;"),
    // Decode the FAT bitfields in Wine, then use the same leap-day
    // validation as the guest's SystemTimeToFileTime.
    wineFunction(join(wine,"dlls/kernel32/file.c"),"DosDateTimeToFileTime")
      .replace("TIME_FIELDS fields;\n    LARGE_INTEGER time;","SYSTEMTIME fields={0};")
      .replaceAll("fields.","fields.w")
      .replace(/    if \(!RtlTimeFieldsToTime[\s\S]*?return TRUE;/, "    return SystemTimeToFileTime(&fields,ft);"),
    kernelbase("file","LocalFileTimeToFileTime").replace("RtlLocalTimeToSystemTime(", "guest_local_time_to_system("),
    kernelbase("file", "FileTimeToLocalFileTime")
      .replace("return set_ntstatus( RtlSystemTimeToLocalTime(", "guest_system_time_to_local(")
      .replace("local ));","local ); return TRUE;"),
    kernelbase("file", "GetLocalTime")
      .replace("NtQuerySystemTime( &ft );", "if (NtQuerySystemTime( &ft )) return;")
      .replace("RtlSystemTimeToLocalTime(", "guest_system_time_to_local("),
    kernelbase("locale", "GetUserDefaultUILanguage")
      .replace("RtlpQueryDefaultUILanguage( &lang, FALSE )", "guest_query_ui_language( &lang )"),
    section("dlls/ntdll/sec.c","NTSTATUS WINAPI RtlConvertSidToUnicodeString(","\n}")
      .replace("NTSTATUS WINAPI RtlConvertSidToUnicodeString", "static NTSTATUS guest_sid_string")
      .replace("2 + 10 + 10 + 10 * SID_MAX_SUB_AUTHORITIES", "2 + 11 + 11 + 11 * SID_MAX_SUB_AUTHORITIES")
      .replaceAll('swprintf( p, ARRAY_SIZE(buffer) - (p - buffer), L"-%u",', "guest_sid_field( p,")
      .replace("len = (p + 1 - buffer)", "*p = 0;\n    len = (p + 1 - buffer)")
      .replaceAll("RtlAllocateHeap(", "HeapAlloc("),
    section("dlls/ntdll/reg.c","NTSTATUS WINAPI RtlFormatCurrentUserKeyPath(","\n}")
      .replace("RtlFormatCurrentUserKeyPath(", "ExecuteRtlFormatCurrentUserKeyPath(")
      .replace("NtQueryInformationToken(GetCurrentThreadEffectiveToken(), TokenUser,", "guest_effective_user(")
      .replaceAll("RtlConvertSidToUnicodeString(", "guest_sid_string(")
      .replaceAll("RtlAllocateHeap(", "HeapAlloc("),
    kernelbase("security", "OpenProcessToken GetTokenInformation")
      .replace("WINAPI OpenProcessToken(", "WINAPI execute_OpenProcessToken(")
      .replace("WINAPI GetTokenInformation(", "WINAPI execute_GetTokenInformation("),
    kernelbase("security","ImpersonateAnonymousToken")
      .replace("WINAPI ImpersonateAnonymousToken(", "WINAPI execute_ImpersonateAnonymousToken("),
    kernelbase("security", "OpenThreadToken SetThreadToken RevertToSelf")
      .replace("WINAPI OpenThreadToken(", "WINAPI execute_OpenThreadToken(")
      .replace("BOOL WINAPI SetThreadToken(", "BOOL WINAPI guest_SetThreadToken(")
      .replace("return SetThreadToken(", "return guest_SetThreadToken(")
      .replace("WINAPI RevertToSelf(", "WINAPI execute_RevertToSelf("),
    section("dlls/ntdll/sec.c","NTSTATUS WINAPI\nRtlAdjustPrivilege(","\n}")
      .replace("RtlAdjustPrivilege(", "execute_RtlAdjustPrivilege("),
    kernelbase("security","CreateRestrictedToken SetTokenInformation AdjustTokenPrivileges")
      .replace(/WINAPI (CreateRestrictedToken|SetTokenInformation|AdjustTokenPrivileges)\(/g,"WINAPI execute_$1("),
    section("dlls/ntdll/sec.c","void WINAPI RtlMapGenericMask(","\n}")
      .replace("RtlMapGenericMask(", "execute_MapGenericMask("),
    ...["AreAllAccessesGranted","AreAnyAccessesGranted"].map(name =>
      section("dlls/ntdll/sec.c","BOOLEAN WINAPI Rtl"+name+"(","\n}")
        .replace("BOOLEAN WINAPI Rtl"+name+"(", "BOOL WINAPI execute_"+name+"(")),
    wineFunction(join(wine,"dlls/ntdll/version.c"),"RtlGetNtProductType")
      .replace("RtlGetNtProductType(", "execute_RtlGetNtProductType(")
      .replace("current_version->wProductType", "VER_NT_WORKSTATION"),
    kernelbase("security","AddAccessDeniedAce")
      .replace("WINAPI AddAccessDeniedAce(", "WINAPI execute_AddAccessDeniedAce(")
      .replace("RtlAddAccessDeniedAce( acl, rev,", "RtlAddAccessDeniedAceEx( acl, rev, 0,"),
    section("dlls/ntdll/sec.c","NTSTATUS WINAPI\nRtlImpersonateSelf(","\n}")
      .replace("NTSTATUS WINAPI\nRtlImpersonateSelf","NTSTATUS WINAPI execute_RtlImpersonateSelf")
      .replace("NtCurrentProcess()", "GetCurrentProcess()")
      .replace("    if (Status != STATUS_SUCCESS)\n        return Status;\n\n    Status = NtSetInformationThread",
        "    if (Status != STATUS_SUCCESS)\n    {\n        NtClose(ProcessToken);\n        return Status;\n    }\n\n    Status = NtSetInformationThread"),
    kernelbase("security", "DuplicateTokenEx DuplicateToken ImpersonateLoggedOnUser ImpersonateSelf PrivilegeCheck")
      .replace(/\b(DuplicateTokenEx|DuplicateToken|ImpersonateLoggedOnUser|ImpersonateSelf|PrivilegeCheck)\(/g,"execute_$1(")
      .replaceAll("GetTokenInformation(", "execute_GetTokenInformation(")
      .replaceAll("SetThreadToken(", "guest_SetThreadToken(")
      .replace("RtlImpersonateSelf(", "execute_RtlImpersonateSelf(")
      .replace(/    static BOOL warn = TRUE;[\s\S]*?    if \(!execute_GetTokenInformation/, "\n    if (!execute_GetTokenInformation")
      .replace("    else ret = guest_SetThreadToken( NULL, token );", [
        "    else",
        "    {",
        "        SECURITY_IMPERSONATION_LEVEL level;",
        "        if (!execute_GetTokenInformation(token, TokenImpersonationLevel, &level, sizeof(level), &size)) return FALSE;",
        "        if (level < SecurityImpersonation) { SetLastError(ERROR_BAD_IMPERSONATION_LEVEL); return FALSE; }",
        "        ret = guest_SetThreadToken(NULL,token);",
        "    }",
      ].join("\n")),
    kernelbase("security","AddAce GetAclInformation DeleteAce GetSidIdentifierAuthority AddAccessAllowedAceEx GetAce GetSecurityDescriptorDacl")
      .replace(/WINAPI (\w+) *\(/g,"WINAPI execute_$1(")
      .replace("    *dacl_present = present;", "    if (!ret) return FALSE;\n    *dacl_present = present;")
      .replace("    *dacl_defaulted = defaulted;", "    if (dacl_defaulted) *dacl_defaulted = defaulted;"),
    kernelbase("security","GetSecurityDescriptorControl GetSecurityDescriptorGroup GetSecurityDescriptorSacl IsValidAcl IsValidSecurityDescriptor")
      .replace(/WINAPI (\w+) *\(/g,"WINAPI execute_$1(")
      .replace("    *group_defaulted = defaulted;", "    if (ret && group_defaulted) *group_defaulted = defaulted;")
      .replace("    *sacl_present = present;", "    if (!ret) return FALSE;\n    *sacl_present = present;")
      .replace("    *sacl_defaulted = defaulted;", "    if (sacl_defaulted) *sacl_defaulted = defaulted;"),
    kernelbase("security","InitializeAcl AddAccessAllowedAce InitializeSid InitializeSecurityDescriptor " +
      "SetSecurityDescriptorDacl SetSecurityDescriptorSacl AddMandatoryAce")
      .replace(/WINAPI (\w+) *\(/g,"WINAPI execute_$1("),
    kernelbase("security", "EqualSid IsValidSid GetLengthSid CopySid GetSecurityDescriptorOwner")
      // Native NTDLL returns BOOLEAN in AL. Wine declares a full BOOL.
      .replace("BOOL ret = RtlEqualSid(", "BOOL ret = (BOOLEAN)RtlEqualSid(")
      .replace("    *owner_defaulted = defaulted;", "    if (ret && owner_defaulted) *owner_defaulted = defaulted;")
      .replace(/WINAPI (EqualSid|IsValidSid|GetLengthSid|CopySid|GetSecurityDescriptorOwner)\(/g,"WINAPI execute_$1("),
    section("dlls/kernelbase/security.c","typedef struct _MAX_SID","DOMAIN_ALIAS_RID_RAS_SERVERS },\n};")
      // WinBuiltinDefaultSystemManagedGroupSid (S-1-5-32-581) predates its Wine header entry.
      .replace("    { WinNullSid,",
        "    { 111, { SID_REVISION, 2, { SECURITY_NT_AUTHORITY }, { SECURITY_BUILTIN_DOMAIN_RID, 581 } } },\n    { WinNullSid,"),
    kernelbase("security", "GetSidLengthRequired GetSidSubAuthority GetSidSubAuthorityCount " +
      "AllocateAndInitializeSid FreeSid CreateWellKnownSid IsWellKnownSid")
      .replace(/\b(GetSidLengthRequired|GetSidSubAuthority|GetSidSubAuthorityCount|AllocateAndInitializeSid|FreeSid|CreateWellKnownSid|IsWellKnownSid|IsValidSid|EqualSid)\(/g,
        "execute_$1(")
      .replaceAll("CopyMemory(", "registry_copy("),
    ...["lstrcpynA","lstrcpynW"].map(name=>kernelbase("string","KERNELBASE_"+name)
      .replace("KERNELBASE_"+name+"(", name+"(")
      .replace("__TRY", "if (!n || (src && dst))")
      .replace("__EXCEPT_PAGE_FAULT","else")
      .replace("__ENDTRY","")),
    kernelbase("security", "IsTokenRestricted")
      .replace("WINAPI IsTokenRestricted(", "WINAPI execute_IsTokenRestricted("),
    kernelbase("security", "CheckTokenMembership")
      .replace(/\b(CheckTokenMembership|OpenThreadToken|OpenProcessToken|DuplicateTokenEx|EqualSid|GetTokenInformation)\(/g,
        "execute_$1("),
    kernelbase("debug", "IsDebuggerPresent"),
    kernelbase("debug", "CheckRemoteDebuggerPresent").replace("NtQueryInformationProcess(", "execute_query_process("),
    // No crash collector is attached to the guest. Wine reports E_NOTIMPL.
    ...["WerRegisterMemoryBlock","WerUnregisterMemoryBlock"].map(name =>
      section("dlls/kernelbase/debug.c", "HRESULT WINAPI /* DECLSPEC_HOTPATCH */ " + name + "(", "\n}")),
    section("dlls/kernelbase/file.c","const WCHAR system_dir[] =", ";"),
    kernelbase("file","copy_filename GetSystemDirectoryW GetSystemWindowsDirectoryW")
      .replace("lstrlenW(", "guest_wide_length(")
      .replace("lstrcpyW(", "guest_version_wide_copy("),
    `static DWORD copy_filename_WtoA(const WCHAR *name, char *output, DWORD capacity)
{
    const int needed=WideCharToMultiByte(CP_ACP,0,name,-1,NULL,0,NULL,NULL);
    if (!needed || !output || capacity < (DWORD)needed) return needed;
    return WideCharToMultiByte(CP_ACP,0,name,-1,output,needed,NULL,NULL) ? needed-1 : 0;
}`,
    kernelbase("file","GetCurrentDirectoryA")
      .replace("RtlGetCurrentDirectory_U( sizeof(bufferW), bufferW )","GetCurrentDirectoryW( MAX_PATH, bufferW )")
      .replace("ret > sizeof(bufferW)", "ret >= MAX_PATH"),
    kernelbase("file","GetTempPathA"),
    kernelbase("file","GetWindowsDirectoryA").replace("windows_dir","((KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->NtSystemRoot"),
    kernelbase("volume","GetDiskFreeSpaceA")
      .replace("return GetDiskFreeSpaceW(", "BOOL ret=GetDiskFreeSpaceW(")
      .replace("free_clusters, total_clusters );","free_clusters, total_clusters );\n    if (rootW) HeapFree(GetProcessHeap(),0,rootW);\n    return ret;"),
    kernelbase("file", "get_machine_wow64_dir GetSystemDirectoryA GetSystemWow64Directory2A GetSystemWow64Directory2W")
      .replace(/    return dir \? (copy_filename(?:_WtoA)?\( dir, path, count \)) : 0;/g,
        "    if (!dir) { SetLastError( ERROR_BAD_ARGUMENTS ); return 0; }\n    return $1;"),
    ...["A","W"].map(suffix =>
      section("dlls/kernelbase/file.c","UINT WINAPI /* DECLSPEC_HOTPATCH */ GetSystemWow64Directory"+suffix+"(", "\n}")
        // KernelBase always runs in the guest's native AMD64 image.
        .replace("!is_win64 && !is_wow64","FALSE")),
    kernelbase("file","GetFinalPathNameByHandleA")
      .replace("    len = GetFinalPathNameByHandleW", "    if (!path && count) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }\n    len = GetFinalPathNameByHandleW")
      // A short buffer needs the byte count including the terminator.
      .replace("    if (count < len)", "    if (!len || count < len)")
      .replace("        return len - 1;", "        return len;"),
    kernelbase("file","GetFullPathNameA")
      .replace("    if (!ret) return 0;", "    HeapFree(GetProcessHeap(),0,nameW);\n    if (!ret) return 0;")
      .replace("file_name_WtoA( bufferW, lastpartW - bufferW, NULL, 0 )",
        "WideCharToMultiByte(CP_ACP,0,bufferW,lastpartW-bufferW,NULL,0,NULL,NULL)"),
    section("dlls/kernelbase/debug.c","struct module_push\n{","\n};"),
    kernelbase("debug","module_push EnumProcesses")
      .replace("EnumProcesses(", "K32EnumProcesses(")
      .replace("    do\n", "    if (!used || (count && !ids)) return set_ntstatus(STATUS_ACCESS_VIOLATION);\n    do\n")
      .replace("        HeapFree( GetProcessHeap(), 0, buf );", "        if (buf) HeapFree( GetProcessHeap(), 0, buf );"),
    '#include "kernelbase-psapi.h"',
    kernelbase("debug","EnumProcessModules GetModuleBaseNameA")
      .replace(/\b(EnumProcessModules(?:Ex)?|GetModuleBaseName[AW])\(/g,"K32$1("),
    kernelbase("debug","GetModuleFileNameExA")
      .replace("GetModuleFileNameExA(", "K32GetModuleFileNameExA(")
      .replace("GetModuleFileNameExW(", "K32GetModuleFileNameExW(")
      .replace("else if (len < size) len = strlen( name );", "else if (len < size) for (len=0; name[len]; ++len) {}"),
    kernelbase("debug", "GetModuleInformation")
      .replace("WINAPI GetModuleInformation(", "WINAPI K32GetModuleInformation(")
      .replace("BOOL wow64, found = FALSE;", "")
      .replace(/    if \(!IsWow64Process[\s\S]*?    if \(!found\)\n/, ""),
    version,
  ].join("\n\n"));
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-fno-builtin", "-fno-stack-protector", "-Werror", "-I", join(wine, "include"),
    "-iquote", ".", "-iquote", here,
    "-c", join(import.meta.dirname, "kernelbase-apis.c"), "-o", "kernelbase-apis.obj");
  writeKernelbaseLocale(wine,work,wineFunction,section);
  const packageSource=join(wine,"dlls/kernelbase/version.c");
  const packageText=readText(packageSource);
  const packageArchStart=packageText.lastIndexOf("static const struct",indexOf(packageText,"arch_names[]"));
  writeFileSync(join(work,"wine-package-full-name.inc"),[
    packageText.slice(0,indexOf(packageText,"#include")),
    packageText.slice(packageArchStart,indexOf(packageText,"static UINT32 processor_arch_from_string",packageArchStart))
      .replace("    {PROCESSOR_ARCHITECTURE_UNKNOWN,", "    {PROCESSOR_ARCHITECTURE_IA32_ON_ARM64,    L\"x86a64\"},\n"+
        "    {PROCESSOR_ARCHITECTURE_UNKNOWN,"),
    wineFunction(packageSource,"processor_arch_from_string"),
    // Validate the process or impersonation token before using the desktop
    // policy returned by Wine. The windowing helper's trace state is unused.
    ["AppPolicyGetThreadInitializationType","AppPolicyGetProcessTerminationMethod",
     "AppPolicyGetMediaFoundationCodecLoading","AppPolicyGetShowDeveloperDiagnostic","AppPolicyGetWindowingModel"]
      .map(name=>
        kernelbase("main",name)
          .replace(/    static int once;[\s\S]*?FIXME\([^;]+;\n/,"")
          .replace("    if(policy)\n        *policy",
                   "    LONG status=check_policy_token(token,policy);\n    if (status) return status;\n    *policy"))
      .join("\n\n"),
    wineFunction(packageSource,"PackageIdFromFullName")
      .replace(/    if \(flags\)\n[^\n]+\n\n/,"")
      .replace("if (!full_name || !buffer_length)",
        "if (!buffer_length || !valid_full_package_name(full_name,FALSE) || (flags && flags != PACKAGE_INFORMATION_FULL))")
      .replace("    name = full_name;", "    if (flags) return ERROR_NOT_SUPPORTED;\n\n    name = full_name;"),
  ].join("\n\n"));
  runZig("cc","-target","x86_64-windows-gnu","-c","kernelbase-locale-data.s","-o","kernelbase-locale-data.obj");
  runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-I",join(wine,"include"),"-iquote",".","-iquote",here,
    "-c",join(here,"kernelbase-locale.c"),"-o","kernelbase-locale.obj");
  writeFileSync(join(work,"wine-find-mask.inc"),
    wineFunction(join(wine,"dlls/kernelbase/file.c"),"fixup_mask").replace("lstrlenW(", "wide_length("));
  const wineThreadpool=join(wine,"dlls/ntdll/threadpool.c");
  writeFileSync(join(work,"wine-threadpool-timer.inc"), [
    wineFunction(wineThreadpool,"submit_expired_timers"),
    wineFunction(wineThreadpool,"get_next_timeout"),
    wineFunction(wineThreadpool,"tp_set_timer")
      .replace("LONG period, LONG window_length", "DWORD period, DWORD window_length")
      .replace("tp_set_timer(", "tp_set_timer_locked(")
      .replace("    RtlEnterCriticalSection( &timerqueue.cs );", "")
      .replaceAll("NtQueryPerformanceCounter( &rel_now, NULL )", "rel_now.QuadPart = relative_timer_clock()")
      .replace("    assert( this->u.timer.timer_initialized );", "    if (this->shutdown) return FALSE;")
      .replace("timestamp = rel_now.QuadPart - timeout->QuadPart;", "timestamp = (ULONGLONG)rel_now.QuadPart - (ULONGLONG)timeout->QuadPart;")
      .replace("    RtlLeaveCriticalSection( &timerqueue.cs );\n\n    if (submit_timer)\n       tp_object_submit( this, FALSE );", [
        "    if (submit_timer) tp_object_submit( this, FALSE );",
        "    update_timers(0);",
      ].join("\n")),
  ].join("\n\n"));
  runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-idirafter",join(wine,"include"),"-iquote",".",
    "-c",join(here,"kernelbase-threadpool-timer.c"),"-o","kernelbase-threadpool-timer.obj");
  const muiSource=join(wine,"dlls/kernelbase/locale.c");
  const muiMetadata=readText(muiSource);
  const muiStart=indexOf(muiMetadata,"#define MUI_SIGNATURE");
  const muiEnd=indexOf(muiMetadata,"\n};",muiStart)+3;
  writeFileSync(join(work,"wine-kernelbase-mui.inc"),muiMetadata.slice(muiStart,muiEnd)+"\n"+
    wineFunction(muiSource,"validate_mui_resource"));
  const resources=join(wine,"dlls/kernelbase/loader.c");
  writeFileSync(join(work,"wine-resource-enum.inc"),[
    wineFunction(resources,"EnumResourceTypesExW"),
    wineFunction(resources,"EnumResourceNamesExW"),
    wineFunction(resources,"EnumResourceNamesW"),
    wineFunction(join(wine,"dlls/kernel32/resource.c"),"EnumResourceTypesW"),
  ].join("\n"));
  const codepageCatalog = readdirSync(join(wine,"nls")).filter(name => /^c_\d+\.nls$/.test(name))
    .map(name => {
      /* These fields follow init_codepage_table in ntdll/locale_private.h. */
      const data = readFileSync(join(wine,"nls",name));
      const cp = Number(name.slice(2,-4));
      if (data.readUInt16LE(2)!==cp || data.readUInt16LE(0)<13)
        throw Error("Unexpected Wine code page header: " + name);
      return `    { .CodePage=${cp}, .MaximumCharacterSize=${data.readUInt16LE(4)}, ` +
        `.DefaultChar=${data.readUInt16LE(6)}, .LeadByte={${Array.from(data.subarray(14,26)).join(",")}} },`;
    });
  writeFileSync(join(work,"wine-kernelbase-codepage.inc"),[
    "static const CPTABLEINFO codepage_catalog[] = {",
    ...codepageCatalog,
    "};",
    wineFunction(muiSource,"GetCPInfo"),
    wineFunction(muiSource,"IsValidCodePage"),
    wineFunction(muiSource,"is_private_use_area_char"),
    wineFunction(muiSource,"check_invalid_chars"),
    wineFunction(muiSource,"mbstowcs_utf8"),
    wineFunction(muiSource,"wcstombs_utf8"),
    ...["wcstombs_sbcs","wcstombs_dbcs","is_valid_sbcs_mapping","is_valid_dbcs_mapping",
        "wcstombs_sbcs_slow","wcstombs_dbcs_slow","wcstombs_codepage"].map(name =>
      // WC_COMPOSITECHECK is rejected at the entry point, before these helpers.
      wineFunction(muiSource,name).replaceAll("compose_chars( src[0], src[1] )","0")),
  ].join("\n"));
  const regionalPages = [[932, 0x0411], [949, 0x0412], [936, 0x0804], [950, 0x0404]];
  // System ACP and thread locale can refer to different NLS tables.
  const conversions = [...regionalPages.map(([cp])=>cp), 1252].map(cp=>{
    const words=readWords(readFileSync(join(wine, `nls/c_${cp}.nls`)));
    return `case ${cp}: { static USHORT table[]={${Array.from(words,String).join(",")}}; return table; }`;
  });
  for (const [cp, lang] of regionalPages) {
    writeFileSync(
      join(work, "nls.inc"),
      privateTypes.slice(start, end) +
        `\n#define ANSI_CP ${cp}\n#define RESOURCE_LANG ${lang}\n` +
        "static USHORT *conversion_table(UINT page) { switch(page) {\n" +
        conversions.join("\n") + "\n} return NULL; }\nstatic USHORT upper[]={" +
        Array.from(upper, String).join(",") +
        "};",
    );
    library(
      "kernelbase",
      [
        ["kernelbase/string.c", "CharLowerBuffW CharLowerW CharPrevW"],
        ["kernelbase/volume.c", "GetLogicalDriveStringsW"],
        ["ntdll/locale.c", "casemap"],
        ["ntdll/unix/file.c", "is_wildcard"],
        ["ntdll/version.c", "VerSetConditionMask"],
        ["kernelbase/security.c", "AllocateLocallyUniqueId"],
        ["kernelbase/main.c", "QISearch"],
        ["advapi32/registry.c", "RegQueryMultipleValuesW"],
        [
          "ntdll/locale_private.h",
          "init_codepage_table cp_mbstowcs_size cp_mbstowcs cp_wcstombs_size cp_wcstombs",
        ],
        ["ntdll/loader.c", "RtlImageRvaToSection RtlImageRvaToVa RtlImageDirectoryEntryToData"],
        ["ntdll/resource.c", "find_first_entry find_entry_by_id find_entry_by_name find_entry"],
        ["kernel32/resource.c", "FindResourceA"],
        ["kernel32/heap.c", "GlobalMemoryStatus"],
        ["kernelbase/path.c", "PathFileExistsA PathFileExistsW"],
        ["kernelbase/file.c", "GetFileSize"],
        ["kernelbase/sync.c", "WaitOnAddress"],
        ["kernelbase/loader.c", "FindResourceW SizeofResource LockResource FreeResource LoadResource"],
      ],
      ["guest-gui.obj", softwareRaiseObject, "kernelbase-std-handle.obj", "kernelbase-apis.obj",
       "kernelbase-locale.obj","kernelbase-locale-data.obj","kernelbase-threadpool-timer.obj",
       "kernel32.lib", "ntdll.lib", "advapi32.lib"],
      cp === 932 ? "kernelbase" : "kernelbase-" + cp,
    );
  }
  const charsetSource = "dlls/gdi32/text.c";
  // Keep Wine's DC attribute copies, transforms, level selection and stack
  // management. Compact DCs store the bitmap in their browser device.
  // Wine GDI32 implements Uniscribe, including the Unicode tables, bidi
  // algorithm, line breaking, itemization, syllables and OpenType shaping.
  const uspDir=join(wine,"dlls/gdi32/uniscribe");
  const uniscribe=name=>readText(join(uspDir,name)).replaceAll("\r","")
    .replace(/^#include .+$/gm,"").replace(/^WINE_DEFAULT_DEBUG_CHANNEL.+$/gm,"");
  const usp=uniscribe("usp10.c").replace(
    section("dlls/gdi32/uniscribe/usp10.c","static CRITICAL_SECTION cs_script_cache;",
      "static CRITICAL_SECTION cs_script_cache = { &cs_script_cache_dbg, -1, 0, 0, 0, 0 };"),
    "static CRITICAL_SECTION cs_script_cache = { .LockCount = -1 };");
  const fallback=wineFunction(join(uspDir,"usp10.c"),"find_fallback_font").replaceAll("\r","");
  writeFileSync(join(work,"wine-gdi-scripts.inc"),[
    // Avoid pulling the UCRT into a GDI-only process.
    ...["compare_wrapper","swap","small_sort","quick_sort","qsort_s","qsort","bsearch_s","bsearch"]
      .map(n=>wineFunction(join(wine,"dlls/ntdll/misc.c"),n)),
    ...["memcmp","memmove"].map(n=>wineFunction(join(wine,"dlls/ntdll/string.c"),n)),
    wineFunction(join(wine,"dlls/msvcrt/wcs.c"),"wcschr"),
    uniscribe("usp10_internal.h"),
    ...["bracket","direction","linebreak","mirror","bidi","breaking","shaping","indic",
        "indicsyllable","opentype","shape"].map(n=>uniscribe(n+".c")
          .replace("extern scriptData scriptInformation","extern const scriptData scriptInformation")),
    usp.replace(fallback,`static void find_fallback_font(enum usp10_script scriptid,WCHAR *name)
    {
        if (!script_fallback(scriptInformation[scriptid].scriptTag,name))
            region_memcpy(name,scriptInformation[scriptid].fallbackFont,LF_FACESIZE*sizeof(WCHAR));
    }`),
  ].join("\n"));
  const mapping=join(wine,"dlls/win32u/mapping.c");
  writeFileSync(join(work,"wine-world-transform.inc"),[
    readText(mapping).split("#include")[0],
    wineFunction(mapping,"combine_transform"),
    wineFunction(mapping,"NtGdiModifyWorldTransform").replace("        if (ret) DC_UpdateXforms( dc );",""),
  ].join("\n"));
  const painting="dlls/win32u/painting.c";
  const paintSource=join(wine,painting);
  const fontSource=join(wine,"dlls/gdi32/text.c");
  writeFileSync(join(work,"wine-gdi-shapes.inc"),[
    readText(paintSource).split("#include")[0],
    section(painting,"#define BEZIERSHIFTBITS","static BOOL BezierCheck").split("static BOOL BezierCheck")[0],
    wineFunction(paintSource,"BezierCheck"),
    wineFunction(paintSource,"GDI_InternalBezier")
      .replace("if(*nPtsOut == *dwOut)", "if (!*PtsOut) return;\n    if(*nPtsOut == *dwOut)")
      .replace("*PtsOut = realloc( *PtsOut, *dwOut * sizeof(POINT) );",
        "POINT *p = HeapReAlloc(GetProcessHeap(),0,*PtsOut,*dwOut*sizeof(POINT));\n"+
        "        if (!p) { free(*PtsOut); *PtsOut=NULL; return; }\n        *PtsOut=p;"),
    wineFunction(paintSource,"GDI_Bezier")
      .replace("memcpy(", "region_memcpy("),
    wineFunction(fontSource,"logfont_AtoW").replace("strnlen(", "bounded_face_length(")
      .replace("memcpy(", "region_memcpy("),
    ...["CreateFontIndirectA","CreateFontA","CreateFontW","GetTextExtentPointA","GetTextExtentPointW"]
      .map(name=>wineFunction(fontSource,name)
      .replaceAll("ARRAY_SIZE","ARRAYSIZE")),
    wineFunction(fontSource,"text_mbtowc")
      .replace("GdiGetCodePage( hdc )", "font_text_codepage(hdc,str,count)")
      .replace("if (count == -1) count = strlen( str );","if (count < 0 || (count && !str)) return NULL;")
      .replace("lenW * sizeof(WCHAR) );", "(lenW + 1ull) * sizeof(WCHAR) );\n    if (!strW) return NULL;"),
    wineFunction(fontSource,"TextOutA"),
    wineFunction(fontSource,"text_metric_WtoA"),
    ...["text_metric_ex_WtoA","logfont_WtoA","logfontex_WtoA"]
      .map(name=>wineFunction(fontSource,name).replaceAll("memcpy(", "region_memcpy(")),
    section("dlls/gdi32/text.c","struct enum_proc_paramsWtoA\n{","\n};"),
    wineFunction(fontSource,"enum_proc_WtoA")
      .replace("lfA;","lfA={0};").replace("tmA;","tmA={0};"),
    wineFunction(fontSource,"EnumFontFamiliesExA").replace("    if (lf)",
      "    if (!efproc) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }\n    if (lf)"),
    wineFunction(fontSource,"GetTextFaceA")
      .replace("    WCHAR *nameW = HeapAlloc( GetProcessHeap(), 0, res * sizeof(WCHAR) );",
        "    WCHAR nameW[LF_FACESIZE];\n    if (!res || res>LF_FACESIZE || (name && count<=0)) return 0;")
      .replace("    HeapFree( GetProcessHeap(), 0, nameW );",""),
    wineFunction(fontSource,"GetTextMetricsA").replace("if (!GetTextMetricsW", "if (!metrics || !GetTextMetricsW"),
    wineFunction(fontSource,"GetFontLanguageInfo")
      .replace("NtGdiGetTextCharsetInfo(", "GetTextCharsetInfo(")
      .replace("NtGdiGetKerningPairs( hdc, 0, NULL )", "font_has_kerning( hdc )"),
  ].join("\n"));
  // The compact path can place simple scripts directly. Reject complex
  // reordering until the Uniscribe bidi driver is available.
  const placement=wineFunction(fontSource,"GetCharacterPlacementW");
  const bidi=indexOf(placement,"        BIDI_Reorder(");
  writeFileSync(join(work,"wine-character-placement.inc"),[
    readText(fontSource).split("#include")[0],
    (placement.slice(0,bidi)+"        return 0;\n"+placement.slice(indexOf(placement,"    }\n\n    if (flags & GCP_USEKERNING)")))
      .replace("if (!count)", "if (count<=0 || !str)")
      .replace("if (!result)", "if (!result || !result->nGlyphs)")
      .replace("if (!(flags & GCP_REORDER))", "if (!(flags & GCP_REORDER) || ScriptIsComplex(str,count,SIC_COMPLEX)==S_FALSE)")
      .replace("memcpy(", "region_memcpy(")
      .replace("NtGdiGetGlyphIndicesW(", "GetGlyphIndicesW(")
      .replace("SetLastError(", "RtlSetLastWin32Error("),
    wineFunction(fontSource,"GetCharacterPlacementA")
      .replace("strW = text_mbtowc", "if (count<=0 || !str) return 0;\n    strW = text_mbtowc")
      .replace("if (!result)", "if (!strW) return 0;\n    if (!result)")
      .replace("memcpy(", "region_memcpy(")
      .replace("sizeof(WCHAR) * countW );", "sizeof(WCHAR) * countW );\n    if (result->lpOutString && !resultsW.lpOutString) { free(strW); return 0; }")
      .replace("if (result->lpOutString)\n        WideCharToMultiByte", "if (ret && result->lpOutString && resultsW.nGlyphs)\n        WideCharToMultiByte")
      .replace("0, resultsW.lpOutString, countW,", "0, resultsW.lpOutString, resultsW.nGlyphs,"),
  ].join("\n"));
  const paletteSource=join(wine,"dlls/win32u/palette.c");
  writeFileSync(join(work,"wine-gdi-palette.inc"),[
    readText(paletteSource).split("#include")[0],
    wineFunction(join(wine,"dlls/win32u/dib.c"),"get_default_color_table"),
    wineFunction(paletteSource,"PALETTE_Init"),
    wineFunction(paletteSource,"NtGdiCreateHalftonePalette"),
  ].join("\n"));
  const dcSource=join(wine,"dlls/win32u/dc.c");
  const saveDC=wineFunction(dcSource,"NtGdiSaveDC");
  const restoreDC=wineFunction(dcSource,"NtGdiRestoreDC");
  writeFileSync(join(work,"wine-dc-state.inc"),[
    readText(dcSource).split("#include")[0],
    saveDC.slice(0,indexOf(saveDC,"    if (dc->hClipRgn)")),
    "    if (!save_device_state(newdc,dc)) { release_dc_ptr(dc); free_dc_state(newdc); return 0; }",
    saveDC.slice(indexOf(saveDC,"    newdc->saved_dc")),
    restoreDC.slice(0,indexOf(restoreDC,"    if (!PATH_RestorePath"))
      .replace("    update_dc( dc );","")
      .replace("abs(level) > dc->attr->save_level", "level > dc->attr->save_level || level < -dc->attr->save_level"),
    restoreDC.slice(indexOf(restoreDC,"    dc->attr->layout"),indexOf(restoreDC,"    if (dcs->hClipRgn)")),
    "    restore_device_state(dc,dcs);",
    restoreDC.slice(indexOf(restoreDC,"    dc->saved_dc  =")),
  ].join("\n"));
  writeFileSync(join(work,"wine-gdi-charset.inc"),[
    section(charsetSource,"static const CHARSETINFO charset_info[]","\n};"),
    wineFunction(join(wine,charsetSource),"TranslateCharsetInfo").replaceAll("ARRAY_SIZE","ARRAYSIZE"),
  ].join("\n\n"));
  // Keep the lazy GDI32 dispatch and format ranking from Wine. A DC's
  // backing store and the actual context are owned by our browser driver.
  const glDispatch=readText(join(wine,"dlls/gdi32/opengl.c"));
  writeFileSync(join(work,"wine-gdi-opengl.inc"),glDispatch.slice(indexOf(glDispatch,"static HMODULE opengl32;")));
  writeFileSync(join(work,"wine-wgl-format.inc"),
    wineFunction(join(wine,"dlls/opengl32/wgl.c"),"wglChoosePixelFormat")
      .replace("if (!NtGdiGetDCDword( hdc, NtGdiIsMemDC, &is_memdc )) is_memdc = 0;",
               "is_memdc = GetObjectType(hdc)==OBJ_MEMDC;"));
  const primitives=join(wine,"dlls/win32u/dibdrv/primitives.c");
  writeFileSync(join(work,"wine-gdi-images.inc"),[
    ...["get_gradient_hrect_vertices","get_gradient_vrect_vertices","get_gradient_triangle_vertices"]
      .map(name=>wineFunction(join(wine,"dlls/win32u/dibdrv/bitblt.c"),name)),
    wineFunction(join(wine,"dlls/win32u/dibdrv/dibdrv.h"),"edge_coord"),
    ...["triangle_coords","triangle_det","triangle_weights","gradient_triangle_8888","gradient_rgb_8888",
      "gradient_rect_8888","blend_color","blend_argb_constant_alpha","blend_argb_no_src_alpha",
      "blend_argb","blend_argb_alpha"]
      .map(name=>wineFunction(primitives,name)),
  ].join("\n"));
  // The compact DC computes transforms from live attributes. Its visible
  // rectangle is local to the window, and the desktop supplies the origin.
  writeFileSync(join(work,"wine-gdi-layout.inc"),[
    wineFunction(join(wine,"dlls/win32u/dc.c"),"NtGdiSetLayout")
      .replace("DC_UpdateXforms( dc );",""),
    wineFunction(join(wine,"dlls/win32u/clipping.c"),"NtGdiGetRandomRgn")
      .replace("iCode & ~(NTGDI_RGN_MIRROR_RTL | NTGDI_RGN_MONITOR_DPI)", "iCode")
      .replace("if (RtlGetCurrentPeb()->OSPlatformId != VER_PLATFORM_WIN32s)", "")
      .replace(/    \/\* Wine extension \*\/[\s\S]*$/, "    release_dc_ptr( dc );\n    return ret;\n}"),
  ].join("\n"));
  prepareEnhancedMetafiles(wine,work,wineFunction);
  const pathSource=join(wine,"dlls/win32u/path.c");
  const pathFn=name=>wineFunction(pathSource,name);
  writeFileSync(join(work,"wine-gdi-path.inc"),[
    section("dlls/win32u/path.c","#define NUM_ENTRIES_INITIAL","struct path_physdev")
      .split("struct path_physdev")[0],
    ...["free_gdi_path","alloc_gdi_path","copy_gdi_path"].map(pathFn),
    // Keep Wine's scatter/grow layout, with checked sizes on the guest heap.
    pathFn("PATH_ReserveEntries")
      .replace("int size;", "SIZE_T size;")
      .replace("assert(count>=0);","if (count<0 || count>INT_MAX/2) return FALSE;")
      .replace("path->allocated * 2","min(path->allocated,INT_MAX/4) * 2"),
    pathFn("PATH_AddEntry"),
    pathFn("add_points").replace("if (!PATH_ReserveEntries", "if (count>INT_MAX-path->count || !PATH_ReserveEntries"),
    ...["reverse_points","start_new_stroke","update_current_pos","close_figure","path_to_region",
      "PATH_AddFlatBezier","PATH_FlattenPath"].map(pathFn),
    pathFn("PATH_CheckCorners").replace("lp_to_dp( dc, corners, 2 );",
      "if (!map_point(dc,corners[0],corners,FALSE) || !map_point(dc,corners[1],corners+1,FALSE)) return FALSE;"),
    ...["pathdrv_Rectangle","pathdrv_RoundRect","pathdrv_Ellipse"].map(name=>pathFn(name)
      .replace("PHYSDEV dev","DC *dc")
      .replace(/    struct path_physdev \*physdev.*\n    DC \*dc.*\n/,"")
      .replaceAll("physdev->path","dc->path")
      .replace("pathdrv_Rectangle( dev,", "pathdrv_Rectangle( dc,")
      .replace("lp_to_dp( dc, (POINT *)&ellipse, 2 );",
        "if (!map_point(dc,ellipse[0],ellipse,FALSE) || !map_point(dc,ellipse[1],ellipse+1,FALSE)) return FALSE;")
      .replaceAll(/abs\( ellipse\[1\]\.(\w) - ellipse\[0\]\.\1 \)/g,"axis_distance(ellipse[1].$1,ellipse[0].$1)")),
    ...["NtGdiGetMiterLimit","NtGdiSetMiterLimit"].map(name=>wineFunction(join(wine,"dlls/win32u/dc.c"),name)),
  ].join("\n"));
  // Keep the DIB driver's integer rasterization separate from path.c's
  // Bezier control points. The compact DC has its own clipping and pen.
  const dibGraphics=join(wine,"dlls/win32u/dibdrv/graphics.c");
  writeFileSync(join(work,"wine-gdi-arc.inc"),
    pathFn("PATH_DoArcPart").replace("FLOAT_POINT corners[]","const struct angle_arc *arc")
      .replace("PATH_ScaleNormalizedPoint(corners, xNorm[i], yNorm[i], &points[i]);",
        "if (!arc_point(arc, xNorm[i], yNorm[i], &points[i])) return FALSE;"));
  const rounded=wineFunction(dibGraphics,"dibdrv_RoundRect");
  writeFileSync(join(work,"wine-gdi-curves.inc"),[
    wineFunction(dibGraphics,"ellipse_first_quadrant"),
    "static int rounded_outline(DC *dc, RECT rect, int ellipse_width, int ellipse_height, POINT *points)",
    "{",
    "    int i, end, count;",
    rounded.slice(indexOf(rounded,"    count = ellipse_first_quadrant"),indexOf(rounded,"    reset_dash_origin"))
      .replace("rect.left + rect.right - 1 - points[i].x","rect.left + (rect.right - 1 - points[i].x)")
      .replace("rect.top + rect.bottom - 1 - points[i].y","rect.top + (rect.bottom - 1 - points[i].y)"),
    "    return count;",
    "}",
  ].join("\n"));
  const gdiSources=[
      [
        "win32u/gdiobj.c",
        "entry_to_handle handle_entry entry_obj alloc_gdi_handle free_gdi_handle get_any_obj_ptr GDI_ReleaseObj GDI_GetObjPtr GDI_inc_ref_count GDI_dec_ref_count set_gdi_client_ptr NtGdiCreateClientObj NtGdiDeleteClientObj NtGdiFlush NtGdiUnrealizeObject",
      ],
      ["win32u/ntgdi_private.h", "reset_bounds"],
      ["win32u/dc.c", "get_dc_obj set_initial_dc_state alloc_dc_ptr get_dc_ptr release_dc_ptr"],
      ["win32u/brush.c", "create_brush NtGdiCreateSolidBrush NtGdiSelectBrush"],
      ["gdi32/objects.c", "get_gdi_client_ptr CreateSolidBrush GetObjectType GetCurrentObject CreateBitmapIndirect"],
      ["win32u/dibdrv/primitives.c", "get_pixel_ptr_32 get_pixel_ptr_8 do_rop_32 do_rop_8 memset_32 solid_rects_32 solid_rects_8 " +
        "colorref_to_pixel_888 rgb_to_pixel_colortable colorref_to_pixel_colortable"],
  ];
  buildWinspool(zig, work, out);
  writeUIFonts(wine,work);
  runZig("rc","/fo","ui-fonts.res","--","ui-fonts.rc");
  // Share Wine's freestanding math objects with the CRT. Drawing a shape
  // must not introduce a GDI -> UCRT loader dependency.
  const muslMath=join(wine,"libs/musl/src");
  const mathCache=new Map();
  function mathObject(name) {
    if (mathCache.has(name)) return mathCache.get(name);
    const object="ucrtbase-"+name+".obj";
    runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-D_CRTBLD","-D_DOMAIN=1","-D_SING=2","-D_OVERFLOW=3","-D_UNDERFLOW=4",
      "-D__BYTE_ORDER=__BYTE_ORDER__","-D__LITTLE_ENDIAN=__ORDER_LITTLE_ENDIAN__",
      // In a freestanding build fenv.h still needs the CRT's _SW_INEXACT and _RC_NEAR.
      ...(name==="fmaf" ? ["-include",join(work,"wine-ucrt-flags.h")] : []),
      "-I",join(muslMath,"internal"),"-c",join(muslMath,"math",name+".c"),"-o",object);
    mathCache.set(name,object);
    return object;
  }
  const arcMath=["sin","cos","__sin","__cos","__rem_pio2","__rem_pio2_large","floor","fabs",
    "scalbn","rint","fmod","__math_invalid"].map(mathObject);
  const gdiImports=["kernel32.lib","ntdll.lib","guest-gui.obj","printer-profile.obj","ui-fonts.res",...arcMath];
  library("gdi32",gdiSources,gdiImports);
  library("msimg32",[],[]);
  library("usp10",[],[]);
  if (scaledDibFixture) library("gdi32",gdiSources,gdiImports,"gdi32-scaled-backing-fixture",
    {defines:["-DEXECUTE_TEST_GDI_SCALED_BACKING"],exportLine:"CreateFixtureScaledBackingDC"});
  if (gdiDisplayMetricsFixture) library("gdi32",gdiSources,gdiImports,"gdi32-display-metrics-fixture",
    {defines:["-DEXECUTE_TEST_GDI_DISPLAY_METRICS"],exportLine:""});
  if (compactGdiAlphaFixture) library("gdi32",gdiSources,gdiImports,"gdi32-compact-alpha-fixture",
    {defines:["-DEXECUTE_TEST_COMPACT_GDI_ALPHA"],exportLine:""});
  if (printerMetricsFixture) {
    library("gdi32",gdiSources,gdiImports,"gdi32-printer-metrics-fixture",
      {defines:["-DEXECUTE_TEST_GDI_PRINTER_METRICS"],exportLine:"CreateFixturePrinterDC @138\nBeginFixturePrinterPage @139\nEndFixturePrinterPage @140"});
  }
  library("dwmapi", [], ["guest-gui.obj", "kernelbase.lib"]);
  const uuidCreate = wineFunction(join(wine, "dlls/rpcrt4/rpcrt4_main.c"), "UuidCreate");
  const uuidRandomCall = "RtlGenRandom(Uuid, sizeof(*Uuid));";
  indexOf(uuidCreate, uuidRandomCall);
  writeFileSync(join(work, "wine-uuid-create.inc"), uuidCreate.replace(uuidRandomCall,
    "if (!Uuid) return RPC_S_INVALID_ARG;\n    if (!uuid_random(Uuid, sizeof(*Uuid))) return RPC_S_OUT_OF_RESOURCES;"));
  const uuidSrc="dlls/rpcrt4/rpcrt4_main.c";
  writeFileSync(join(work,"wine-uuid-parse.inc"),[
    section(uuidSrc,"static const BYTE hex2bin[]","\n};"),
    ...["UuidCreateNil","UuidFromStringW","UuidFromStringA"].map(name =>
      wineFunction(join(wine,uuidSrc),name)
        .replace("strlen((char*)s)", "lstrlenA((char*)s)")
        .replace("hex2bin[s[0]] << 28", "(ULONG)hex2bin[s[0]] << 28")),
  ].join("\n\n"));
  const binding=join(wine,"dlls/rpcrt4/rpc_binding.c");
  writeFileSync(join(work,"wine-rpc-string-binding.inc"),[
    wineFunction(binding,"RpcBindingVectorFree")
      .replace("  ULONG c;", "  ULONG c;\n  if (!BindingVector || !*BindingVector) return RPC_S_INVALID_ARG;"),
    wineFunction(binding,"RpcRevertToSelf"),
    wineFunction(binding,"RPCRT4_strconcatW")
      .replace("realloc(dst,","HeapReAlloc(GetProcessHeap(),0,dst,")
      .replace("memcpy(ndst+len+1, src, (slen+1)*sizeof(WCHAR));",
        "for (DWORD i=0;i<=slen;i++) ndst[len+1+i]=src[i];"),
    wineFunction(binding,"escape_string_binding_componentW"),
    wineFunction(binding,"string_binding_find_delimiterW")
      .replace("      next++;","      if (!next[1]) break;\n      next++;"),
    wineFunction(binding,"unescape_string_binding_componentW"),
    wineFunction(binding,"RpcStringBindingComposeW")
      .replace("  DWORD len = 1;","  SIZE_T len = 1;\n  if (!StringBinding) return RPC_S_INVALID_ARG;")
      .replace("*StringBinding = data;", "*StringBinding = data;\n  if (!data) return RPC_S_OUT_OF_MEMORY;"),
    wineFunction(binding,"RpcStringBindingParseW")
      .replace("  data = StringBinding;", "  if (!StringBinding) return RPC_S_INVALID_STRING_BINDING;\n  data = StringBinding;")
      .replace("    status = UuidFromStringW", "    if (!str_uuid) return RPC_S_OUT_OF_MEMORY;\n    status = UuidFromStringW")
      .replace("      opt = unescape_string_binding_componentW(data, next - data);",
        "      opt = unescape_string_binding_componentW(data, next - data);\n      if (!opt) goto fail;")
      .replaceAll("if (endpoint_already_found) goto fail;", "if (endpoint_already_found) { free(opt); goto fail; }"),
    wineFunction(binding,"RpcBindingFromStringBindingW")
      .replace("  RpcBinding* bind = NULL;", "  if (!Binding) return RPC_S_INVALID_ARG;\n  *Binding=NULL;")
      .replace(/    ret = RPCRT4_CreateBindingW[\s\S]*?  RpcStringFreeW\(&Options\);/,
        "    ret = local_string_binding(&Uuid,Protseq,NetworkAddr,Endpoint,Options,Binding);\n  RpcStringFreeW(&Options);"),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-rpc-raise.inc"),
    wineFunction(join(wine,uuidSrc),"RpcRaiseException"));
  const ndrSrc="dlls/rpcrt4/ndr_stubless.c";
  writeFileSync(join(work,"wine-rpc-ndr-client.inc"),[
    section(ndrSrc,"static const RPC_SYNTAX_IDENTIFIER ndr_syntax_id =","{2, 0}};"),
    wineFunction(join(wine,ndrSrc),"ndr64_client_call")
      .replace("memcmp(", "compare_syntax(")
      .replace("return NdrpClientCall2(", "if (!syntax_info->ProcString || !syntax_info->FmtStringOffset) RpcRaiseException(RPC_X_BAD_STUB_DATA);\n            return bind_ndr_client(")
      .replace("    return 0;", "    RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);"),
  ].join("\n\n"));
  const cpsf = join(wine, "dlls/rpcrt4/cpsf.c");
  writeFileSync(join(work, "wine-psfactory.inc"),
    ["FindProxyInfo", "CStdPSFactory_QueryInterface", "CStdPSFactory_AddRef", "CStdPSFactory_Release",
     "NdrDllGetClassObject", "NdrDllCanUnloadNow"].map(name => wineFunction(cpsf, name)
       .replace("(*pProxyFileList)->pIIDLookupRtn(riid, pIndex)", "lookup_proxy_iid(*pProxyFileList, riid, pIndex)")).join("\n\n"));
  library("rpcrt4", [
    ["rpcrt4/rpc_binding.c", "RPCRT4_strdupAtoW"],
    ["rpcrt4/rpcrt4_main.c", "UuidToStringW RpcStringFreeW UuidToStringA RpcStringFreeA"],
  ], ["kernel32.lib", "ntdll.lib", "advapi32.lib", "msvcrt.lib", "guest-gui.obj"]);
  const urlSource = readText(join(wine, "dlls/kernelbase/path.c"));
  const networkPath = wineFunction(join(wine, "dlls/shlwapi/path.c"), "PathIsNetworkPathW");
  const networkLookup = '  GET_FUNC(pIsNetDrive, shell32, (LPCSTR)66, FALSE); /* ord 66 = shell32.IsNetDrive */\n  return pIsNetDrive(dwDriveNum);';
  indexOf(networkPath, networkLookup);
  writeFileSync(join(work, "wine-shlwapi-network-path.inc"), networkPath.replace(networkLookup,
    '  HMODULE shell = GetModuleHandleW(L"shell32.dll");\n' +
    '  if (!shell) shell = LoadLibraryW(L"shell32.dll");\n' +
    '  int (WINAPI *is_net_drive)(int) = shell ? (void *)GetProcAddress(shell, MAKEINTRESOURCEA(66)) : NULL;\n' +
    '  return is_net_drive && is_net_drive(dwDriveNum);'));
  const schemesStart = indexOf(urlSource, "static const struct\n{\n    URL_SCHEME scheme_number;");
  writeFileSync(join(work, "wine-shlwapi-url-data.inc"), [
    urlSource.slice(schemesStart, indexOf(urlSource, "static const WCHAR *parse_scheme(", schemesStart)),
    urlSource.slice(indexOf(urlSource, "#define WINE_URL_BASH_AS_SLASH"), indexOf(urlSource, "static BOOL url_needs_escape(")),
  ].join("\n"));
  const canonicalizeStart = indexOf(urlSource, "static bool scheme_is_opaque(");
  const urlPathSource = join(wine, "dlls/kernelbase/path.c");
  const canonicalizeEnd = indexOf(urlSource, "HRESULT WINAPI UrlApplySchemeA(", canonicalizeStart);
  const urlCreateFromPath = wineFunction(urlPathSource, "url_create_from_path")
    .replace('    lstrcpyW(new_url, L"file:");', '    if (!new_url) return E_OUTOFMEMORY;\n    lstrcpyW(new_url, L"file:");');
  const urlCombine = wineFunction(urlPathSource, "UrlCombineW")
    .replace("    DWORD i, len,", "    SIZE_T capacity;\n    DWORD i, len,")
    .replace("    preliminary = HeapAlloc(GetProcessHeap(), 0, 3 * INTERNET_MAX_URL_LENGTH * sizeof(WCHAR));\n" +
      "    mbase = preliminary + INTERNET_MAX_URL_LENGTH;\n    canonicalized = mbase + INTERNET_MAX_URL_LENGTH;",
      `    capacity = wcslen(baseW) + wcslen(relativeW);
    if (capacity > MAXDWORD / 12 - 32) return E_OUTOFMEMORY;
    capacity = max(INTERNET_MAX_URL_LENGTH, 12 * (capacity + 32));
    preliminary = HeapAlloc(GetProcessHeap(), 0, 3 * capacity * sizeof(WCHAR));
    if (!preliminary) return E_OUTOFMEMORY;
    mbase = preliminary + capacity;
    canonicalized = mbase + capacity;`)
    .replace("    len = INTERNET_MAX_URL_LENGTH;\n    UrlCanonicalizeW(baseW, mbase, &len, myflags);",
      `    len = capacity;
    hr = UrlCanonicalizeW(baseW, mbase, &len, myflags);
    if (FAILED(hr))
    {
        HeapFree(GetProcessHeap(), 0, preliminary);
        return hr;
    }`);
  writeFileSync(join(work, "wine-shlwapi-url-combine.inc"), [
    ...["array_reserve", "is_slash", "is_drive_spec", "parse_scheme"].map(name => wineFunction(urlPathSource, name)),
    urlSource.slice(canonicalizeStart, canonicalizeEnd)
      .replace("    size_t len, capacity;", "    size_t len, capacity;\n    bool failed;")
      .replace("    array_reserve( (void **)&buffer->string, &buffer->capacity, buffer->len + len, sizeof(WCHAR) );",
        `    if (buffer->failed || !array_reserve( (void **)&buffer->string, &buffer->capacity,
            buffer->len + len, sizeof(WCHAR) ))
    {
        buffer->failed = true;
        return;
    }`)
      .replace("    rewrite_url( &rewritten, url, &flags );", `    rewrite_url( &rewritten, url, &flags );
    if (rewritten.failed)
    {
        HeapFree( GetProcessHeap(), 0, rewritten.string );
        HeapFree( GetProcessHeap(), 0, url );
        return E_OUTOFMEMORY;
    }`),
    urlCreateFromPath, wineFunction(urlPathSource, "UrlCreateFromPathW"), urlCombine,
    urlSource.slice(indexOf(urlSource, "struct parsed_url\n{"), indexOf(urlSource, "static WCHAR *heap_strdupAtoW")),
    ...["parse_url_element", "parse_url", "UrlGetPartW"].map(name => wineFunction(urlPathSource, name)),
  ].join("\n\n"));
  const assocPath=join(wine,"dlls/shell32/assoc.c");
  const assoc=readText(assocPath);
  const assocStart=indexOf(assoc,"typedef struct\n{\n  IQueryAssociations ");
  const assocEnd=indexOf(assoc,"\n};",indexOf(assoc,"static const IQueryAssociationsVtbl"))+3;
  const stringPath=join(wine,"dlls/shlwapi/string.c");
  const stringSource=readText(stringPath);
  // The private helpers have prototypes earlier in the file. Select their
  // definitions, then build the same Wine routines for both STRRET layouts.
  writeFileSync(join(work,"wine-shlwapi-strret.inc"),[
    ...["_SHStrDupAA(LPCSTR src","_SHStrDupAW(LPCWSTR src"].map(name=>{
      const body=indexOf(stringSource,"static HRESULT "+name);
      return stringSource.slice(body,indexOf(stringSource,"\n}",body)+2);
    }),
    ...["SHStrDupA","SHStrDupW","StrRetToStrA","StrRetToStrW","StrRetToBufA","StrRetToBufW"]
      .map(name=>wineFunction(stringPath,name)),
  ].join("\n\n"));
  runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-iquote",".","-c",join(here,"shlwapi-strret.c"),"-o","shlwapi-strret.obj");
  writeFileSync(join(work,"wine-shlwapi-byte-size.inc"),[
    stringSource.slice(indexOf(stringSource,"typedef struct tagSHLWAPI_BYTEFORMATS"),
      indexOf(stringSource,"} SHLWAPI_BYTEFORMATS;")+"} SHLWAPI_BYTEFORMATS;".length),
    wineFunction(stringPath,"FillNumberFmt"),
    wineFunction(stringPath,"FormatDouble")
      .replace('swprintf(buf, 64, L"%f", value);',
        'unsigned scaled = (unsigned)(value * 100.0 + 0.5);\n  wsprintfW(buf, L"%u.%02u", scaled / 100, scaled % 100);'),
    wineFunction(join(wine,"dlls/kernelbase/string.c"),"StrCatBuffW"),
    wineFunction(stringPath,"StrFormatByteSizeEx")
      .replace("if (!cchMax)", "if (!lpszDest || !cchMax)")
      .replace("LoadStringW(shlwapi_hInstance, IDS_BYTES_FORMAT, wszBytesFormat, 64);",
        "wsprintfW(wszBytesFormat, byte_format(), (int)llBytes);")
      .replace("swprintf(lpszDest, cchMax, wszBytesFormat, (int)llBytes);",
        "StrCpyNW(lpszDest, wszBytesFormat, cchMax);"),
    ...["StrFormatByteSizeW","StrFormatByteSize64A","StrFormatByteSizeA"].map(n=>wineFunction(stringPath,n)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-query-associations.inc"),[
    assoc.slice(assocStart,indexOf(assoc,"} IQueryAssociationsImpl;") + "} IQueryAssociationsImpl;".length),
    wineFunction(assocPath,"impl_from_IQueryAssociations"),
    assoc.slice(indexOf(assoc,"static HRESULT ASSOC_GetValue("),assocEnd),
    wineFunction(assocPath,"QueryAssociations_Constructor"),
    wineFunction(join(wine,"dlls/shlwapi/assoc.c"),"AssocCreate")
      .replace("*(DWORD*)lpInterface = 0;", "*lpInterface = NULL;")
      .replace("SHCoCreateInstance( NULL, &clsid, NULL, refiid, lpInterface )",
               "QueryAssociations_Constructor( NULL, refiid, lpInterface )"),
    ...["SHLWAPI_ParamAToW","AssocQueryKeyW","AssocQueryKeyA","AssocQueryStringW","AssocQueryStringA"]
      .map(name=>wineFunction(join(wine,"dlls/shlwapi/assoc.c"),name)),
    wineFunction(join(wine,"dlls/kernelbase/string.c"),"StrCmpLogicalW"),
  ].join("\n\n"));
  const policySource=readText(join(wine,"dlls/shlwapi/ordinal.c"));
  writeFileSync(join(work,"wine-shlwapi-policy.inc"),[
    policySource.slice(indexOf(policySource,"typedef struct tagPOLICYDATA"),indexOf(policySource,"\n",indexOf(policySource,"#define SHELL_NO_POLICY"))),
    wineFunction(join(wine,"dlls/shlwapi/ordinal.c"),"SHGetRestriction")
      .replaceAll("RegOpenKeyW(","RegOpenKeyExW(").replaceAll("lpSubKey, &hKey","lpSubKey, 0, KEY_READ, &hKey")
      .replace("SHGetValueW(hKey, lpSubName, lpValue, NULL", "RegGetValueW(hKey, lpSubName, lpValue, RRF_RT_ANY, NULL"),
    wineFunction(join(wine,"dlls/shlwapi/ordinal.c"),"SHRestrictionLookup")
  ].join("\n"));
  // SHGetShellKeyEx takes a caller-selected registry access mask.
  writeFileSync(join(work,"wine-shell-key.inc"),
    wineFunction(join(wine,"dlls/shlwapi/ordinal.c"),"SHGetShellKey")
      .replace("SHGetShellKey(DWORD flags, LPCWSTR sub_key, BOOL create)",
        "SHGetShellKeyEx(DWORD flags, LPCWSTR sub_key, BOOL create, REGSAM access)")
      .replaceAll("MAXIMUM_ALLOWED","access")
      .replace("malloc(","HeapAlloc(GetProcessHeap(),0,")
      .replace("free(path)","HeapFree(GetProcessHeap(),0,path)"));
  const shcoreSource = readText(join(wine, "dlls/shcore/main.c"));
  const streamStart = indexOf(shcoreSource, "struct shstream\n{");
  const streamEnd = indexOf(shcoreSource, "static ULONG WINAPI filestream_Release(", streamStart);
  const streamSource = shcoreSource.slice(streamStart, streamEnd);
  const allocateStream = "    stream = malloc(sizeof(*stream));\n";
  const initializeStream = indexOf(streamSource, allocateStream) + allocateStream.length;
  writeFileSync(join(work, "wine-shcore-memory-stream.inc"),
    streamSource.slice(0, initializeStream) + "    if (!stream) return NULL;\n" +
    streamSource.slice(initializeStream));
  const fileStreamEnd = indexOf(shcoreSource, "HRESULT WINAPI SHCreateStreamOnFileW(", streamEnd);
  const fileStream = shcoreSource.slice(streamEnd, fileStreamEnd);
  const afterOpen = indexOf(fileStream, allocateStream) + allocateStream.length;
  const copyPath = indexOf(fileStream, "    memcpy(stream->u.file.path", afterOpen);
  writeFileSync(join(work, "wine-shcore-file-stream.inc"),
    fileStream.slice(0, afterOpen) +
    "    if (!stream) { CloseHandle(hFile); return E_OUTOFMEMORY; }\n" +
    fileStream.slice(afterOpen, copyPath) +
    "    if (!stream->u.file.path) { IStream_Release(&stream->IStream_iface); return E_OUTOFMEMORY; }\n" +
    fileStream.slice(copyPath));
  writeFileSync(join(work,"wine-shcore-desktop.inc"), [
    readText(join(wine,"include/featurestagingapi.h")),
    wineFunction(join(wine,"dlls/shcore/main.c"),"GetFeatureEnabledState"),
    wineFunction(join(wine,"dlls/shcore/main.c"),"RecordFeatureUsage"),
    wineFunction(join(wine,"dlls/shcore/main.c"),"SHStrDupW"),
    wineFunction(join(wine,"dlls/shcore/main.c"),"GetDpiForMonitor"),
    wineFunction(join(wine,"dlls/shcore/main.c"),"GetProcessDpiAwareness"),
    wineFunction(join(wine,"dlls/shcore/main.c"),"SetProcessDpiAwareness"),
  ].join("\n\n"));
  const shcoreMain = join(wine, "dlls/shcore/main.c");
  const threadData = indexOf(shcoreSource, "struct thread_data\n{");
  writeFileSync(join(work, "wine-shcore-thread.inc"), [
    ...["SHGetThreadRef", "SHSetThreadRef", "GetProcessReference", "SetProcessReference"]
      .map(name => wineFunction(shcoreMain, name).replaceAll("shcore_tls", "thread_ref_tls()")),
    shcoreSource.slice(threadData, indexOf(shcoreSource, " * SHStrDupW", threadData)).replace(/\/\*\*+\s*$/, "")
      .replace("    struct thread_data thread_data;\n    BOOL called = FALSE;", "    struct thread_data thread_data = {0};\n    BOOL called = FALSE;")
      .replace(/        else\n        \{\n([\s\S]*?)        \}\n    \}\n\n    return called;/,
        (_, releaseRefs) => releaseRefs.replace(/^    /gm, "") + "    }\n\n    return called;"),
  ].join("\n\n"));
  writeFileSync(join(work, "wine-shcore-registry.inc"), [
    ...["_IStream_Read","IStream_Reset","IStream_Size","_IStream_Write","IUnknown_AtomicRelease",
        "IUnknown_QueryService","IUnknown_Set"].map(name=>wineFunction(shcoreMain,name)),
    wineFunction(shcoreMain, "SHQueryValueExW")
      .replaceAll("            value = malloc(length);\n", "            if (!(value = malloc(length))) return ERROR_NOT_ENOUGH_MEMORY;\n"),
    ...["SHGetValueW","SHSetValueW","SHEnumKeyExW","SHEnumValueW","SHQueryInfoKeyW"].map(name=>wineFunction(shcoreMain,name)),
    wineFunction(shcoreMain, "SHRegGetIntW")
      .replace("WCHAR buff[32];", "WCHAR buff[33] = {0};")
      .replace("buff_len = sizeof(buff);", "buff_len = sizeof(buff) - sizeof(WCHAR);"),
  ].join("\n\n"));
  buildBcrypt(zig, wine, work, out, wineFunction);
  library("bcryptprimitives", [["bcryptprimitives/main.c", "ProcessPrng"]], ["bcrypt.lib"]);
  buildCryptsp(zig, wine, work, out);
  library("psapi", [], []);
  {
    const game=readText(join(wine,"dlls/gameux/gameexplorer.c"));
    const factory=readText(join(wine,"dlls/gameux/factory.c"));
    writeFileSync(join(work,"wine-gameux.inc"),[
      game.slice(0,indexOf(game,"*/")+2),
      game.slice(indexOf(game,"typedef struct _GameExplorerImpl"),indexOf(game,"static HRESULT WINAPI GameExplorer2Impl_InstallGame"))
        .replace("    *pHasAccess = TRUE;", "    if (!pHasAccess) return E_POINTER;\n    *pHasAccess = TRUE;"),
      game.slice(indexOf(game,"static const struct IGameExplorer2Vtbl GameExplorer2ImplVtbl")),
      factory.slice(0,indexOf(factory,"*/")+2),
      factory.slice(indexOf(factory,"typedef HRESULT (*fnCreateInstance)"),indexOf(factory,"static gameuxcf gamestatisticscf")),
    ].join("\n"));
    library("gameux",[],["kernel32.lib","ntdll.lib"]);
  }
  library("slc", [["slc/slc.c","SLGetWindowsInformationDWORD"]], ["kernel32.lib","ntdll.lib"]);
  library("secur32", [["secur32/secur32.c","GetUserNameExW"]], ["kernel32.lib","advapi32.lib"]);
  writeUcrtLocale(wine, work, wineFunction);
  writeUcrtStartup(wine, work, wineFunction);
  const lockSource=join(wine,"dlls/msvcrt/lock.c");
  const lockNumbers=readText(join(wine,"dlls/msvcrt/mtdll.h"));
  writeFileSync(join(work,"wine-ucrt-locks.inc"),[
    lockNumbers.slice(indexOf(lockNumbers,"#define _SIGNAL_LOCK"),indexOf(lockNumbers,"#endif /* WINE_MTDLL_H */")),
    `/* The guest critical sections are statically initialized on image load. */
static CRITICAL_SECTION legacy_locks[_TOTAL_LOCKS] = {
    [0 ... _TOTAL_LOCKS - 1] = { NULL, -1, 0, NULL, NULL, 0 },
};`,
    ...["_lock","_unlock"].map(name=>{
      let body=wineFunction(lockSource,name);
      if (name==="_lock")
        body=body.slice(0,indexOf(body,"  /* If the lock"))+body.slice(indexOf(body,"  EnterCriticalSection"));
      return body.replace("&(lock_table[ locknum ].crit)","&legacy_locks[locknum]")
        .replace('  TRACE( "(%d)\\n", locknum );','  if ((unsigned)locknum >= _TOTAL_LOCKS) return;');
    }),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-ucrt-error-text.inc"),
    section("dlls/msvcrt/errno.c","/* error strings generated","ARRAY_SIZE(MSVCRT__sys_errlist) - 1;") + "\n");
  writeFileSync(join(work,"wine-ucrt-div.inc"),
    section("dlls/msvcrt/math.c","div_t CDECL div(int num, int denom)\n{","    return ret;\n}\n"));
  const fpFlags=readText(join(wine,"include/msvcrt/float.h")).match(/^#define _(?:FPCLASS|MCW|EM|RC|DN|SW)_.*$/gm);
  writeFileSync(join(work,"wine-ucrt-flags.h"),fpFlags.join("\n")+"\n");
  writeFileSync(join(work,"wine-ucrt-fpclass.inc"),[
    ...fpFlags,
    wineFunction(join(wine,"dlls/msvcrt/math.c"),"_fpclass"),
    ...["get_mxcsr","set_mxcsr","_setfp_sse","_statusfp","fetestexcept","_clearfp","_control87","_controlfp",
        "_set_controlfp","_controlfp_s","__fpe_flt_rounds","fegetround","fesetround"].map(name =>
      wineFunction(join(wine,"dlls/msvcrt/math.c"),name).replace(/\b_setfp\(/g,"_setfp_sse(")),
  ].join("\n"));
  writeFrameHandler(wine, work);
  writeUcrtPrintf(wine, work, wineFunction);
  writeUcrtScanf(wine, work, wineFunction);
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-fomit-frame-pointer", "-iquote", ".", "-c",
    join(here, "ucrtbase-throw.c"), "-o", "ucrtbase-throw.obj");
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-funwind-tables", "-fms-extensions", "-fexceptions",
    "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-D__WINE_PE_BUILD", "-iquote", ".",
    "-idirafter", join(wine,"include"), "-c", join(here,"ucrtbase-frame.c"), "-o", "ucrtbase-frame.obj");
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-funwind-tables",
    "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-D__WINE_PE_BUILD", "-D__WINESRC__",
    "-I", join(wine,"include"), "-c", "wine-ucrt-jump.c", "-o", "ucrtbase-jump.obj");
  runZig("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-D__WINE_PE_BUILD", "-iquote", ".", "-idirafter", join(wine,"include"),
    "-c", join(here,"ucrtbase-legacy-cxx.c"), "-o", "ucrtbase-legacy-cxx.obj");
  const mathObjects=["log","log_data","logf","logf_data","acos","asin","atan","atan2",
    "modf","pow","pow_data","exp_data","tanhf","expm1f","fabs","sqrt","sqrt_data","round",
    "roundf","floor","ceil","sin","sinf","cos","cosf","tanf","atan2f","atanf","powf","powf_data",
    "exp2f_data","sqrtf","exp","log10f","fabsf","rint","__cos","__cosdf","__sin","__sindf","__tandf",
    "__rem_pio2","__rem_pio2f","__rem_pio2_large","fmod","fmodf","hypot","asinf","acosf","modff",
    "fminf","fmaxf","tan","__tan","expf","nextafterf","cosh","exp2","log10","log2","log2_data",
    "exp2f","log2f","trunc","truncf","fmax","fmin",
    "cbrt","cbrtf","log1p","log1pf","erf","erff","hypotf","sinhf","coshf",
    "asinhf","acoshf","atanhf","asinh","acosh","atanh","nextafter","rintf","log2f_data","__expo2f",
    "fma","fmaf","logb","logbf","ilogb","ilogbf",
    "__math_divzerof","__math_invalidf",
    "sinh","tanh","expm1","__expo2","__math_divzero","__math_invalid"].map(mathObject);
  writeFileSync(join(work,"wine-aligned-heap.inc"),
    section("dlls/msvcrt/heap.c","#define SAVED_PTR(x)","- offset))") + "\n");
  writeFileSync(join(work,"wine-ucrt-recalloc.inc"),
    wineFunction(join(wine,"dlls/msvcrt/heap.c"),"_recalloc")
      .replace("    size = num*size;", "    if (size && num > SIZE_MAX / size) { *_errno() = ENOMEM; return NULL; }\n    size = num*size;"));
  const demanglerPath = join(wine, "dlls/msvcrt/undname.c");
  const demangler = readText(demanglerPath);
  const demanglerEnd = demangler.lastIndexOf("/*", indexOf(demangler, "__unDNameEx (MSVCRT.@)"));
  const cpp = join(wine, "dlls/msvcrt/cpp.c");
  writeFileSync(join(work, "wine-ucrt-type-info.inc"), [
    demangler.slice(0, indexOf(demangler, "#include")),
    ...readText(join(wine, "include/imagehlp.h")).match(/^#define UNDNAME_.*$/gm),
    demangler.slice(indexOf(demangler, "/* How data types qualifiers"), demanglerEnd)
      .replace("(a->alloc = 32) * sizeof(a->elts[0])", "32 * sizeof(a->elts[0])")
      .replace("        a->elts = new;\n    }\n    else if", "        a->elts = new;\n        a->alloc = 32;\n    }\n    else if")
      .replace("assert(a->elts[a->num]);", "if (!a->elts[a->num]) return FALSE;")
      .replace("int ret = 0;\n\n        while", "unsigned int ret = 0;\n\n        while")
      .replace(/ptr = und_alloc\(sym, (3|4|17)\);/g, "$&\n        if (!ptr) return NULL;")
      .replace('sprintf(ptr, "%s%u", sgn ? "-" : "", ret);', "rtti_decimal(ptr, sgn, ret);")
      .replace("isdigit(*sym->current)", "(*sym->current >= '0' && *sym->current <= '9')"),
    wineFunction(demanglerPath, "__unDNameEx")
      .replace("lstrcpynA( buffer, result, buflen);",
        "if (buflen > 0) { strncpy(buffer, result, buflen - 1); buffer[buflen - 1] = 0; }"),
    wineFunction(demanglerPath, "__unDName"),
    wineFunction(cpp, "type_info_entry_malloc")
      .replace("    type_info_entry *ret = malloc", "    if (size > SIZE_MAX - FIELD_OFFSET(type_info_entry, name)) return NULL;\n    type_info_entry *ret = malloc")
      .replace("return ret->name;", "return ret ? ret->name : NULL;"),
    wineFunction(cpp, "type_info_entry_free"),
    wineFunction(cpp, "__std_type_info_name"),
  ].join("\n\n"));
  library("ucrtbase", [
    ["ntdll/string.c", "memchr memcmp memcpy memmove memset_aligned_32 memset strchr strcspn strspn strpbrk strnlen strstr strcat strncat strncpy strrchr strtok_s"],
    ["ntdll/misc.c", "compare_wrapper swap small_sort quick_sort qsort_s qsort bsearch_s bsearch"],
    ["msvcrt/string.c", "strlen strcpy strcmp strncmp strcpy_s strcat_s strncpy_s strncat_s __strncnt _strdup _ui64tow_s"],
    ["msvcrt/wcs.c", "wcslen wcsnlen wcschr wcscmp wcsncmp wcsrchr wcsstr wcsspn wcscspn wcstok_s wcscpy_s wcsncpy_s wcscat_s wcsncat_s _wcsdup"],
    ["ntdll/wcstring.c", "wcscpy wcsncpy"],
    ["msvcrt/heap.c", "_callnewh _set_new_mode _set_new_handler memcpy_s memmove_s wmemcpy_s wmemmove_s malloc calloc realloc free"],
    ["msvcrt/heap.c", "_msize _aligned_msize _aligned_free _aligned_offset_malloc _aligned_malloc " +
      "_aligned_offset_realloc _aligned_realloc _aligned_offset_recalloc _aligned_recalloc"],
    ["msvcrt/errno.c", "_errno _get_errno _set_errno _invalid_parameter _invalid_parameter_noinfo _invalid_parameter_noinfo_noreturn _set_invalid_parameter_handler _set_thread_local_invalid_parameter_handler __sys_nerr __sys_errlist strerror strerror_s"],
    ["msvcrt/data.c", "_initterm _initterm_e __p__commode __p__fmode _set_fmode _get_fmode __set_app_type"],
    ["msvcrt/except.c", "__std_exception_copy __std_exception_destroy __current_exception __current_exception_context __processing_throw __uncaught_exception __pxcptinfoptrs signal raise msvcrt_exception_filter _XcptFilter __CppXcptFilter"],
    ["msvcrt/exit.c", "initialize_onexit_table register_onexit_function execute_onexit_table call_atexit _onexit __dllonexit _initialize_onexit_table _register_onexit_function _execute_onexit_table _register_thread_local_exe_atexit_callback _crt_atexit MSVCRT_atexit _cexit _c_exit _exit exit abort"],
    ["msvcrt/cppexcept.h", "get_this_pointer"],
    ["msvcrt/cpp.c", "set_terminate terminate __std_type_info_compare __std_type_info_destroy_list __AdjustPointer"],
    ["msvcrt/misc.c", "rand srand rand_s _resetstkoflw"],
    ["msvcrt/except_x86_64.c", "_local_unwind"],
    ["msvcrt/math.c", "_dsign _fdsign _finite _isnan __setusermatherr math_error"],
    ["../libs/musl/src/math/__fpclassify.c", "_dclass"],
    ["../libs/musl/src/math/__fpclassifyf.c", "_fdclass"],
    ["msvcrt/math.c", "_dtest _fdtest"],
    ["../libs/musl/src/math/ceilf.c", "ceilf"],
    ["../libs/musl/src/math/floorf.c", "floorf"],
    ["../libs/musl/src/math/copysign.c", "copysign"],
    ["../libs/musl/src/math/copysignf.c", "copysignf"],
    ["../libs/musl/src/math/frexp.c", "frexp"],
    ["../libs/musl/src/math/scalbn.c", "scalbn"],
    ["msvcrt/math.c", "ldexp"],
  ], ["kernel32.lib", "ntdll.lib", "guest-gui.obj", "ucrtbase-throw.obj", "ucrtbase-frame.obj",
    "ucrtbase-legacy-cxx.obj", "ucrtbase-jump.obj", ...mathObjects,
    "/alternatename:__C_specific_handler=execute_c_specific_handler"]);
  // FDI receives its file, memory and notification callbacks from the guest.
  const cabinet = join(wine, "dlls/cabinet");
  writeFileSync(join(work, "wine-cabinet.h"), readText(join(cabinet, "cabinet.h")));
  writeFileSync(join(work, "wine-fdi.inc"), readText(join(cabinet, "fdi.c"))
    .replace('#include "cabinet.h"', '#include "wine-cabinet.h"')
    .replace('#include "wine/debug.h"', ''));
  library("cabinet", [], ["kernelbase.lib", "ucrtbase.lib"]);
  buildHid(zig,wine,work,out);
  const xinput9=readText(join(wine,"dlls/xinput9_1_0/main.c"));
  writeFileSync(join(work,"wine-xinput9.inc"),xinput9.slice(indexOf(xinput9,"static INIT_ONCE init_xinput1_4_once")));
  library("xinput9_1_0",[],["kernel32.lib"]);
  const xinputKeys=section("dlls/xinput1_3/main.c","static const int JS_STATE_OFF = 0;",
    "    return check_for_keystroke(index, keystroke);\n}");
  writeFileSync(join(work,"wine-xinput-keys.inc"),xinputKeys.replace(
    "if (index >= XUSER_MAX_COUNT && index != XUSER_INDEX_ANY)",
    "if (!keystroke || (index >= XUSER_MAX_COUNT && index != XUSER_INDEX_ANY))"));
  library("xinput1_4",[["xinput1_3/main.c","XInputGetState XInputGetStateEx"]],["guest-gui.obj","kernel32.lib"]);
  library("xinput1_3",[],["xinput1_4.lib"]);
  const base64 = readText(join(wine, "dlls/crypt32/base64.c"));
  writeFileSync(join(work,"wine-base64.inc"),base64.slice(indexOf(base64,"#define CERT_HEADER ")));
  // Keep the certificate decoder and its helpers from the same Wine tree as
  // the store entry points. Omit unrelated CRL, PKCS and SIP decoders.
  const decode = readText(join(wine, "dlls/crypt32/decode.c"));
  function decoder(name) {
    const marker = "static BOOL CRYPT_AsnDecode" + name + "(";
    // The first occurrence can be a prototype.
    const start = decode.lastIndexOf(marker);
    if (start < 0) throw Error("Missing certificate decoder: " + name);
    return decode.slice(start, indexOf(decode, "\n}", start) + 2);
  }
  writeFileSync(join(work, "wine-cert-decode.inc"), [
    section("dlls/crypt32/crypt32_private.h", "#define ASN_BOOL", "#define ASN_BMPSTRING       (ASN_UNIVERSAL | ASN_PRIMITIVE | 0x1e)"),
    decode.slice(indexOf(decode, "#define MAX_ENCODED_LEN"), indexOf(decode, "static BOOL CRYPT_AsnDecodeCRLEntryExtensions")),
    ...["OidIgnoreTag", "OidInternal", "Extension"].map(decoder),
    ...["NameValueInternal", "RdnAttr", "Rdn"].map(decoder),
    wineFunction(join(wine,"dlls/crypt32/decode.c"),"CRYPT_AsnDecodeName"),
    wineFunction(join(wine,"dlls/crypt32/decode.c"),"CRYPT_AsnDecodeEnhancedKeyUsage"),
    section("dlls/crypt32/decode.c", "static BOOL CRYPT_FindEncodedLen(", "*pcbDecoded = encodedLen;\n    }\n    return ret;\n}"),
    ...["AlgorithmId", "PubKeyInfoInternal", "Bool", "Octets", "BitsInternal", "IntInternal",
      "IntegerInternal", "UnsignedIntegerInternal"].map(decoder),
    section("dlls/crypt32/decode.c", "#define CRYPT_TIME_GET_DIGITS", "#define MIN_ENCODED_TIME_LENGTH 10"),
    ...["UtcTimeInternal", "GeneralizedTime", "ChoiceOfTimeInternal"].map(decoder),
  ].join("\n\n"));
  // Group 5 gives the Windows X.500 display names in lookup order. The
  // guest only needs the first spelling of each OID to format a name.
  const rdnNames = new Map();
  for (const [,oid,name] of readText(join(wine,"dlls/crypt32/oid.c"))
    .matchAll(/\{ 5, (szOID_\w+),\s+0, (L"[^"]+"),/g)) {
    if (!rdnNames.has(oid)) rdnNames.set(oid,name);
  }
  if (!rdnNames.has("szOID_COMMON_NAME")) throw Error("Missing Wine RDN attribute names");
  writeFileSync(join(work,"wine-cert-rdn.inc"),[
    "static const struct { LPCSTR oid; LPCWSTR name; } rdn_names[] = {",
    ...Array.from(rdnNames,([oid,name])=>"    { "+oid+", "+name+" },"),
    "};",
    ...["rdn_value_to_strW","CertRDNValueToStrW","CertRDNValueToStrA","is_quotable_char",
      "is_spaceW","quote_rdn_value_to_str_w","CertNameToStrA","CertGetNameStringA"]
      .map(name=>wineFunction(join(wine,"dlls/crypt32/str.c"),name)),
  ].join("\n"));
  library("crypt32", [
    ["crypt32/store.c", "CertOpenSystemStoreA CertOpenSystemStoreW"],
    ["ntdll/string.c", "memcpy memset_aligned_32 memset memcmp strlen strcmp strstr"],
    ["ntdll/wcstring.c", "wcslen wcsstr wcscpy"],
    ["crypt32/cert.c", `CertAddEncodedCertificateToStore CertCompareCertificateName
      CRYPT_significantBytes CertCompareIntegerBlob CertCompareCertificate
      CertVerifyTimeValidity CertVerifyValidityNesting CertFindExtension CertFindRDNAttr
      CertContext_CopyParam get_cng_sign_alg CryptHashCertificate2`],
  ], ["kernel32.lib", "ntdll.lib", "ucrtbase.lib", "bcrypt.lib", "guest-gui.obj"]);
  library("dcomp", [], ["kernel32.lib", "guest-gui.obj"]);
  buildOleaut32(zig, wine, work, out, wineFunction);
  buildSechost(zig, wine, work, out, wineFunction);
  library("setupapi", [
    ["setupapi/devinst.c","SetupDiGetClassDevsA SetupDiGetClassDevsExA SetupDiGetClassDevsW"],
  ], ["kernel32.lib"]);
  // Registry data can be truncated, changed between reads or unaligned.
  const ieProxy=wineFunction(join(wine,"dlls/winhttp/session.c"),"WinHttpGetIEProxyConfigForCurrentUser")
    .replace("hdr->magic != WININET_SETTINGS_MAGIC)", "type != REG_BINARY || size < sizeof(*hdr) || hdr->magic != WININET_SETTINGS_MAGIC)")
    .replaceAll("if (offset + sizeof(DWORD) > size) goto done;", "if (size - offset < sizeof(DWORD)) { SetLastError(ERROR_INVALID_DATA); goto done; }")
    .replaceAll("len = *(DWORD *)((char *)hdr + offset);", "__builtin_memcpy(&len,(char *)hdr + offset,sizeof(len));")
    .replaceAll("offset += sizeof(DWORD);", "offset += sizeof(DWORD);\n    if (len>size-offset) { SetLastError(ERROR_INVALID_DATA); goto done; }")
    .replaceAll("(len + 1) * sizeof(WCHAR)", "((SIZE_T)len + 1) * sizeof(WCHAR)");
  writeFileSync(join(work,"wine-proxy.inc"),section("dlls/winhttp/session.c",
    "static const WCHAR path_connections[]","    *dst = 0;\n}")+"\n"+ieProxy);
  library("winhttp", [["winhttp/session.c","WinHttpSetStatusCallback WinHttpCreateProxyResolver WinHttpGetProxyForUrlEx WinHttpGetProxyResult WinHttpFreeProxyResult"]], ["kernel32.lib","advapi32.lib"]);
  library("cfgmgr32", [
    ["cfgmgr32/cfgmgr32.c", "guid_from_string CM_MapCrToWin32Err CM_Get_Device_ID_ListW CM_Get_Device_ID_List_SizeW"],
    ["cfgmgr32/notification.c", "CM_Register_Notification"],
    ["ntdll/string.c", "memcmp memcpy"],
  ], ["kernel32.lib","ntdll.lib"]);
  buildVersion(zig, wine, work, out, wineFunction);
  buildWinsock(zig, wine, work, out, wineFunction);
  library("iphlpapi",[],["guest-gui.obj","kernel32.lib","msvcrt.lib","advapi32.lib","ntdll.lib"]);
  prepareNetapi(wine,work,wineFunction);
  library("netapi32",[],["kernel32.lib","advapi32.lib","msvcrt.lib"]);
  // Wine's processor counter has a fixed placeholder value. Expose only
  // counters backed by the guest, and report NO_COUNTER for the others.
  const pdh=readText(join(wine,"dlls/pdh/pdh_main.c"));
  writeFileSync(join(work,"wine-pdh-types.inc"),
    pdh.slice(indexOf(pdh,"union value\n"),indexOf(pdh,"static void CALLBACK collect_processor_time"))+
    pdh.slice(indexOf(pdh,"static void CALLBACK collect_uptime"),indexOf(pdh,"static BOOL is_local_machine"))
      .replace(/^.*collect_processor_time.*\n/m,""));
  library("pdh",[["pdh/pdh_main.c",
    "is_local_machine pdh_match_path PdhOpenQueryW PdhAddCounterW PdhAddEnglishCounterW "+
    "collect_query_data PdhCollectQueryData PdhGetFormattedCounterValue PdhRemoveCounter PdhCloseQuery"]],
    ["kernel32.lib","msvcrt.lib"]);
  buildDwrite(zig, wine, work, out, wineFunction);
  writeFileSync(join(work,"wine-bcp47-font-fallback.inc"),
    wineFunction(join(wine,"dlls/bcp47langs/main.c"),"GetFontFallbackLanguageList")
      .replace("!buffer_length || !buffer", "!buffer_length || !buffer || !required_buffer_length"));
  writeFileSync(join(work,"bcp47langs-combase.def"),
    "LIBRARY combase.dll\nEXPORTS\nWindowsCreateString\nWindowsGetStringRawBuffer\n");
  runZig("dlltool","-m","i386:x86-64","-d","bcp47langs-combase.def","-l","bcp47langs-combase.lib");
  library("bcp47langs", [], ["kernelbase.lib","kernel32.lib","bcp47langs-combase.lib"]);
  library("powrprof", [["powrprof/powrprof.c", "PowerDeterminePlatformRole PowerDeterminePlatformRoleEx"]],
    ["guest-gui.obj","kernel32.lib"]);
  library("userenv", [["userenv/userenv_main.c", "GetProfileType"]], ["kernel32.lib","advapi32.lib","bcrypt.lib"]);
  library("atl", [["atl/atl.c", "AtlComPtrAssign AtlComQIPtrAssign"]], []);
  library("coremessaging", [], ["kernel32.lib"]);
  buildUrlmon(zig, wine, work, out, wineFunction);
  writeLanguageProfiles(wine, work);
  library("elscore", [], ["kernel32.lib", "ntdll.lib"]);
  library("shell32",shellSources,shellImports);
  library("profapi", [], ["shell32.lib","kernelbase.lib","kernel32.lib"]);
  buildUser32Case(wine,work,wineFunction);
  const lstr=join(wine,"dlls/user32/lstr.c");
  writeFileSync(join(work,"wine-user32-oem.inc"),
    ["CharToOemA","OemToCharA","CharToOemBuffW","CharToOemW","OemToCharBuffW","OemToCharW"]
      .map(name=>wineFunction(lstr,name).replaceAll("strlen( s )","lstrlenA( s )")
        .replace("MultiByteToWideChar( CP_OEMCP, MB_PRECOMPOSED | MB_USEGLYPHCHARS, s, len, d, len );\n    return TRUE;",
                 "return MultiByteToWideChar( CP_OEMCP, MB_PRECOMPOSED | MB_USEGLYPHCHARS, s, len, d, len ) != 0;"))
      .join("\n\n")+"\n");
  const cursorSource=join(wine,"dlls/user32/cursoricon.c");
  writeFileSync(join(work,"wine-user32-bitmap.inc"),
    ["DIB_GetBitmapInfo","DIB_FixColorsToLoadflags","is_dib_monochrome","LoadBitmapW","LoadBitmapA"]
      .map(name=>wineFunction(cursorSource,name))
      .concat(wineFunction(cursorSource,"CreateIconFromResource").replace("UINT cbSize","DWORD cbSize"))
      .join("\n"));
  const wsprintf=readFileSync(join(wine,"dlls/user32/wsprintf.c"),"utf8");
  const formatFlags=wsprintf.indexOf("#define WPRINTF_LEFTALIGN");
  if (formatFlags<0) throw Error("Wine USER32 format parser moved");
  writeFileSync(join(work,"wine-user32-printf.inc"),wsprintf.slice(formatFlags));
  const keyboardSource=join(wine,"dlls/win32u/input.c");
  const keyboardText=readText(keyboardSource);
  writeFileSync(join(work,"wine-user32-kbd.h"),readText(join(wine,"include/kbd.h")));
  writeFileSync(join(work,"wine-user32-keyboard.inc"), [
    keyboardText.slice(indexOf(keyboardText,"static const WCHAR escW[]"),
      indexOf(keyboardText,"static LONG clipping_cursor")),
    wineFunction(keyboardSource,"kbd_tables_init_vsc2vk")
      .replace("memset( vsc2vk, 0, 0x300 * sizeof(USHORT) );", "for (vsc = 0; vsc < 0x300; ++vsc) vsc2vk[vsc] = 0;"),
    "#define NEXT_ENTRY(t, e) ((void *)&(e)->wch[(t)->nModifications])",
    wineFunction(keyboardSource,"kbd_tables_init_vk2char")
      .replace("memset( vk2char, 0, 0x100 );", "for (unsigned i = 0; i < 0x100; ++i) vk2char[i] = 0;"),
    ...["kbd_tables_get_mod_bits","kbd_tables_get_mod_num","kbd_tables_wchar_to_vkey","kbd_tables_vkey_to_wchar"]
      .map(name=>wineFunction(keyboardSource,name)),
    "#undef NEXT_ENTRY",
    wineFunction(keyboardSource,"NtUserMapVirtualKeyEx")
      .replace("NtUserMapVirtualKeyEx", "MapVirtualKeyExW")
      .replace(/^    if .*user_driver->pMapVirtualKeyEx.*\n/m, "")
      .replace(/^    if .*user_driver->pKbdLayerDescriptor.*$/m,"    kbd_tables = &kbdus_tables;")
      .replace(/^    if .*user_driver->pReleaseKbdTables.*\n/m,""),
    wineFunction(keyboardSource,"NtUserGetKeyNameText")
      .replace("NtUserGetKeyNameText","GetKeyNameTextW")
      .replaceAll("NtUserGetKeyboardLayout","GetKeyboardLayout")
      .replaceAll("NtUserMapVirtualKeyEx","MapVirtualKeyExW")
      .replace("!buffer || !size","!buffer || size <= 0")
      .replace(/^    if .*user_driver->pGetKeyNameText.*$/m,"    len = 0;")
      .replace(/^    if .*user_driver->pKbdLayerDescriptor.*$/m,"    kbd_tables = &kbdus_tables;")
      .replace(/^    if .*user_driver->pReleaseKbdTables.*\n/m,"")
      .replace("wcslen( key_name->pwsz )","lstrlenW( key_name->pwsz )")
      .replace("memcpy( buffer, key_name->pwsz, len * sizeof(WCHAR) );",
        "for (INT i=0; i<len; i++) buffer[i] = key_name->pwsz[i];"),
    wineFunction(keyboardSource,"NtUserToUnicodeEx")
      .replace("NtUserToUnicodeEx", "ToUnicodeEx")
      .replace(/    if \(!state \|\| !size\)[\s\S]*?    if.*user_driver->pKbdLayerDescriptor.*$/m,
        "    if (!state || !str || size <= 0) return 0;\n    kbd_tables = &kbdus_tables;")
      .replace(/^    if .*user_driver->pReleaseKbdTables.*\n/m,""),
  ].join("\n\n"));
  const dialogSource=join(wine,"dlls/user32/dialog.c");
  writeFileSync(join(work,"wine-user32-dialog-group.inc"),
    wineFunction(dialogSource, "GetNextDlgGroupItem")
      .replace("                hwnd = GetParent (hwnd);", "                hwnd = GetParent (hwnd);\n                if (!hwnd) return 0;")
      .replace("                hwndNext = GetWindow (hwndDlg, GW_CHILD);", "                hwndNext = GetWindow (hwndDlg, GW_CHILD);\n                if (!hwndNext) return 0;"));
  const isDialogMessage = wineFunction(dialogSource, "IsDialogMessageW");
  const tabStart = indexOf(isDialogMessage, "                BOOL fIsDialog");
  const tabEnd = indexOf(isDialogMessage, "\n                return TRUE;", tabStart);
  const knownWindowTab = indexOf(isDialogMessage, "                    /* It would appear", tabStart);
  const tabCode = "                if (has_guest_dialog(hwndDlg)) {\n" +
    "                    SendMessageW(hwndDlg, WM_NEXTDLGCTL, GetKeyState(VK_SHIFT) & 0x8000, 0);\n" +
    "                    return TRUE;\n                }\n" +
    isDialogMessage.slice(knownWindowTab, tabEnd).replace(/^    /gm, "").replace(/\n {12}\}\s*$/, "");
  writeFileSync(join(work, "wine-user32-dialog-message.inc"), [
    wineFunction(dialogSource, "DIALOG_FixOneChildOnChangeFocus"),
    wineFunction(dialogSource, "DIALOG_FixChildrenOnChangeFocus")
      .replace("DIALOG_FixChildrenOnChangeFocus", "dialog_fix_focus"),
    (isDialogMessage.slice(0, tabStart) + tabCode + isDialogMessage.slice(tabEnd))
      .replace("    if (!IsWindow( hwndDlg ))", "    if (!msg || !IsWindow( hwndDlg ))")
      .replace("    if (NtUserCallMsgFilter( msg, MSGF_DIALOGBOX )) return TRUE;\n\n", "")
      .replace("DIALOG_FindMsgDestination", "dialog_message_target")
      .replaceAll("NtUserGetAncestor", "GetAncestor").replaceAll("NtUserGetKeyState", "GetKeyState")
      .replaceAll("NtUserSetFocus", "SetFocus")
      .replaceAll("DIALOG_FixChildrenOnChangeFocus", "dialog_fix_focus").replaceAll("DIALOG_IsAccelerator", "dialog_accelerator")
      .replace("DIALOG_IdToHwnd(hwndDlg, LOWORD(dw), TRUE)", "dialog_find_control(hwndDlg, LOWORD(dw))")
      .replace("lstrlenW (buffer)", "dialog_text_length(buffer)"),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-dialog-text.inc"), [
    ...["GetDlgItemTextW","SetDlgItemTextW"].map(name=>wineFunction(dialogSource,name)),
  ].join("\n\n"));
  const dialogText=readText(dialogSource);
  const radioGroupEnd=indexOf(dialogText,"} RADIOGROUP;")+"} RADIOGROUP;".length;
  writeFileSync(join(work,"wine-user32-dialog-buttons.inc"), [
    dialogText.slice(dialogText.lastIndexOf("typedef struct",radioGroupEnd),radioGroupEnd),
    ...["CheckDlgButton","IsDlgButtonChecked","CheckRB","CheckRadioButton"]
      .map(name=>wineFunction(dialogSource,name)),
  ].join("\n\n"));
  const windowSource=join(wine,"dlls/user32/win.c");
  const dpiSource=join(wine,"dlls/user32/sysparams.c");
  const dpiHeader=readText(join(wine,"include/ntuser.h"));
  writeFileSync(join(work,"wine-user32-dpi.inc"), [
    dpiHeader.slice(indexOf(dpiHeader,"#define MAKE_NTUSER_DPI_CONTEXT"),
                    indexOf(dpiHeader,"/* message spy definitions */")),
    ...["SYSPARAMS_LogFont32WTo32A","SYSPARAMS_LogFont32ATo32W","SYSPARAMS_NonClientMetrics32WTo32A",
        "SYSPARAMS_NonClientMetrics32ATo32W","SystemParametersInfoA"].map(name=>wineFunction(dpiSource,name)),
    kernelbase("string","CharNextExA CharNextA"),
    wineFunction(dpiSource,"get_ntuser_dpi_context"),
    wineFunction(dpiSource,"is_valid_dpi_awareness_context"),
    ...["SetProcessDpiAwarenessInternal","GetAwarenessFromDpiAwarenessContext","AreDpiAwarenessContextsEqual",
        "GetDpiFromDpiAwarenessContext","IsValidDpiAwarenessContext",
        "SetProcessDPIAware","IsProcessDPIAware"].map(name=>wineFunction(dpiSource,name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-draw-text.inc"),
    wineFunction(join(wine,"dlls/user32/text.c"),"DrawTextW")
      .replace("DRAWTEXTPARAMS dtp;\n\n    memset (&dtp, 0, sizeof(dtp));","DRAWTEXTPARAMS dtp = {0};"));
  const resourcePath="dlls/user32/resource.c";
  writeFileSync(join(work,"wine-user32-accelerators.inc"), [
    section(resourcePath,"/* this is the 8 byte accel struct", "} PE_ACCEL;"),
    wineFunction(join(wine,resourcePath),"LoadAcceleratorsW")
      .replace("if (!count) return 0;", "if (!pe_table || !count || count > ACCELERATOR_COUNT_MAX) return 0;")
      .replace("NtUserCreateAcceleratorTable(", "CreateAcceleratorTableW("),
  ].join("\n\n"));
  const sysparams = readText(join(wine,"dlls/win32u/sysparams.c"));
  writeWindowsTheme(work);
  // Read the same initial keyboard, mouse and visual preferences as Wine's
  // win32u. Restrict the scalar entries to queries returning a single DWORD.
  const prefs = sysparams.match(/static BYTE user_prefs\[8\] = \{ ([^}]+) \}/)[1].split(",").map(Number);
  const defaults = new Map();
  for (const [,name,index,bit] of sysparams.matchAll(/^static USERPREF_ENTRY\( (\w+),\s+(\d+), (0x[\da-f]+) \);/gm))
    defaults.set(name, prefs[index] & Number(bit) ? "TRUE" : "FALSE");
  const scalars = new Set([
    "KEYBOARDDELAY","KEYBOARDSPEED","MENUSHOWDELAY","MOUSEHOVERHEIGHT","MOUSEHOVERWIDTH",
    "MOUSEHOVERTIME","MOUSESPEED","MOUSETRAILS","WHEELSCROLLCHARS","WHEELSCROLLLINES",
    "CARETWIDTH","FOCUSBORDERWIDTH","FOCUSBORDERHEIGHT","FOREGROUNDFLASHCOUNT",
    "FOREGROUNDLOCKTIMEOUT","MOUSECLICKLOCKTIME","DRAGFULLWINDOWS","KEYBOARDPREF","SCREENREADER",
  ]);
  for (const [,name,value] of sysparams.matchAll(/^static (?:UINT|BOOL|DWORD)_ENTRY\( (\w+), (\d+|TRUE|FALSE),/gm))
    if (scalars.delete(name)) defaults.set(name,value);
  if (scalars.size || !defaults.has("KEYBOARDCUES") || prefs.length!==8)
    throw Error("Missing Wine system parameter defaults");
  writeFileSync(join(work,"wine-user32-preferences.inc"), Array.from(defaults, ([name,value])=>
    "#ifdef SPI_GET"+name+"\ncase SPI_GET"+name+": if (!out) break; *(DWORD *)out="+value+"; return TRUE;\n#endif\n").join(""));
  const messages = readText(join(wine,"dlls/win32u/message.c"));
  const pointerFlags = indexOf(messages,"#define SET(msg)");
  const dragMessages = readText(join(wine,"include/winuser.rh")).match(
    /^#define WM_(?:DROPOBJECT|QUERYDROPOBJECT|DRAGLOOP|DRAGSELECT|DRAGMOVE)\s+0x\w+/gm);
  if (dragMessages?.length!==5) throw Error("Missing Wine legacy drag message definitions");
  writeFileSync(join(work,"wine-user32-pointer-messages.inc"),
    dragMessages.join("\n")+"\n"+messages.slice(pointerFlags,indexOf(messages,"#undef SET",pointerFlags))+"#undef SET\n");
  writeFileSync(join(work,"wine-user32-properties.inc"), [
    "GetPropW", "SetPropW", "RemovePropW", "GetPropA", "SetPropA", "RemovePropA",
  ].map(name=>wineFunction(join(wine,"dlls/user32/property.c"),name)).join("\n\n"));
  writeFileSync(join(work,"wine-user32-amd64.inc"), [
    ...["DIALOG_GetNextTabItem","GetNextDlgTabItem"].map(name=>wineFunction(dialogSource,name)),
    ...["VkKeyScanW","VkKeyScanA","VkKeyScanExA"].map(name=>
      wineFunction(join(wine,"dlls/user32/input.c"),name)
        .replace("WORD WINAPI VkKeyScanExA","SHORT WINAPI VkKeyScanExA")
        .replace("NtUserVkKeyScanEx","VkKeyScanExW").replace("NtUserGetKeyboardLayout","GetKeyboardLayout")),
    wineFunction(join(wine,"dlls/win32u/window.c"),"get_window_info")
      .replace("static BOOL get_window_info(", "BOOL WINAPI GetWindowInfo(")
      .replace("struct window_rects rects;", "struct { RECT window, client; } rects;")
      .replace("!get_window_rects( hwnd, COORDS_SCREEN, &rects, get_thread_dpi() )",
        "!GetWindowRect(hwnd,&rects.window) || !GetClientRect(hwnd,&rects.client)")
      .replace("    info->rcWindow", "    MapWindowPoints(hwnd,0,(POINT *)&rects.client,2);\n$&")
      .replaceAll("get_window_long(", "GetWindowLongW(")
      .replace("get_active_window()", "GetActiveWindow()")
      .replace("get_class_long( hwnd, GCW_ATOM, FALSE )", "GetClassLongPtrW(hwnd,GCW_ATOM)"),
    wineFunction(windowSource,"BringWindowToTop").replace("NtUserSetWindowPos","SetWindowPos"),
    ...["IsIconic","IsZoomed"].map(name=>wineFunction(windowSource,name)),
    ...["MonitorFromRect","MonitorFromPoint","MonitorFromWindow","GetMonitorInfoW","GetMonitorInfoA"].map(name=>wineFunction(join(wine,"dlls/user32/sysparams.c"),name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-adjust-window.inc"), [
    wineFunction(join(wine,"dlls/win32u/defwnd.c"),"adjust_window_rect")
      .replace("BOOL adjust_window_rect(", "BOOL WINAPI AdjustWindowRectExForDpi(")
      // The freestanding PE32 build has no implicit memset. A successful
      // SPI_GETNONCLIENTMETRICS query fills the whole structure.
      .replace("ncm = {.cbSize = sizeof(ncm)};", "ncm;\n    ncm.cbSize = sizeof(ncm);")
      .replace("NtUserSystemParametersInfoForDpi( SPI_GETNONCLIENTMETRICS, 0, &ncm, 0, dpi );",
        "if (!SystemParametersInfoForDpi( SPI_GETNONCLIENTMETRICS, 0, &ncm, 0, dpi )) return FALSE;")
      .replaceAll("get_system_metrics(", "GetSystemMetrics("),
    wineFunction(join(wine,"dlls/user32/sysparams.c"),"AdjustWindowRect")
      .replace("NtUserAdjustWindowRect","AdjustWindowRectExForDpi"),
  ].join("\n\n"));
  const ntuserHeader=readText(join(wine,"include/ntuser.h"));
  const userPrivate=readText(join(wine,"dlls/user32/user_private.h"));
  const declaration=(s,name)=>{
    const start=indexOf(s,name+"\n{");
    return s.slice(start,indexOf(s,"\n};",start)+3);
  };
  writeFileSync(join(work,"wine-user32-ansi-types.inc"),[
    declaration(ntuserHeader,"enum wm_char_mapping"),
    declaration(userPrivate,"struct wm_char_mapping_data"),
  ].join("\n\n"));
  // Keep Wine's per-thread lead and trail bytes with the other USER thread state.
  writeFileSync(join(work,"wine-user32-ansi.inc"),[
    "get_input_codepage","get_pending_wmchar","map_wparam_WtoA","map_wparam_AtoW",
    "PostMessageA","PostThreadMessageA","GetMessageA","PeekMessageA",
  ].map(name=>wineFunction(join(wine,"dlls/user32/message.c"),name)
    .replace("NtUserGetKeyboardLayout","GetKeyboardLayout")
    .replace("NtUserPostThreadMessage","PostThreadMessageW")
    .replace("get_wmchar_data()","get_wmchar_data(FALSE)")
    .replace(/HeapAlloc\( GetProcessHeap\(\), HEAP_ZERO_MEMORY, sizeof\(\*data\) \)/,"get_wmchar_data(TRUE)")
    .replace(/\s+NtUserGetThreadInfo\(\)->wmchar_data = \(UINT_PTR\)data;/,"")).join("\n\n"));
  const editSource="dlls/user32/edit.c";
  writeFileSync(join(work,"wine-user32-edit.inc"),["EDIT_EM_GetSel","EDIT_EM_SetLimitText"].map(
    name=>wineFunction(join(wine,editSource),name)).join("\n\n"));
  writeFileSync(join(work,"wine-user32-mouse-pointer.inc"),[
    wineFunction(join(wine,"dlls/win32u/message.c"),"pointer_buttons_from_mouse_buttons"),
    ...["EnableMouseInPointer","IsMouseInPointerEnabled"].map(name=>
      wineFunction(join(wine,"dlls/win32u/input.c"),"NtUser"+name).replace("NtUser"+name,name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-pointer-info.inc"),[
    ...["GetPointerInfo","GetPointerInfoHistory","GetPointerFrameInfo","GetPointerFrameInfoHistory"]
      .map(name=>wineFunction(join(wine,"dlls/user32/misc.c"),name)),
    ...["GetPointerPenInfo","GetPointerPenInfoHistory","GetPointerFramePenInfo","GetPointerFramePenInfoHistory",
        "GetPointerTouchInfo","GetPointerTouchInfoHistory","GetPointerFrameTouchInfo","GetPointerFrameTouchInfoHistory"]
      .map(name=>wineFunction(join(wine,"dlls/user32/input.c"),name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-menu-items.inc"),
    ["MENU_NormalizeMenuItemInfoStruct","GetMenuItemInfoW","SetMenuItemInfoW","InsertMenuItemW",
     "GetMenuStringW","IsMenu","MENU_mnu2mnuii","InsertMenuW","AppendMenuW","ModifyMenuW","CheckMenuRadioItem"].map(
      name=>wineFunction(join(wine,"dlls/user32/menu.c"),name)
        // Compact HMENUs are guest pointers, not 32-bit server handles.
        .replace("UlongToHandle( id )","(HMENU)id")).join("\n\n"));
  writeFileSync(join(work,"wine-user32-xaml-input.inc"), [
    wineFunction(join(wine,"dlls/user32/message.c"),"InSendMessage"),
    wineFunction(windowSource,"FindWindowW"),
    wineFunction(windowSource,"FindWindowA"),
    ...["EnumDisplaySettingsW","EnumDisplaySettingsA","EnumDisplaySettingsExA","EnumDisplayDevicesA"]
      .map(name=>wineFunction(join(wine,"dlls/user32/sysparams.c"),name)
        .replace("UNICODE_STRING nameW;", "UNICODE_STRING nameW={0};\n    if (!lpDevMode || lpDevMode->dmSize < FIELD_OFFSET(DEVMODEA,dmICMMethod)) return FALSE;")
        .replace("UNICODE_STRING deviceW;", "UNICODE_STRING deviceW={0};\n    if (!info || info->cb < offsetof(DISPLAY_DEVICEA,DeviceID)) return FALSE;")
        .replace("RtlCreateUnicodeStringFromAsciiz(&nameW, lpszDeviceName);",
          "{ if (!RtlCreateUnicodeStringFromAsciiz(&nameW, lpszDeviceName)) return FALSE; }")
        .replace("RtlCreateUnicodeStringFromAsciiz( &deviceW, device );",
          "{ if (!RtlCreateUnicodeStringFromAsciiz( &deviceW, device )) return FALSE; }")
        .replace("memset(&devmodeW,", "__builtin_memset(&devmodeW,")),
    ...["GetKeyboardType","MapVirtualKeyW","MapVirtualKeyExA","MapVirtualKeyA","ToUnicode"]
      .map(name=>wineFunction(join(wine,"dlls/user32/input.c"),name)),
    wineFunction(join(wine,"dlls/user32/input.c"),"GetLastInputInfo"),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-message-state.inc"), [
    wineFunction(join(wine,"dlls/user32/winstation.c"),"GetUserObjectInformationA")
      .replaceAll("NtUserGetObjectInformation(","GetUserObjectInformationW("),
    ...["GetMessageTime","GetMessageExtraInfo","MsgWaitForMultipleObjects"].map(name=>wineFunction(join(wine,"dlls/user32/message.c"),name)),
    ...["GetCaretBlinkTime","SetCaretBlinkTime"].map(name=>wineFunction(join(wine,"dlls/win32u/input.c"),"NtUser"+name)
      .replace("NtUser"+name,name)
      .replace("return caret.timeout;", "return InterlockedCompareExchange(&caret.timeout,0,0);")
      .replace("caret.timeout = time;", "InterlockedExchange(&caret.timeout,time);")),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-user32-dispatch.inc"),
    wineFunction(join(wine,"dlls/win32u/input.c"),"NtUserScheduleDispatchNotification")+"\n"+
    wineFunction(join(wine,"dlls/user32/input.c"),"DelegateInput").replace("DelegateInput(","wine_delegate_input(")+"\n"+
    wineFunction(join(wine,"dlls/user32/input.c"),"UndelegateInput"));
  writeFileSync(join(work,"wine-child-window-point.inc"),[
    wineFunction(join(wine,"dlls/win32u/window.c"),"NtUserChildWindowFromPointEx")
      .replace("get_client_rect( parent, &rect, get_thread_dpi() )","GetClientRect(parent,&rect)")
      .replace("get_window_rect_rel( list[i], COORDS_PARENT, &rect, get_thread_dpi() )",
        "child_rect(parent,list[i],&rect)")
      .replaceAll("get_window_long(", "GetWindowLongW(")
      .replace("free( list )", "HeapFree(GetProcessHeap(),0,list)"),
    wineFunction(join(wine,"dlls/win32u/window.c"),"NtUserRealChildWindowFromPoint"),
    ...["ChildWindowFromPoint","ChildWindowFromPointEx","RealChildWindowFromPoint"]
      .map(name=>wineFunction(windowSource,name)),
  ].join("\n"));
  writeFileSync(join(work,"wine-control-classes.inc"),
    wineFunction(join(wine,"dlls/user32/class.c"),"is_comctl32_class"));
  const uiToolsPath=join(wine,"dlls/user32/uitools.c");
  const uiToolsSource=readText(uiToolsPath);
  // Wine uses a process-wide pen cache. The guest owns each temporary
  // pen until the previous DC selection has been restored.
  const diagEdge=wineFunction(uiToolsPath,"UITOOLS95_DrawDiagEdge")
    .replace("SelectObject(hdc, hpsave);","$&\n        DeleteObject(hp);")
    .replace("SelectObject(hdc, SavePen);",
      "$&\n    if (InnerI!=-1) DeleteObject(InnerPen);\n    if (OuterI!=-1) DeleteObject(OuterPen);");
  writeFileSync(join(work,"wine-user32-edges.inc"),[
    uiToolsSource.slice(indexOf(uiToolsSource,"static const signed char LTInnerNormal[]"),
      indexOf(uiToolsSource,"#define COLOR_MAX")),
    diagEdge,wineFunction(uiToolsPath,"UITOOLS95_DrawRectEdge"),wineFunction(uiToolsPath,"DrawEdge"),
  ].join("\n"));
  const userSources=[
      ["user32/class.c", "RegisterClassW RegisterClassA UnregisterClassA GetClassInfoW GetClassInfoA"],
      ["user32/win.c", "CreateWindowExW CreateWindowExA GetWindowRgnBox"],
      ["user32/message.c", "GetMessageW"],
      ["kernelbase/string.c", "CharNextW"],
      ["user32/uitools.c", "FillRect FrameRect InvertRect SetRect SetRectEmpty CopyRect IsRectEmpty EqualRect PtInRect OffsetRect InflateRect IntersectRect SubtractRect UnionRect"],
      [
        "user32/menu.c",
        "MENU_ParseResource MENUEX_ParseResource LoadMenuIndirectW LoadMenuIndirectA LoadMenuA LoadMenuW",
      ],
  ];
  const userImports=["guest-gui.obj", "gdi32.lib", "kernel32.lib", "ntdll.lib", "advapi32.lib"];
  library("user32",userSources,userImports);
  library("wtsapi32", [
    ["wtsapi32/wtsapi32.c", "WTSEnumerateProcessesW WTSFreeMemory WTSFreeMemoryExW WTSFreeMemoryExA WTSQuerySessionInformationW WTSQuerySessionInformationA"],
  ], ["kernel32.lib","kernelbase.lib","ntdll.lib","user32.lib"]);
  prepareImeWindows(wine,work,wineFunction);
  library("imm32", [["imm32/imm.c", [
    "ImmDisableLegacyIME ImmGetContext ImmReleaseContext",
    "ImmAssociateContext enum_associate_context ImmAssociateContextEx",
    "ImmCreateIMCC ImmDestroyIMCC ImmLockIMCC ImmUnlockIMCC ImmGetIMCCLockCount ImmGetIMCCSize ImmReSizeIMCC",
    "ImmLockIMC ImmUnlockIMC ImmGetIMCLockCount",
    "ImmGetOpenStatus ImmSetOpenStatus ImmGetConversionStatus ImmSetConversionStatus",
    "CopyCompStringIMEtoClient CopyCompAttrIMEtoClient CopyCompClauseIMEtoClient CopyCompOffsetIMEtoClient",
    "ImmGetCompositionStringT ImmGetCompositionStringW ImmGetCompositionStringA",
  ].join(" ")]], ["guest-gui.obj","kernel32.lib","user32.lib","advapi32.lib","ucrtbase.lib"]);
  prepareOleacc(wine,work,wineFunction);
  writeFileSync(join(work,"oleacc-combase.def"),
    "LIBRARY combase.dll\nEXPORTS\nCreateStreamOnHGlobal\nCoMarshalInterface\nCoUnmarshalInterface\nCoReleaseMarshalData\n");
  runZig("dlltool","-m","i386:x86-64","-d","oleacc-combase.def","-l","oleacc-combase.lib");
  library("oleacc",[],["kernel32.lib","user32.lib","oleaut32.lib","ucrtbase.lib","oleacc-combase.lib"]);
  prepareDirectInput(wine,work,wineFunction);
  library("dinput8",[],["guest-gui.obj","kernel32.lib","user32.lib","ntdll.lib"]);
  library("shlwapi", [
    ["shcore/main.c","SHAnsiToUnicode SHUnicodeToAnsi"],
    ["ntdll/wcstring.c","wcscmp"],
    ["shlwapi/string.c","DoesStringRoundTripW"],
    ["shlwapi/path.c","PathIsDirectoryW"],
    ["shlwapi/ordinal.c","ConvertHue ColorHLSToRGB ColorRGBToHLS"],
    ["shlwapi/ordinal.c", "SHUnregisterClassesW SHWeakQueryInterface SHWeakReleaseInterface SHCreatePropertyBagOnRegKey"],
    ["ntdll/string.c", "memcpy memmove"],
    ["ntdll/wcstring.c", "wcslen wcscpy _wcsnicmp wcscat wcschr wcspbrk wcsrchr wcsncmp wcsstr wcsnlen wcscspn"],
    ["kernelbase/string.c", "StrToInt64ExW StrToIntExW StrCpyNW StrDupW StrChrW StrRChrW " +
      "StrChrIW StrChrNW StrStrW StrPBrkW StrCSpnW StrTrimW StrCmpNW StrCmpNIW StrCmpW " +
      "StrCmpIW StrStrIW StrRStrIW StrStrNIW StrCpyNXW StrToIntW StrCmpNCW StrCmpNICW StrCmpICW"],
    ["kernelbase/path.c", "is_drive_specA PathIsUNCA PathFindFileNameA PathFindExtensionA PathRemoveFileSpecA PathStripPathA PathCombineA PathAppendA"],
    ["kernelbase/path.c", "PathFindExtensionW PathFindFileNameW PathRemoveExtensionW PathIsFileSpecW PathIsUNCServerShareW PathCanonicalizeW get_scheme_code ParseURLW PathIsURLW UrlIsW UrlIsOpaqueW get_utf8_len UrlUnescapeW url_needs_escape UrlEscapeW is_escaped_drive_spec PathCreateFromUrlW PathCreateFromUrlAlloc"],
  ], ["shlwapi-strret.obj", "kernel32.lib", "kernelbase.lib", "ntdll.lib", "advapi32.lib", "user32.lib", "gdi32.lib"]);
  buildFullDwrite(zig, wine, work, join(out, "directwrite"));
  writeFileSync(join(work,"wine-uxtheme-metrics.inc"),wineFunction(join(wine,"dlls/uxtheme/metric.c"),"GetThemeSysFont")
    .replace("    PTHEME_PROPERTY tp;\n", "")
    .replace(/    if\(hTheme\) \{[\s\S]*?    if\(iFontID/,"    UINT id;\n    if (hTheme && FAILED(theme_class_id(hTheme,&id))) return E_HANDLE;\n    if (!plf) return E_POINTER;\n    if(iFontID"));
  const mmSync=readText(join(wine,"dlls/kernel32/sync.c"));
  writeFileSync(join(work,"wine-mm-limits.inc"),mmSync.match(/^#define MMSYSTIME_(?:MIN|MAX)INTERVAL .*$/gm).join("\n"));
  writeWaveOutput(wine,work,wineFunction);
  writeFileSync(join(work,"wine-midi-device.inc"),[
    "midiOutGetNumDevs", "midiOutGetDevCapsW", "midiOutGetDevCapsA",
    "midiOutPrepareHeader", "midiOutUnprepareHeader", "midiOutShortMsg", "midiOutLongMsg", "midiOutReset",
    "midiInGetNumDevs", "midiInGetDevCapsW", "midiInGetDevCapsA",
    "midiInPrepareHeader", "midiInUnprepareHeader", "midiInAddBuffer", "midiInStart", "midiInStop", "midiInReset",
  ].map(name=>wineFunction(join(wine,"dlls/winmm/winmm.c"),name)).join("\n"));
  library("winmm",[["winmm/playsound.c","PlaySoundW PlaySoundA sndPlaySoundW sndPlaySoundA"],
    ["kernel32/sync.c","timeGetTime timeGetSystemTime timeGetDevCaps timeBeginPeriod timeEndPeriod"]],
    ["guest-gui.obj","kernel32.lib","kernelbase.lib","ntdll.lib","user32.lib"]);
  {
    const main=join(wine,"dlls/mmdevapi/main.c"), source=readText(main);
    writeFileSync(join(work,"wine-mmdevapi.inc"),[
      source.slice(0,indexOf(source,"*/")+2),
      source.slice(indexOf(source,"typedef HRESULT (*FnCreateInstance)"),indexOf(source,"static INIT_ONCE init_once")),
      wineFunction(main,"DllGetClassObject").replace("InitOnceExecuteOnce(&init_once, init_driver, NULL, NULL);",""),
    ].join("\n"));
    writeFileSync(join(work,"mmdevapi-combase.def"),"LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\n");
    runZig("dlltool","-m","i386:x86-64","-d","mmdevapi-combase.def","-l","mmdevapi-combase.lib");
    library("mmdevapi",[],["kernel32.lib","mmdevapi-combase.lib","winmm.lib"]);
  }
  // Keep the media clock in 100 ns units. The browser's performance
  // counter can include the time origin, so scale the remainder separately.
  {
    const media=join(wine,"dlls/mfplat/mediatype.c");
    writeFileSync(join(work,"wine-mf-timing.inc"),[
      section("dlls/mfplat/mediatype.c","struct frame_rate\n{","#undef KNOWN_RATE\n};"),
      ...["known_rate_from_rate","known_rate_from_time","get_gcd"].map(n=>wineFunction(media,n)),
      wineFunction(media,"MFFrameRateToAverageTimePerFrame")
        .replace("    if ((entry =", "    if (!avgframetime) return E_POINTER;\n    if ((entry =")
        // Windows rounds even for noncanonical rates, including 48/2.
        .replace("denominator * (UINT64)10000000 / numerator",
          "(denominator * (UINT64)10000000 + numerator / 2) / numerator"),
      wineFunction(media,"MFAverageTimePerFrameToFrameRate")
        .replace("    if ((entry =", "    if (!numerator || !denominator) return E_POINTER;\n    if ((entry ="),
      wineFunction(join(wine,"dlls/mfplat/main.c"),"MFGetSystemTime")
        .replace("static LARGE_INTEGER frequency;", "LARGE_INTEGER frequency;")
        .replace("    if (!frequency.QuadPart)\n        QueryPerformanceFrequency(&frequency);",
          "    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return 0;")
        .replace("counter.QuadPart * 10000000 / frequency.QuadPart",
          "(UINT64)counter.QuadPart / frequency.QuadPart * 10000000 +\n" +
          "        (UINT64)counter.QuadPart % frequency.QuadPart * 10000000 / frequency.QuadPart"),
    ].join("\n"));
    const buffer=join(wine,"dlls/mfplat/buffer.c");
    writeFileSync(join(work,"wine-mf-buffer.inc"),[
      wineFunction(buffer,"memory_buffer_QueryInterface")
        .replace("    if (IsEqualIID", "    if (!out) return E_POINTER;\n    if (IsEqualIID"),
      ...["AddRef","Lock","Unlock","GetCurrentLength","SetCurrentLength","GetMaxLength"]
        .map(n=>wineFunction(buffer,"memory_buffer_"+n)),
      wineFunction(buffer,"MFCreateMemoryBuffer"),
      wineFunction(buffer,"MFCreateAlignedMemoryBuffer"),
    ].join("\n"));
    writeMediaFoundation(wine,work);
    writeFileSync(join(work,"mfplat-combase.def"),
      "LIBRARY combase.dll\nEXPORTS\nCoTaskMemAlloc\nCoTaskMemFree\nPropVariantCopy\nPropVariantClear\n");
    runZig("dlltool","-m","i386:x86-64","-d","mfplat-combase.def","-l","mfplat-combase.lib");
    library("mfplat",[],["kernel32.lib","msvcrt.lib","mfplat-combase.lib","guest-gui.obj"],"mfplat",
      {exportLine:readText(join(here,"mfplat-media.exports"))});
    library("mf",[],["kernel32.lib","msvcrt.lib"]);
  }
  // Both pointer widths compile this same Wine buffer implementation.
  writeFileSync(join(work,"wine-dsound.inc"),[
    ...["GetCaps","GetFormat","GetVolume","GetPan","GetFrequency","GetStatus","Initialize",
      "Lock","SetCurrentPosition"].map(name=>wineFunction(join(wine,"dlls/dsound/buffer.c"),"IDirectSoundBufferImpl_"+name)),
    ...["Compact","GetSpeakerConfig","SetSpeakerConfig","VerifyCertification"]
      .map(name=>wineFunction(join(wine,"dlls/dsound/dsound.c"),"IDirectSound8Impl_"+name)),
  ].join("\n"));
  library("dsound",[],["guest-gui.obj","kernel32.lib"]);
  // USER32 interns named properties on the guest desktop. Keep the Wine
  // value atoms and notification, and use the same property names directly.
  const themeSystem=join(wine,"dlls/uxtheme/system.c");
  writeFileSync(join(work,"wine-window-theme.inc"),[
    wineFunction(themeSystem,"UXTHEME_SetWindowProperty")
      .replace("if(pszValue)", "if(pszValue && *pszValue)")
      .replace("ATOM aProp","LPCWSTR aProp").replaceAll("(LPCWSTR)MAKEINTATOM(aProp)","aProp"),
    wineFunction(themeSystem,"SetWindowTheme")
      .replace("SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);",
        "{ set_override(hwnd,pszSubIdList); SendMessageW(hwnd, WM_THEMECHANGED, 0, 0); }")
      .replace("atSubAppName",'L"ux_subapp"').replace("atSubIdList",'L"ux_subidlst"'),
  ].join("\n"));
  prepareWininet(wine,work,wineFunction);
  library("wininet",[],["kernel32.lib","kernelbase.lib","ucrtbase.lib","shlwapi.lib"]);
  writeFileSync(join(work,"wine-wintrust.inc"),
    ["WTHelperProvDataFromStateData","WTHelperGetProvSignerFromChain","WTHelperGetProvCertFromChain"]
      .map(name=>wineFunction(join(wine,"dlls/wintrust/wintrust_main.c"),name)).join("\n"));
  library("wintrust",[],["kernel32.lib","kernelbase.lib"]);
  library("mpr",[],["kernel32.lib","kernelbase.lib"]);
  library("avicap32",[],["kernel32.lib","kernelbase.lib","user32.lib"]);
  library("avrt",[],["kernel32.lib"]);
  library("ncrypt",[],["kernel32.lib","kernelbase.lib"]);
  library("dbghelp",[
    ["dbghelp/pe_module.c","ImageDirectoryEntryToDataEx ImageDirectoryEntryToData"],
    ["dbghelp/dbghelp.c","SymGetOptions"],
  ],["ntdll.lib"]);
  const paintPath=join(wine,"dlls/uxtheme/buffer.c");
  const paint=readText(paintPath);
  writeFileSync(join(work,"wine-uxtheme-buffer.inc"),[
    paint.slice(0,indexOf(paint,"#include")),
    paint.slice(indexOf(paint,"struct paintbuffer\n"),indexOf(paint,"static void free_paintbuffer"))
      .replace("void *bits;","void *bits; BP_BUFFERFORMAT format;"),
    wineFunction(paintPath,"free_paintbuffer")
      .replace("    DeleteObject(buffer->bitmap);\n    DeleteDC(buffer->memorydc);",
               "    DeleteDC(buffer->memorydc);\n    if (buffer->bitmap) DeleteObject(buffer->bitmap);")
      .replace("free(buffer);","HeapFree(GetProcessHeap(),0,buffer);"),
    wineFunction(paintPath,"get_buffer_obj").replace("return handle;","return (struct paintbuffer *)handle;"),
    wineFunction(paintPath,"BeginBufferedPaint")
      .replace("!targetdc || IsRectEmpty(rect)","!targetdc || !rect || IsRectEmpty(rect)")
      .replace("buffer = malloc(sizeof(*buffer));",
        "buffer = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*buffer));\n    if (!buffer) return NULL;\n    buffer->format = format;")
      .replace("    switch (format)", "    if (!buffer->memorydc) { free_paintbuffer(buffer); return NULL; }\n    switch (format)")
      .replace("DeleteObject(SelectObject(buffer->memorydc, buffer->bitmap));",
        "if (!SelectObject(buffer->memorydc, buffer->bitmap)) { free_paintbuffer(buffer); return NULL; }")
      .replace("    *retdc = buffer->memorydc;", "    if (retdc) *retdc = buffer->memorydc;"),
    ...["BufferedPaintInit","BufferedPaintUnInit","EndBufferedPaint","GetBufferedPaintBits","GetBufferedPaintDC",
        "GetBufferedPaintTargetDC","GetBufferedPaintTargetRect","BeginBufferedAnimation",
        "BufferedPaintRenderAnimation","BufferedPaintStopAllAnimations","EndBufferedAnimation"]
      .map(name=>wineFunction(paintPath,name)),
    wineFunction(join(wine,"dlls/uxtheme/draw.c"),"DrawThemeParentBackground"),
    wineFunction(join(wine,"dlls/uxtheme/draw.c"),"DrawThemeText")
      .replace("rt = *pRect;", "if (!pRect) return hTheme ? E_POINTER : E_HANDLE;\n    rt = *pRect;"),
  ].join("\n"));
  library("uxtheme",[],["user32.lib","kernel32.lib","kernelbase.lib","gdi32.lib","ucrtbase.lib"]);
  writeFileSync(join(work, "shcore-combase.def"),
    "LIBRARY combase.dll\nEXPORTS\nCoInitializeEx\nCoUninitialize\nRoGetAgileReference\nCLSIDFromString\nStringFromGUID2\n");
  runZig("dlltool", "-m", "i386:x86-64", "-d", "shcore-combase.def", "-l", "shcore-combase.lib");
  writeMsctf(wine, work, wineFunction);
  library("msctf",[],
    ["guest-gui.obj","oleaut32.lib","user32.lib","kernel32.lib","kernelbase.lib","ntdll.lib","ucrtbase.lib"]);
  library("shcore", [
    ["shcore/main.c","SHAnsiToUnicode SHUnicodeToAnsi IsOS"],
    ["shlwapi/ordinal.c","IUnknown_GetClassID GUIDFromStringW SHQueueUserWorkItem"],
    ["shlwapi/path.c","PathBuildRootW PathBuildRootA"],
    ["ntdll/string.c", "memcpy memmove memcmp memset_aligned_32 memset"],
  ], ["kernel32.lib","user32.lib","advapi32.lib","ucrtbase.lib","shcore-combase.lib","guest-gui.obj"]);
  buildUiautomationcore(zig, wine, work, out, wineFunction);
  prepareGdiplusBitmap(wine, work, wineFunction);
  library("gdiplus", [
    ["ntdll/string.c", "memcpy memset_aligned_32 memset memcmp strlen"],
    ["gdiplus/gdiplus.c", "GdipAlloc GdipFree"],
  ], ["kernel32.lib", "gdi32.lib", "user32.lib", "msvcrt.lib", "guest-gui.obj", ...buildPngReader(wine,work,runZig,"x86_64")]);
  prepareWicStream(wine,work);
  library("windowscodecs",[],["kernel32.lib","msvcrt.lib","shcore.lib","gdiplus.lib"]);
  if (visibleChildWindowsFixture)
    library("user32",userSources,userImports,"user32-visible-children-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE"],exportLine:""});
  if (upDownUser32Fixture)
    library("user32",userSources,userImports,"user32-updown-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE","-DEXECUTE_USER32_UPDOWN_FIXTURE"],
       exportLine:""});
  if (ownerModalUser32Fixture)
    library("user32",userSources,userImports,"user32-owner-modal-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE","-DEXECUTE_USER32_OWNER_MODAL_FIXTURE"],
       exportLine:"ExecuteEnterOwnerModalFixture"});
  if (editUser32Fixture)
    library("user32",userSources,userImports,"user32-edit-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE","-DEXECUTE_USER32_EDIT_FIXTURE"],
       exportLine:""});
  if (childPositionFixture)
    library("user32",userSources,userImports,"user32-child-position-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE","-DEXECUTE_USER32_EDIT_FIXTURE",
                "-DEXECUTE_USER32_OWNER_MODAL_FIXTURE","-DEXECUTE_USER32_CHILD_POSITION_FIXTURE"],
       exportLine:"ExecuteEnterOwnerModalFixture"});
  if (modelessDialogFixture)
    library("user32",userSources,userImports,"user32-modeless-dialog-fixture",
      {defines:["-DEXECUTE_USER32_VISIBLE_CHILD_FIXTURE","-DEXECUTE_USER32_NOTIFY_FIXTURE",
                "-DEXECUTE_USER32_MODELESS_DIALOG_FIXTURE","-DEXECUTE_USER32_OWNER_MODAL_FIXTURE"],
       exportLine:"ExecuteCreateOwnedDialogFixture\nExecuteCreateOwnedDialogTemplateFixture\nExecuteEnterOwnerModalFixture"});
  if (user32NotifyFixture)
    library("user32",userSources,userImports,"user32-notify-fixture",
      {defines:["-DEXECUTE_USER32_NOTIFY_FIXTURE"],exportLine:""});
  if (wineGdiWindowFixture) {
    // GetCurrentObject in the pristine Wine frontend is deliberately not
    // exported from our compact GDI32; add only a link-time import, not a
    // second DLL, fallback stub, or change to compact exports.
    writeFileSync(join(work,"wine-gdi-window-import.def"),"LIBRARY gdi32.dll\nEXPORTS\nGetCurrentObject\n");
    runZig("dlltool","-m","i386:x86-64","-d","wine-gdi-window-import.def","-l","wine-gdi-window-import.lib");
    library("user32",userSources,[...userImports,"wine-gdi-window-import.lib"],"user32-wine-gdi-window-fixture",
      {defines:["-DEXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE"],exportLine:""});
  }
}
