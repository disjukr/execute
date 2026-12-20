// SPDX-License-Identifier: GPL-2.0-or-later
import { render } from "@solidjs/web";
import { createSignal } from "solid-js";
import { ExecuteDesktop, type DesktopShortcut } from "../browser/index";
import { profileRegistry } from "./chrome-profile";
import { installedFiles, workspacePicker } from "./installed-files";
import "../browser/style.css";

type App = "sumatra" | "bandizip" | "bandiview" | "blender";
type Inputs = {
  files: {path:string;size:number}[];
  fonts: Record<string,string>;
  shortcuts: (DesktopShortcut & {app:App})[];
  open?: App | "convert" | "render";
};
const status=document.querySelector("output")!;
const root="C:\\Samples\\";

function report(message:string, preview?:{name:string;image:Blob}) {
  delete status.dataset.starting;
  status.textContent=message;
  if (preview) {
    const image=new Image();
    image.alt=message;
    const save=document.createElement("a");
    image.src=URL.createObjectURL(preview.image);
    save.download=preview.name;
    save.href=image.src;
    save.textContent=preview.name+" 다운로드";
    status.append(image,save);
  }
  const close=document.createElement("button");
  close.textContent="닫기";
  close.onclick=()=>{
    status.hidden=true;
    const image=status.querySelector("img");
    if (image) URL.revokeObjectURL(image.src);
  };
  status.append(close);
  status.hidden=false;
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
  "bpy.ops.wm.save_as_mainfile(filepath=r'C:\\Samples\\first.blend')",
  "bpy.ops.wm.open_mainfile(filepath=r'C:\\Samples\\first.blend')",
  "scene=bpy.context.scene",
  "scene.render.filepath=r'C:\\Samples\\first.png'",
  "bpy.ops.render.render(write_still=True)",
].join("; ");

async function mount() {
  const response=await fetch("app-inputs");
  if (!response.ok) throw Error("pnpm dev:apps 명령에서 출력된 주소를 열어 주세요.");
  const {files,shortcuts,fonts,open}:Inputs=await response.json();
  const {storage,fileSystem}=installedFiles(files,async(index,size,path)=>{
    const r=await fetch("app-inputs/"+index);
    if (!r.ok) throw Error("파일을 읽을 수 없습니다. "+path);
    const blob=await r.blob();
    if (blob.size!==size) throw Error("파일 크기가 바뀌었습니다. "+path);
    return blob;
  });
  for (const folder of ["Temp","Windows","Users","Users\\User","Users\\User\\Desktop",
    "Users\\User\\Documents","Users\\User\\Downloads","Users\\User\\AppData",
    "Users\\User\\AppData\\Roaming","Users\\User\\AppData\\Local","Users\\User\\AppData\\Local\\Temp"])
    storage.createDirectory("C:\\"+folder);
  storage.writeFile(root+"sample.png",await samplePNG());
  const registry=profileRegistry(fonts);
  const filePicker=workspacePicker(storage,root.slice(0,-1));
  const app=(key:App)=>shortcuts.find(s=>s.app===key);
  const converter=files.find(f=>/\\bv\.exe$/i.test(f.path));
  const blender=app("blender");
  const jobs={
    convert:converter && {path:converter.path,label:"반디뷰 CLI · JPEG 변환",cwd:root,
      args:["conv",root+"sample.png",root+"converted.jpg"],out:"converted.jpg"},
    render:blender && {...blender,label:"Blender CLI · 저장 및 다시 열기, Cycles CPU 렌더링",
      args:["--background",...blender.args!,"--python-exit-code","27","--python-expr",cycleTest],out:"first.png"},
  };
  const mode=location.hash.slice(1) || open;
  const job=mode==="convert" || mode==="render" ? jobs[mode] : undefined;
  const autoRun=job ?? shortcuts.find(s=>s.app===mode);
  if (mode && !autoRun) throw Error("실행할 앱을 찾을 수 없습니다. "+mode);
  const desktopMenuItems=Object.entries(jobs).flatMap(([key,test])=>test ? [{
    label:test.label,
    onSelect:()=>{ window.open("#"+key,"_blank","noopener"); },
  }] : []);
  // A background test has one root process. Offer regular shortcuts after
  // it completes so an unrelated app exit cannot finish the test.
  const [pending,setPending]=createSignal(!!job);
  const decoder=new TextDecoder();
  status.hidden=!autoRun;
  status.dataset.starting="";
  status.textContent=autoRun?.label+" 시작 중…";
  render(()=><ExecuteDesktop assetsURL="../assets/" locale="ko_KR"
    fileSystem={fileSystem} registry={registry} filePicker={filePicker}
    shortcuts={pending() ? [] : shortcuts} desktopMenuItems={desktopMenuItems} autoRun={autoRun}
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
      if (job===jobs.render && !storage.stat(root+"first.blend")?.size)
        return report("Blender 장면 파일이 없습니다. first.blend");
      const data=storage.readFile(root+job.out);
      if (!data) return report("결과 파일이 없습니다. "+job.out);
      const image=new Blob([data instanceof Blob ? data : new Uint8Array(data)],
        {type:job===jobs.render ? "image/png" : "image/jpeg"});
      report(job.label+" 완료\n"+root+job.out+" · "+image.size.toLocaleString("ko")+"바이트",{name:job.out,image});
    }}
  />,document.getElementById("desktop")!);
}
mount().catch(error=>report(error.message));
