// SPDX-License-Identifier: MIT
import { render } from "@solidjs/web";
import { createSignal } from "solid-js";
import { ExecuteDesktop, type DesktopShortcut, type ExecuteShellIcons, type LaunchSpec } from "../browser/index";
import { profileRegistry } from "./chrome-profile";
import { tracePulmu } from "./pulmu-trace";
import { installedFiles, workspacePicker } from "./installed-files";
import { canonicalGuestPath } from "../wine/file-dialog/workspace-picker.js";
import "../browser/style.css";

type App = "sumatra" | "bandizip" | "bandiview" | "blender";
type Task = App | "convert" | "render";
type Inputs = {
  tier2?: boolean;
  tier3?: import("../browser/index").ExecuteDesktopProps["tier3"];
  icons?: ExecuteShellIcons;
  files: {path:string;size:number}[];
  fonts: Record<string,string>;
  open?: Task | "file";
} & (
  | {isolated?:"opengl"; shortcuts:(DesktopShortcut & {app:App})[]; prepare?:never}
  | {isolated:"vulkan"; shortcuts:[DesktopShortcut & {app:"blender" | "godot"}]; prepare?:LaunchSpec}
  | {isolated:"d3d11"; shortcuts:[DesktopShortcut & {app:"helltaker"}]; prepare?:never}
);
const status=document.querySelector("output")!;
const root="C:\\Samples\\";

function clearDownloads() {
  for (const link of status.querySelectorAll<HTMLAnchorElement>("a[download]")) URL.revokeObjectURL(link.href);
}

function report(message:string, files:{name:string;data:Blob|Uint8Array;preview?:string}[]=[]) {
  clearDownloads();
  delete status.dataset.starting;
  delete status.dataset.loading;
  status.textContent=message;
  for (const {name,data,preview} of files) {
    const blob=new Blob([data instanceof Blob ? data : new Uint8Array(data)],
      {type:preview ?? "application/octet-stream"});
    const save=document.createElement("a");
    save.href=URL.createObjectURL(blob);
    save.download=name;
    save.textContent=name+" 다운로드 · "+blob.size.toLocaleString("ko")+"바이트";
    if (preview) {
      const image=new Image();
      image.alt=message;
      image.src=save.href;
      status.append(image);
    }
    status.append(save);
  }
  const close=document.createElement("button");
  close.textContent="닫기";
  close.onclick=()=>{
    status.hidden=true;
    clearDownloads();
    status.textContent="";
  };
  status.append(close);
  status.hidden=false;
}

// A local File goes straight to the tab's writable overlay. The development
// server never receives its contents or a path to its containing directory.
async function chooseFile(available:readonly Task[]) {
  const dialog=document.querySelector<HTMLDialogElement>("#open-file")!;
  const file=dialog.querySelector("input")!;
  const select=dialog.querySelector("select")!;
  dialog.querySelector<HTMLButtonElement>('button[value="cancel"]')!.onclick=()=>dialog.close("cancel");
  const tasks: [Task,string,RegExp][]=[
    ["sumatra","SumatraPDF로 열기",/\.(pdf|epub|mobi|djvu|xps|cbz|cbr)$/i],
    ["bandizip","반디집으로 열기",/\.(zip|7z|rar|tar|gz|bz2|xz|iso|egg|alz)$/i],
    ["convert","반디뷰 CLI로 JPEG 변환",/\.(png|bmp|jpeg|jpg|webp|avif|gif|tiff?)$/i],
    ["render","Blender CLI로 Cycles CPU 렌더링",/\.blend$/i],
    ["bandiview","반디뷰로 열기",/./],
    ["blender","Blender로 열기",/\.blend$/i],
  ];
  const choices=tasks.filter(([key])=>available.includes(key));
  for (const [key,label] of choices) select.add(new Option(label,key));
  let manual=false;
  select.onchange=()=>{manual=true;};
  file.onchange=()=>{
    if (manual || !file.files?.length) return;
    const name=file.files[0].name;
    const match=choices.find(([, ,pattern])=>pattern.test(name));
    if (match) select.value=match[0];
  };
  status.hidden=true;
  const closed=new Promise<void>(resolve=>dialog.addEventListener("close",()=>resolve(),{once:true}));
  dialog.showModal();
  await closed;
  if (dialog.returnValue==="open" && file.files?.length)
    return {mode:select.value as Task,file:file.files[0]};
}

// A deterministic PNG test card with white, black and primary color regions.
function samplePNG() {
  const canvas=document.createElement("canvas");
  canvas.width=800;
  canvas.height=450;
  const ctx=canvas.getContext("2d")!;
  const bars=["#fff","#ff0","#0ff","#0f0","#f0f","#f00","#00f","#000"];
  bars.forEach((color,i)=>{
    ctx.fillStyle=color;
    ctx.fillRect(i*100,0,100,310);
    ctx.fillStyle="hsl(0 0% "+(100-i*100/7)+"%)";
    ctx.fillRect(i*100,310,100,140);
  });
  return new Promise<Blob>((resolve,reject)=>canvas.toBlob(blob=>
    blob ? resolve(blob) : reject(Error("PNG 생성 실패"))));
}

const cycleTest=[
  "import bpy",
  "scene=bpy.context.scene",
  "scene.render.engine='CYCLES'",
  "scene.cycles.samples=1",
  "scene.cycles.use_denoising=False",
  "scene.render.resolution_x=96",
  "scene.render.resolution_y=96",
  "scene.render.resolution_percentage=100",
  "scene.render.image_settings.file_format='PNG'",
  "bpy.ops.wm.save_as_mainfile(filepath=r'C:\\Samples\\first.blend')",
  "bpy.ops.wm.open_mainfile(filepath=r'C:\\Samples\\first.blend')",
  "scene=bpy.context.scene",
  "scene.render.filepath=r'C:\\Samples\\first.png'",
  "bpy.ops.render.render(write_still=True)",
].join("; ");

// A titled window can be blank for several minutes. Watch a thumbnail of
// the editor until the workspace is drawn, without reading back the guest's
// rendering context. A game can legitimately present a solid colour.
function showStartup(label:string, waitForEditor:boolean) {
  const start=performance.now();
  const sample=waitForEditor ? new OffscreenCanvas(32,18).getContext("2d",{willReadFrequently:true}) : null;
  const elapsed=document.createElement("span");
  elapsed.setAttribute("aria-hidden","true");
  status.replaceChildren(label+" · ",elapsed,"\n시작에 몇 분이 걸릴 수 있습니다. 새로 고치면 가상 디스크의 변경 사항이 사라집니다.");
  status.dataset.loading="";
  status.hidden=false;
  const finish=()=>{
    clearInterval(timer);
    if (!status.contains(elapsed)) return;
    delete status.dataset.loading;
    status.hidden=true;
  };
  const update=()=>{
    if (!status.contains(elapsed)) return finish();
    const seconds=Math.floor((performance.now()-start)/1000);
    elapsed.textContent=Math.floor(seconds/60)+":"+String(seconds%60).padStart(2,"0");
    const frame=document.querySelector("#desktop .execute-window:not([hidden])");
    const canvas=frame?.querySelector("canvas");
    if (!canvas?.width || !canvas.height) return;
    if (!sample) return finish();
    // Godot can set the project title while the splash is still visible.
    // Sample the toolbar and side panel area outside the centred logo.
    if (!frame?.querySelector(".execute-title")?.textContent) return;
    sample.globalCompositeOperation="copy";
    sample.drawImage(canvas,0,0,Math.max(1,canvas.width/8),canvas.height,0,0,32,18);
    const pixels=new Uint32Array(sample.getImageData(0,0,32,18).data.buffer);
    if (pixels.some(pixel=>pixel!==pixels[0])) finish();
  };
  const timer=window.setInterval(update,1000);
  update();
  return finish;
}

// No host file picker, downloads or external network provider. All writes
// stay on the guest drive, including the editor's imported resources.
function mountIsolated(fileSystem: ReturnType<typeof installedFiles>["fileSystem"],
  registry:ReturnType<typeof profileRegistry>, shortcut:Inputs["shortcuts"][number],
  backend:NonNullable<Inputs["isolated"]>, tier2?:boolean, tier3?:Inputs["tier3"], prepare?:LaunchSpec) {
  document.title=shortcut.label+" · Execute";
  document.getElementById("open-file")?.remove();
  const desktop=document.getElementById("desktop")!;
  const renderer={opengl:"소프트웨어 OpenGL", vulkan:"Vulkan", d3d11:"Direct3D 11"};
  const label=prepare ? shortcut.label+" 프로젝트 리소스를 가져오는 중" :
    shortcut.label+" 시작 중 · "+renderer[backend];
  const finish=showStartup(label,shortcut.app==="blender" || !!shortcut.args?.includes("--editor"));
  // Only Godot itself imports the resources. Reuse its writable disk when
  // starting the game, without exporting the generated files to the host.
  const dispose=render(()=><ExecuteDesktop assetsURL="../assets/" locale="ko_KR"
    tier2={tier2} tier3={tier3} onPulmu={tracePulmu}
    fileSystem={fileSystem} registry={registry} shortcuts={prepare?[]:[shortcut]} autoRun={prepare??shortcut}
    dllSearch={backend==="opengl" ? {filesystemFirst:["opengl32.dll"]} : undefined}
    onError={error=>{finish();status.dataset.error=error.message;report(error.message);}}
    onExit={code=>{
      status.dataset.exitCode=String(code);
      status.dataset.elapsed=String(performance.now());
      finish();
      if (code) return report("종료 코드 0x"+(code>>>0).toString(16));
      if (prepare) window.setTimeout(()=>{
        dispose();
        mountIsolated(fileSystem,registry,shortcut,backend,tier2,tier3);
      },0);
    }}
  />,desktop);
}

async function mount() {
  const response=await fetch("app-inputs");
  if (!response.ok) throw Error("pnpm dev:apps 명령에서 출력된 주소를 열어 주세요.");
  const {files,shortcuts,fonts,open,isolated,prepare,icons,tier2,tier3}:Inputs=await response.json();
  const {storage,fileSystem}=installedFiles(files,async(index,size,path)=>{
    const r=await fetch("app-inputs/"+index);
    if (!r.ok) throw Error("파일을 읽을 수 없습니다. "+path);
    const blob=await r.blob();
    if (blob.size!==size) throw Error("파일 크기가 바뀌었습니다. "+path);
    return blob;
  });
  for (const folder of ["Temp","Windows"])
    storage.createDirectory("C:\\"+folder);
  const registry=profileRegistry(fonts,storage);
  if (isolated) return mountIsolated(fileSystem,registry,shortcuts[0]!,isolated,tier2,tier3,prepare);
  storage.writeFile(root+"sample.png",await samplePNG());
  const filePicker=workspacePicker(storage,root.slice(0,-1));
  const app=(key:App)=>shortcuts.find(s=>s.app===key);
  const converter=files.find(f=>/\\bv\.exe$/i.test(f.path));
  const blender=app("blender");
  let mode=location.hash.slice(1) || open;
  let input:string|undefined;
  if (mode==="file") {
    const tasks:Task[]=shortcuts.map(s=>s.app);
    if (converter) tasks.push("convert");
    if (blender) tasks.push("render");
    const selection=await chooseFile(tasks);
    mode=selection?.mode;
    if (selection) {
      if (selection.file.name.includes("\\")) throw Error("Windows 파일 이름에 역슬래시를 넣을 수 없습니다.");
      const dir=root+"입력";
      input=canonicalGuestPath(dir+"\\"+selection.file.name);
      storage.createDirectory(dir);
      storage.writeFile(input,selection.file);
    }
  }
  const sceneArgs=input ? [input] : [];
  const jobs={
    convert:converter && {path:converter.path,label:"반디뷰 CLI · JPEG 변환",cwd:root,
      args:["conv",input ?? root+"sample.png",root+"converted.jpg"],out:"converted.jpg"},
    render:blender && {...blender,label:"Blender CLI · 저장 및 다시 열기, Cycles CPU 렌더링",
      args:["--background",...blender.args!,...sceneArgs,"--python-exit-code","27","--python-expr",cycleTest],out:"first.png"},
  };
  const job=mode==="convert" || mode==="render" ? jobs[mode] : undefined;
  const selected=shortcuts.find(s=>s.app===mode);
  const autoRun=job ?? (selected && input ? {...selected,
    args:selected.app==="blender" ? [...selected.args!,input] : [input]} : selected);
  if (mode && !autoRun) throw Error("실행할 앱을 찾을 수 없습니다. "+mode);
  const desktopMenuItems=Object.entries(jobs).flatMap(([key,test])=>test ? [{
    label:test.label,
    onSelect:()=>{ window.open("#"+key,"_blank","noopener"); },
  }] : []);
  desktopMenuItems.push(
    {label:"내 파일로 앱 실행…",onSelect:()=>{ window.open("#file","_blank","noopener"); }},
    {label:"가상 디스크 파일 다운로드…",onSelect:async()=>{
      try {
        const result=await filePicker({mode:"open",title:"다운로드할 파일 선택",okLabel:"선택",
          owner:0,options:0,filterIndex:0,filters:[]},new AbortController().signal);
        if (result.kind==="cancel") return;
        const data=await fileSystem.readFile(result.path);
        if (!data) return report("파일을 읽을 수 없습니다. "+result.path);
        report(result.path,[{name:result.path.split("\\").pop()!,data}]);
      } catch (error) { report(String(error)); }
    }},
  );
  // A background test has one root process. Offer regular shortcuts after
  // it completes so an unrelated app exit cannot finish the test.
  const [pending,setPending]=createSignal(!!job);
  const decoder=new TextDecoder();
  status.hidden=!autoRun;
  status.dataset.starting="";
  status.textContent=autoRun?.label+" 시작 중…";
  render(()=><ExecuteDesktop assetsURL="../assets/" locale="ko_KR"
    tier2={tier2} tier3={tier3} onPulmu={tracePulmu}
    fileSystem={fileSystem} registry={registry} fileShell={{root:root.slice(0,-1),icons,contextMenuHandlers:64}}
    shortcuts={pending() ? [] : shortcuts} desktopMenuItems={pending() ? [] : desktopMenuItems} autoRun={autoRun}
    onError={error=>{ setPending(false); report(error.message); }}
    onOutput={bytes=>{
      const line=decoder.decode(bytes,{stream:true}).trim();
      console.log(line);
      if (job && pending() && line)
        status.textContent=job.label+"\n"+line.split(/\r?\n/).at(-1);
    }}
    onExit={code=>{
      const finished=job && pending();
      setPending(false);
      if (code) return report("종료 코드 0x"+(code>>>0).toString(16).padStart(8,"0"));
      if (!job || !finished) {
        if (status.hasAttribute("data-starting")) status.hidden=true;
        return;
      }
      const scene=job===jobs.render ? storage.readFile(root+"first.blend") : undefined;
      if (job===jobs.render && (!scene || !storage.stat(root+"first.blend")?.size))
        return report("Blender 장면 파일이 없습니다. first.blend");
      const data=storage.readFile(root+job.out);
      if (!data) return report("결과 파일이 없습니다. "+job.out);
      report(job.label+" 완료\n"+root+job.out,[
        {name:job.out,data,preview:scene ? "image/png" : "image/jpeg"},
        ...(scene ? [{name:"first.blend",data:scene}] : []),
      ]);
    }}
  />,document.getElementById("desktop")!);
}
mount().catch(error=>report(error.message));
