import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";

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
  writeFileSync(join(work,"wine-commctrl.inc"),bootstrap.join("\n"));
  const exports=readFileSync(join(subclass,"subclass.def"),"utf8").trim().split("\n");
  const imports=["LIBRARY comctl32.dll","EXPORTS","SetWindowSubclass@16","RemoveWindowSubclass@12","DefSubclassProc@16"];
  for (const [,ordinal,name,args,alias] of read("comctl32.spec").matchAll(
      /^[ \t]*(\d+|@) stdcall (?:-noname )?((?:HIMAGELIST|ImageList)_\w+|InitCommonControls(?:Ex)?|_TrackMouseEvent)\(([^)]*)\)(?: (\w+))?/gm)) {
    const bytes=args ? args.split(/\s+/).length*4 : 0;
    imports.push(name+"@"+bytes);
    exports.push(`${name}=_${alias||name}@${bytes}`+(ordinal==="@" ? "" : " @"+ordinal));
  }
  writeFileSync(join(work,"comctl32-32.def"),exports.join("\n")+"\n");
  writeFileSync(join(work,"comctl32-imports.def"),imports.join("\n")+"\n");
  runZig("dlltool","-m","i386","-k","-d","comctl32-imports.def","-l","i386-comctl32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(import.meta.dirname,"imagelist.c"),"-o","imagelist32.obj");
}
