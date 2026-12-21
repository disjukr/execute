// Build a PE helper, never a native host plugin. All imports go through
// the guest loader on the same architecture as the handler.
import { join,resolve } from "node:path";
import { mkdirSync,writeFileSync } from "node:fs";
import { runCommand } from "../../build-tools.js";

export function buildShellExtensions(zig, work, assets, tests) {
  const here = import.meta.dirname;
  const fixture = resolve(here,"../../tests/fixtures");
  const run = (...args) => runCommand([zig,...args],work);
  if (tests) mkdirSync(tests,{recursive:true});
  for (const [machine,target,prefix] of [["x64","x86_64",""],["x86","x86","i386-"]]) {
    const x86 = machine === "x86";
    function imports(dll, functions) {
      const stem = prefix + "shellext-" + dll;
      const lines = Object.entries(functions).map(([name,args]) => name + (x86 ? "@" + (args * 4) : ""));
      writeFileSync(join(work,stem+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+lines.join("\n")+"\n");
      run("dlltool","-m",x86 ? "i386" : "i386:x86-64","-k","-d",stem+".def","-l",stem+".lib");
      return stem+".lib";
    }
    const shared = [prefix+"kernel32.lib",
      imports("user32", {CreatePopupMenu:0,DestroyMenu:1,TrackPopupMenuEx:6,DispatchMessageW:1,
        PeekMessageW:5,TranslateMessage:1,GetMenuItemCount:1,DeleteMenu:3,AppendMenuW:4,InsertMenuW:5,
        RegisterClassW:1,CreateWindowExW:12,DestroyWindow:1,DefWindowProcW:4,RegisterClipboardFormatW:1}),
      imports("shell32", {SHParseDisplayName:5,ILFindLastID:1,ILFree:1,SHCreateDataObject:6,
        CommandLineToArgvW:2,SHCoCreateInstance:5,SHGetPathFromIDListW:2,DragQueryFileW:4})];
    const com = imports("ole32", {CoInitializeEx:2,CoUninitialize:0});
    function compile(source, name) {
      run("cc","-target",target+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-c",source,"-o",name+".obj");
    }
    const link = ["lld-link","/nodefaultlib","/manifest:no","/machine:"+machine,...(x86 ? ["/safeseh:no"] : [])];
    const host = prefix+"shell-menu";
    compile(join(here,"menu-host.c"),host);
    run(...link,"/subsystem:windows","/entry:start","/out:"+join(assets,host+".exe"),
      host+".obj",...shared,com,prefix+"advapi32.lib");
    if (tests) {
      const name = prefix+"shell-menu-handler";
      compile(join(fixture,"shell-menu-handler.c"),name);
      run(...link,"/dll","/noentry","/out:"+join(tests,name+".dll"),
        x86 ? "/export:DllGetClassObject=_DllGetClassObject@12" : "/export:DllGetClassObject",
        "/implib:"+name+".lib",name+".obj",...shared);
    }
  }
}
