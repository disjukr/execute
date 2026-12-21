import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {trackbarSource} from "../comctl32-capsule/trackbar-build.mjs";

export function buildImageList32(wine,work,subclass,runZig,cc) {
  const read=name=>readFileSync(join(wine,"dlls/comctl32",name),"utf8").replaceAll("\r","");
  const source=read("imagelist.c");
  const begin=source.indexOf("#define MAX_OVERLAYIMAGE");
  const validate=source.indexOf("    BOOL valid;\n    __TRY",begin);
  const end=source.indexOf("    return valid;",validate);
  if (begin<0 || validate<0 || end<0) throw Error("Wine image list layout changed");
  const body=source.slice(begin,validate)+
    "    BOOL valid = himl && readable_magic(&himl->magic) && himl->magic == IMAGELIST_MAGIC;\n"+
    source.slice(end);
  writeFileSync(join(work,"wine-imagelist.inc"),body.replaceAll("comctl32_color.clrWindow","GetSysColor(COLOR_WINDOW)"));
  const controls=read("commctrl.c");
  const bootstrap=controls.match(/^(?:BOOL|VOID) WINAPI\s+(?:InitCommonControls(?:Ex)?|_TrackMouseEvent)\s*\([^]*?^\}/gm);
  if (bootstrap?.length!==3) throw Error("Wine common control entry points changed");
  // Wine loads common control classes on demand via RegisterClassNameW.
  // Keep the table in Wine's order, with only procedures built into this DLL.
  const helpers=controls.match(/^(?:BOOL|void) COMCTL32_(?:OpenThemeForWindow|CloseThemeForWindow|IsThemed|IsReflectedMessage)\([^]*?^\}/gm);
  const register=controls.match(/^BOOLEAN WINAPI RegisterClassNameW\([^]*?^\}/m);
  const progress=read("progress.c");
  const start=progress.indexOf("typedef struct\n{");
  if (helpers?.length!==4 || !register || start<0) throw Error("Wine common control classes changed");
  writeFileSync(join(work,"wine-commctrl.inc"),[
    ...bootstrap,...helpers,progress.slice(start),
    "BOOL register_trackbar_class(void);",
    "static void TRACKBAR_Register(void) { register_trackbar_class(); }",
    "static const struct { const WCHAR *nameW; void (*fn_register)(void); } classes[] = {",
    "    {PROGRESS_CLASSW, PROGRESS_Register},",
    "    {TRACKBAR_CLASSW, TRACKBAR_Register},","};",register[0]
  ].join("\n"));
  writeFileSync(join(work,"wine-trackbar.inc"),trackbarSource(wine));
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",
    join(import.meta.dirname,"../comctl32-capsule/trackbar-window.c"),"-o","trackbar32.obj");
  const exports=readFileSync(join(subclass,"subclass.def"),"utf8").trim().split("\n");
  const imports=["LIBRARY comctl32.dll","EXPORTS","SetWindowSubclass@16","RemoveWindowSubclass@12","DefSubclassProc@16"];
  for (const [,ordinal,name,args,alias] of read("comctl32.spec").matchAll(
      /^[ \t]*(\d+|@) stdcall (?:-noname )?((?:HIMAGELIST|ImageList)_\w+|InitCommonControls(?:Ex)?|_TrackMouseEvent|RegisterClassNameW)\(([^)]*)\)(?: (\w+))?/gm)) {
    const bytes=args ? args.split(/\s+/).length*4 : 0;
    imports.push(name+"@"+bytes);
    exports.push(`${name}=_${alias||name}@${bytes}`+(ordinal==="@" ? "" : " @"+ordinal));
  }
  writeFileSync(join(work,"comctl32-32.def"),exports.join("\n")+"\n");
  writeFileSync(join(work,"comctl32-imports.def"),imports.join("\n")+"\n");
  runZig("dlltool","-m","i386","-k","-d","comctl32-imports.def","-l","i386-comctl32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(import.meta.dirname,"imagelist.c"),"-o","imagelist32.obj");
}
