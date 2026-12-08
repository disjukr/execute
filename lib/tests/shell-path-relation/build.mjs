import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

const [, ,target,...rest]=process.argv;
if (!target || rest.length) throw Error("usage: node lib/tests/shell-path-relation/build.mjs OUTPUT");
const out=resolve(target);
const work=mkdtempSync(join(tmpdir(),"execute-shell-path-relation-build-"));
const zig=process.env.ZIG??"zig", run=(...args)=>runCommand([zig,...args],work);
function imports(name,entries) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+entries.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  imports("kernel32",["GetCommandLineW","ExitProcess"]);
  imports("shell32",["ShellPathRelation850 @850 NONAME","SHGetFolderPathW"]);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror","-c",
    join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","kernel32.lib","shell32.lib");
  copyFileSync(join(work,"probe.exe"),join(out,"probe.exe"));
} finally { rmSync(work,{recursive:true,force:true}); }
