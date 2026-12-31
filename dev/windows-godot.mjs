// SPDX-License-Identifier: MIT
// Only the portable Windows executable and selected project go into the
// guest. Import output, editor data and saved files stay in this tab.
import {existsSync,lstatSync,realpathSync} from "node:fs";
import {join,resolve} from "node:path";
import {appServer,walk} from "./windows-apps.mjs";
import {parseWindowsTestArgs,windowsTestPort,windowsTestRuntime,windowsTestUrl} from "./windows-test-runtime.mjs";

const defaults=resolve("build/godot");

export function godotInputs({exe=join(defaults,"Godot_v4.5.1-stable_win64.exe"),
    project=join(defaults,"projects/2d/pong"),play=false,manager=false,method="mobile"}={}) {
  if (!["mobile","forward_plus"].includes(method)) throw Error("Expected --method mobile or forward_plus.");
  if (manager && play) throw Error("Choose either the project manager or play mode.");
  if (!existsSync(exe) || !lstatSync(exe).isFile())
    throw Error("Pass --exe with the path to a Godot 4 Win64 executable. Missing "+exe);
  const base="C:\\Godot\\",path=base+"Godot.exe",cwd="C:\\Project";
  const inputs=[realpathSync(exe),Buffer.alloc(0)];
  const files=[{path,size:lstatSync(exe).size},{path:base+"_sc_",size:0}];
  const args=["--rendering-driver","vulkan","--rendering-method",method,"--single-window"];
  let prepare;
  if (manager) args.push("--project-manager");
  else {
    if (!existsSync(project) || !lstatSync(project).isDirectory())
      throw Error("Pass --project with the folder containing project.godot. Missing "+project);
    const root=realpathSync(project);
    walk(root,(name,dir)=>!(dir && /(^|\/)\.(git|godot|hg|svn)$/i.test(name)),(name,source)=>{
      if (realpathSync(source)!==source || /[\\:]/.test(name)) throw Error("Invalid guest file "+name);
      inputs.push(source);
      files.push({path:cwd+"\\"+name.replaceAll("/","\\"),size:lstatSync(source).size});
    });
    if (!files.some(f=>f.path===cwd+"\\project.godot")) throw Error("Missing project.godot under "+root);
    args.push("--path",cwd);
    if (play) prepare={path,cwd:base,args:["--headless","--path",cwd,"--import"]};
    else {
      args.push("--editor");
      // Godot forwards --rendering-method to tools but not the game started
      // by F5. Keep the project and any user-provided override intact.
      const override=cwd+"\\override.cfg";
      if (!files.some(f=>f.path.toLowerCase()===override.toLowerCase())) {
        const data=Buffer.from(['[rendering]','renderer/rendering_method="'+method+'"',
          'renderer/rendering_method.mobile="'+method+'"','rendering_device/driver.windows="vulkan"',''].join("\n"));
        inputs.push(data);
        files.push({path:override,size:data.length});
      }
    }
  }
  const shortcut={app:"godot",label:"Godot",path,cwd:base,args};
  return {inputs,manifest:{files,fonts:{},shortcuts:[shortcut],prepare,isolated:"vulkan"}};
}

if (import.meta.main) {
  const values=parseWindowsTestArgs({
    exe:{type:"string"},project:{type:"string"},method:{type:"string"},
    "live-cpu":{type:"boolean"},
    play:{type:"boolean"},manager:{type:"boolean"},measure:{type:"string"},out:{type:"string"},
  });
  if (values.help) {
    console.log("pnpm dev:godot [--exe PATH_TO_WIN64_EXE] [--project PROJECT_DIR] [--play [--measure SECONDS [--out DIR]] | --manager]\n"+
      "               [--method mobile | forward_plus] [--runtime PATH] [--live-cpu] [--tier2|--no-tier2] [--no-tier3] [--trace-pulmu] [--port NUMBER] [--rebuild]\n"+
      "--live-cpu builds the current MoonBit CPU over a compatible Windows runtime for this launch.\n"+
      "Defaults to the editor with build/godot/projects/2d/pong. --play imports and runs the project.\n"+
      "Measure WebGPU bitmap delivery in a temporary headless browser. --out saves frames.json and window.png.");
  } else {
    const meter=values.measure!==undefined || values.out!==undefined ? await import("./godot-frames.mjs") : undefined;
    const duration=meter?.measurementMs(values);
    const port=windowsTestPort(values.port);
    const data=godotInputs(values);
    data.manifest.tier2=values.tier2;
    data.manifest.tier3=values.tier3;
    const runtime=realpathSync(windowsTestRuntime(values));
    const assets=values["live-cpu"] ? (await import("./pulmu-live.mjs")).liveCpuAssets(runtime) : undefined;
    const {server,entry}=appServer(runtime,data,assets);
    if (meter) await meter.measureGodot({server,entry,runtime},values,duration);
    else server.listen(port,"127.0.0.1",()=>{
      console.log("Godot · isolated Windows guest · Vulkan · "+(values.method??"mobile"));
      console.log(windowsTestUrl(server,entry,values));
      console.log("Startup can take several minutes. Reloading discards guest files. Close with Ctrl+C.");
    });
  }
}
