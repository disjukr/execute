// SPDX-License-Identifier: LGPL-2.1-or-later
import {copyFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand} from "../../build-tools.js";
import {wineSpec} from "../spec.js";

// Use Wine's matching headers for both sides of the opaque preparsed-data
// layout. Device requests still go through the guest's DeviceIoControl.
export function buildHid(zig,wine,work,out) {
  const run=(...args)=>runCommand([zig,...args],work);
  const dlls=join(wine,"dlls");
  for (const name of ["hidd","hidp"]) {
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-D__WINESRC__","-DWINE_NO_DEBUG_MSGS","-DWINE_NO_TRACE_MSGS",
        "-I",join(wine,"include"),"-I",join(wine,"include/msvcrt"),
        "-c",join(dlls,"hid",name+".c"),"-o",name+".obj");
  }
  const exports=[];
  for (const [key,{type}] of wineSpec(dlls,"hid",false))
    if (type==="stdcall" && !key.startsWith("#")) exports.push("/export:"+key);
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
      "/out:hid.dll",...exports,"hidd.obj","hidp.obj","kernel32.lib","ucrtbase.lib");
  copyFileSync(join(work,"hid.dll"),join(out,"hid.dll"));
}
