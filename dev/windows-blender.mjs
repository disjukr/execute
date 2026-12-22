// SPDX-License-Identifier: GPL-2.0-or-later
// Serve a single, offline guest. Never load the graphics DLLs into Node or
// put them beside a host executable. They are inputs to the in-memory drive.
import {createHash} from "node:crypto";
import {existsSync,lstatSync,readFileSync,realpathSync} from "node:fs";
import {join,resolve} from "node:path";
import {parseArgs} from "node:util";
import {appInputs,appServer} from "./windows-apps.mjs";
import {windowsTestPort,windowsTestRuntime} from "./windows-test-runtime.mjs";

// pal1000/mesa-dist-win 26.3.2, release-mingw, x64.
const checksums={
  "opengl32.dll":"9a7c39704934966ee5e4900df3b6db4e5b671ecef988368c3a8799c6df271331",
  "libgallium_wgl.dll":"6e239fa6e60d1a75034b2b0744a9e146d5c44bc99b969be7224bfc773bcd224b",
};

export function mesaFiles(directory) {
  return Object.entries(checksums).map(([name,expected])=>{
    const path=resolve(directory,name);
    if (!existsSync(path) || !lstatSync(path).isFile() || realpathSync(path)!==path)
      throw Error("Expected a local Mesa 26.3.2 x64 file at "+path);
    // Serve the verified bytes even if a file is replaced while the server runs.
    const data=readFileSync(path);
    if (createHash("sha256").update(data).digest("hex")!==expected)
      throw Error("Unexpected SHA-256 for Mesa 26.3.2 x64 "+name);
    return {name,data};
  });
}

export async function blenderInputs(mesa,programs=process.env.ProgramFiles??"C:/Program Files") {
  const libraries=mesa ? mesaFiles(mesa) : [];
  const folder=join(programs,"Blender Foundation","Blender 5.2");
  const data=await appInputs({open:"blender"},{blender:[folder]});
  const {manifest,inputs}=data;
  const shortcut=manifest.shortcuts[0];
  const base=shortcut.path.slice(0,shortcut.path.lastIndexOf("\\")+1);
  for (const {name,data} of libraries) {
    const path=base+name;
    if (manifest.files.some(f=>f.path.toLowerCase()===path.toLowerCase()))
      throw Error("A conflicting graphics library is installed beside Blender. "+name);
    inputs.push(data);
    manifest.files.push({path,size:data.length});
  }
  shortcut.cwd=base;
  manifest.isolated=mesa ? "opengl" : "vulkan";
  shortcut.args.push("--gpu-backend",manifest.isolated);
  return data;
}

if (import.meta.main) {
  const {values}=parseArgs({options:{
    mesa:{type:"string"},vulkan:{type:"boolean"},port:{type:"string"},
    pulmu:{type:"boolean"},rebuild:{type:"boolean"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("pnpm dev:blender [--vulkan | --mesa PATH_TO_X64] [--pulmu] [--port NUMBER] [--rebuild]\n"+
      "Requires Blender 5.2. The default OpenGL backend uses the x64 DLLs from mesa3d-26.3.2-release-mingw.7z.");
  } else {
    if (values.vulkan && values.mesa!==undefined) throw Error("Choose one graphics backend.");
    const port=windowsTestPort(values.port);
    const data=await blenderInputs(values.vulkan ? undefined : values.mesa || "build/mesa3d-26.3.2/x64");
    data.manifest.pulmu=values.pulmu;
    const {server,entry}=appServer(realpathSync(windowsTestRuntime(values.rebuild)),data);
    server.listen(port,"127.0.0.1",()=>{
      console.log("Blender 5.2 · isolated guest · offline "+(values.vulkan?"Vulkan":"software OpenGL"));
      console.log("http://127.0.0.1:"+server.address().port+entry);
      console.log("Startup can take several minutes. Reloading discards guest files. Close with Ctrl+C.");
    });
  }
}
