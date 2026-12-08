import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { once } from "node:events";
import { existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join,resolve } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { runCommand } from "../../build-tools.js";

import {readPinnedStockFolder,stockFolders} from "../shell-image-lists/pinned-resource.mjs";

const [root,shellPath,comctlPath,gdiPath,mode,...extra]=process.argv.slice(2);
assert.ok(root && shellPath && comctlPath && gdiPath && process.env.CHROME &&
  (!mode || mode==="--expect-no-append" || mode==="--visual-states" || mode==="--async-visual" || mode==="--recent-states" || mode==="--stock-folder-cache" || mode==="--stock-folder-cache-no-append") && !extra.length,
  "Usage: CHROME=chromium node check-live-pair.mjs RUNTIME SHELL_PE COMCTL_PE ALPHA_GDI_PE [--expect-no-append|--visual-states|--async-visual|--recent-states|--stock-folder-cache|--stock-folder-cache-no-append]");
const work=mkdtempSync(join(tmpdir(),"execute-live-pe-icon-"));
const runtime=resolve(root),artifact=name=>readFileSync(join(work,name));
const read=name=>readFileSync(join(runtime,name));
const sha=bytes=>createHash("sha256").update(bytes).digest("hex");
const write=(name,bytes)=>writeFileSync(join(work,name),bytes);
const zig=process.env.ZIG??"zig",run=(...args)=>runCommand([zig,...args],work);
const lengthPair=[16,32];
const asyncVisual=mode==="--async-visual",recentStates=mode==="--recent-states";
const stockCache=mode?.startsWith("--stock-folder-cache");
const states=mode==="--visual-states" || asyncVisual || recentStates,noAppend=mode==="--expect-no-append" || mode==="--stock-folder-cache-no-append";
function authoredIcon(redBias=0) {
  const entries=Buffer.alloc(6+32),images=[];
  entries.writeUInt16LE(1,2); entries.writeUInt16LE(2,4);
  let pos=entries.length;
  for(const [i,n] of lengthPair.entries()) {
    const data=Buffer.alloc(40+n*n*4+n*4),entry=6+i*16;
    data.writeUInt32LE(40); data.writeUInt32LE(n,4); data.writeUInt32LE(n*2,8);
    data.writeUInt16LE(1,12); data.writeUInt16LE(32,14); data.writeUInt32LE(n*n*4,20);
    for(let y=0;y<n;y++) for(let x=0;x<n;x++)
      data.set([95+x,74+y,33+i*98+redBias,86],40+((n-1-y)*n+x)*4);
    data[40+n*n*4+(n-1)*4]=0x80; // authored AND must not cancel real alpha.
    entries[entry]=entries[entry+1]=n;
    entries.writeUInt16LE(1,entry+4); entries.writeUInt16LE(32,entry+6);
    entries.writeUInt32LE(data.length,entry+8); entries.writeUInt32LE(pos,entry+12);
    pos+=data.length; images.push(data);
  }
  return {ico:Buffer.concat([entries,...images]),images};
}
function expectedTile(n,index,occupied,redBias=0) {
  const bytes=Buffer.alloc(n*n*4,255);
  const overWhite=c=>169+Math.floor((c*86+127)/255);
  if(occupied) for(let y=0;y<n;y++) for(let x=0;x<n;x++)
    bytes.set([overWhite(33+index*98+redBias),overWhite(74+y),overWhite(95+x),255],(y*n+x)*4);
  return sha(bytes);
}
function pinnedStockRaster(spec,n) {
  const ico=readPinnedStockFolder(resolve(import.meta.dirname,"../../../vendor/wine"),spec);
  const directoryCount=ico.readUInt16LE(4),matches=[];
  for(let i=0;i<directoryCount;i++) {
    const entry=6+i*16;
    if(ico[entry]===n && ico[entry+1]===n && ico.readUInt16LE(entry+6)===32)
      matches.push(ico.readUInt32LE(entry+12));
  }
  assert.equal(matches.length,1);
  const b=Buffer.alloc(n*n*4,255);
  const over=(c,a)=>255-a+Math.floor((c*a+127)/255);
  for(let y=0;y<n;y++) for(let x=0;x<n;x++) {
    const pixel=matches[0]+40+((n-1-y)*n+x)*4;
    const [blue,green,red,alpha]=ico.subarray(pixel,pixel+4);
    b.set([over(red,alpha),over(green,alpha),over(blue,alpha),255],(y*n+x)*4);
  }
  return sha(b);
}
let server,chrome,socket;
try {
  const imports={
    shell32:["Shell_GetImageLists @71 NONAME","ExecuteTestRetireShellImageLists","ExecuteTestAppendPeImageListIcon @2088",
      ...(stockCache?["ExecuteTestGetPinnedStockFolderIndex @2094"]:[]),
      ...(states?["ExecuteTestCreateShellVisualStates @2090"]:[]),
      ...(asyncVisual?["ExecuteTestQueueIconCompletion @2091","ExecuteTestPumpIconCompletion @2092"]:[]),
      ...(recentStates?["ExecuteTestDesignateRecentVisualStates @2093","SHGetSpecialFolderLocation","SHBindToParent",
        "ILFindLastID","ILFree","SHParseDisplayName","SHGetPathFromIDListW"]:[])],
    comctl32:["ImageList_GetImageCount","ImageList_Draw","ImageList_Destroy","HIMAGELIST_QueryInterface"],
    kernel32:["GetModuleHandleW","GetProcAddress",...(asyncVisual?["GetCurrentThreadId","GetProcessHeap","HeapAlloc","HeapFree"]:[])],
    user32:["RegisterClassW","CreateWindowExW","DefWindowProcW","InvalidateRect","BeginPaint","EndPaint","FillRect","DestroyWindow"],
    gdi32:["CreateSolidBrush","DeleteObject"],msvcrt:["_cputs"],
  };
  for(const [name,exports] of Object.entries(imports)) {
    write(name+".def","LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    ...(stockCache?["-DTEST_STOCK_CACHE"]:[]),
    ...(states?["-DTEST_VISUAL_STATES"]:[]),...(asyncVisual?["-DTEST_ASYNC_VISUAL"]:[]),
    ...(recentStates?["-DTEST_RECENT_STATES"]:[]),"-c",join(import.meta.dirname,"live-pair-probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj",...Object.keys(imports).map(name=>name+".lib"));
  const {ico,images}=authoredIcon();
  write("paired.ico",ico);
  write("paired.rc",'LANGUAGE 9, 1\n3 ICON "paired.ico"\n');
  run("rc","/FO","paired.res","paired.rc");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0","/out:icon-resource.dll","paired.res");
  const good=artifact("icon-resource.dll"),bad=Buffer.from(good),large=bad.indexOf(images[1]);
  assert.ok(large>=0 && bad.indexOf(images[1],large+1)===-1,"Exact 32px authored DIB required");
  bad.writeUInt32LE(1,large+16); // only the large DIB has bad compression; existing small stays genuine.
  let opened;
  if(states) {
    write("opened.ico",authoredIcon(93).ico);
    write("opened.rc",'LANGUAGE 9, 1\n19 ICON "opened.ico"\n');
    run("rc","/FO","opened.res","opened.rc");
    run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0","/out:opened.dll","opened.res");
    opened=artifact("opened.dll");
  }
  const assets={
    "probe.exe":artifact("probe.exe"),"shell32.dll":readFileSync(resolve(shellPath)),
    "comctl32.dll":readFileSync(resolve(comctlPath)),"gdi32.dll":readFileSync(resolve(gdiPath)),
    "icons-good.bin":good,"icons-bad.bin":bad,...(states?{"icons-open.bin":opened}:{}),
  };
  const html=`<!doctype html><meta charset="utf-8"><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop" style="position:relative;width:460px;height:250px"></main>
    <output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    const guest=(name)=>["C:","Icons",name].join(String.fromCharCode(92));
    try {
      const get=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const exe=["C:","ExecuteFixture","icon-pair.exe"].join(String.fromCharCode(92));
      const files={[exe]:await get("/probe.exe")};
      for(const name of ["shell32.dll","comctl32.dll","gdi32.dll"]) files[name]=await get("/"+name);
      for(const name of ["user32.dll","kernelbase.dll"]) files[name]=await get("/assets/"+name);
      const images={
        [guest("registered.dll")]:await get("/icons-good.bin"),
        [guest("bad-large.dll")]:await get("/icons-bad.bin"),
        ...(${states}?{[guest("opened.dll")]:await get("/icons-open.bin")}:{}),
      };
      const used=[],lookups=[],frames=[],violations=[];
      const win=(...parts)=>parts.join(String.fromCharCode(92));
      const recent=win("E:","Profiles","테스트","Recent"),elsewhere=win("E:","Other","Recent");
      const filesAsDirectories=new Set([recent,elsewhere,win("E:","Profiles","테스트"),win("E:","Other")]);
      const keys=new Map(),statPaths=[];
      let sequence=1;
      const recentProvider={
        async request(pid,req) {
          const status=(s,values=[])=>({status:s,values});
          const user=req.handle===0x80000001 && req.path===win("Software","Microsoft","Windows","CurrentVersion","Explorer","User Shell Folders");
          const classes=req.handle===0x80000000 && req.path===win("Folder","DefaultIcon");
          if(req.op==="registryOpen" && (user||classes) && req.access===1){
            const handle=sequence++;
            keys.set(handle,{pid,user});
            return status(0,[handle]);
          }
          const key=keys.get(req.handle);
          if(key?.pid===pid) {
            if(req.op==="registryClose"){keys.delete(req.handle);return status(0);}
            if(req.op==="registryQuery" && req.name===(key.user?"Recent":"")){
              const value=(key.user?recent:guest("registered.dll")+",0")+String.fromCharCode(0);
              const bytes=new Uint8Array(Uint16Array.from(value,c=>c.charCodeAt(0)).buffer);
              if(req.buffer) {
                if(req.capacity<bytes.length) return status(234,[1,bytes.length]);
                new Uint8Array(req.buffer).set(bytes);
              }
              return status(0,[1,bytes.length]);
            }
          }
          violations.push(["registry",req.op,req.path,req.name]);
          return status(5);
        },
        release(){if(keys.size) violations.push(["leakedRegistry",keys.size]);keys.clear();},
      };
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const launch=()=>runProcessGroup(wasm,{...files},exe,chunk=>{
        const marker=new TextDecoder().decode(chunk).trim();
        const canvas=display.querySelector("canvas[aria-label='Decoded paired PE icons']");
        if(!canvas || canvas.width!==124 || canvas.height!==54) throw Error("Owned canvas absent");
        const ctx=canvas.getContext("2d"),read=(...rect)=>ctx.getImageData(...rect).data;
        frames.push([marker,read(64,20,16,16),read(84,4,32,32),
          [[63,20],[80,20],[83,4],[116,4]].map(([x,y])=>Array.from(read(x,y,1,1)))]);
      },{
        baseURL:new URL("/assets/",location.href),display,
        ...(${recentStates}?{
          guestRegistry:recentProvider,
          statFile(path) {
            statPaths.push(path);
            if(filesAsDirectories.has(path)) return {kind:"directory"};
            if(path===win(recent,"desktop.ini")) return undefined;
            violations.push(["stat",path]);
            throw Error("Unadmitted stat");
          }
        }:{}),
        readFile(path) {
          if(path===guest("missing.dll")) {used.push("missing");return undefined;}
          if(path===guest("denied.dll")) {used.push("denied");throw Error("Scoped access denied");}
          if(path===guest("bad-large.dll")) {used.push("bad-large");return images[path];}
          if(path===guest("opened.dll")) {used.push("opened");return images[path];}
          if(path===guest("registered.dll")) {used.push("registered");return images[path];}
          lookups.push(path);return undefined;
        },
      });
      const codes=[];
      for(let i=0;i<(${stockCache && !noAppend?2:1});i++) codes.push(await launch());
      const code=codes[0];
      const digest=async bytes=>Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",bytes)),
        b=>b.toString(16).padStart(2,"0")).join("");
      result.textContent=JSON.stringify({code,codes,used,lookups,violations,statPaths,remaining:display.querySelectorAll("canvas").length,
        frames:await Promise.all(frames.map(async ([marker,small,large,guards])=>
          [marker,await digest(small),await digest(large),guards]))});
    } catch (error) {result.textContent=JSON.stringify({error:String(error)});}
    </script>`;
  const staticFiles=new Map(Object.entries(assets).map(([name,bytes])=>["/"+name,bytes]));
  server=createServer((req,res)=>{
    const path=new URL(req.url,"http://localhost").pathname;
    const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
    try {
      if(path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html; charset=utf-8"}).end(html);
      if(staticFiles.has(path)) return res.writeHead(200,headers).end(staticFiles.get(path));
      if(path==="/process-group.js" || path==="/style.css" || /^\/assets\/[a-z0-9_.-]+$/.test(path)){
        const kind={js:"text/javascript",wasm:"application/wasm",css:"text/css"}[path.split(".").at(-1)];
        return res.writeHead(200,{...headers,"Content-Type":kind??"application/octet-stream"}).end(read(path.slice(1)));
      }
    } catch { if(res.headersSent) return res.end(); }
    res.writeHead(404).end();
  }).listen(0,"127.0.0.1");
  await once(server,"listening");
  const profile=join(work,"chrome");
  chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage",
    "--remote-debugging-port=0","--user-data-dir="+profile,"about:blank"],{stdio:"ignore"});
  async function until(check) {
    for(let i=0;i<350;i++) {
      const value=await check();
      if(value) return value;
      await delay(100);
    }
    throw Error("Timed out on live guest PE icon pair");
  }
  const active=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(active));
  const port=readFileSync(active,"utf8").split("\n")[0];
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await once(socket,"open");
  let seq=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data),cb=pending.get(reply.id);
    if(cb){pending.delete(reply.id);cb(reply);}
  };
  const call=(method,params)=>new Promise((ok,fail)=>{
    const id=++seq;
    pending.set(id,reply=>reply.error?fail(reply.error):ok(reply.result));
    socket.send(JSON.stringify({id,method,params}));
  });
  await call("Emulation.setEmulatedMedia",{features:[{name:"prefers-reduced-motion",value:"reduce"}]});
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"});
  const outcome=await until(async()=>{
    const text=(await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",
      returnByValue:true})).result?.value;
    return text && text!=="running" && JSON.parse(text);
  });
  assert.equal(outcome.error,undefined);
  const guard=Array.from({length:4},()=>[255,255,255,255]);
  const expected=(name,added,bias=0)=>[name,expectedTile(16,0,added,bias),expectedTile(32,1,added,bias),guard];
  assert.equal(outcome.code,noAppend ? 43 : 42,JSON.stringify(outcome));
  const launches=stockCache && !noAppend?2:1;
  assert.deepEqual(outcome.codes,Array(launches).fill(noAppend?43:42));
  const usedPerLaunch=noAppend ? [] : recentStates?["missing","denied","bad-large","registered","bad-large","registered","registered","opened",
    "registered","opened","opened","registered","registered","registered","registered"]:
    ["missing","denied","bad-large",...(states?["registered","bad-large","registered","opened","opened"]:[]),"registered"];
  assert.deepEqual(outcome.used,Array.from({length:launches},()=>usedPerLaunch).flat(),
    "Exactly one opening per admitted PE attempt, no FS access for built-in resource hits");
  const stock=(name,id)=>[name,...lengthPair.map(n=>pinnedStockRaster(stockFolders.find(spec=>spec.id===id),n)),guard];
  const framesPerLaunch=noAppend ? [] : [expected("pe-before",false),expected("pe-rejected",false),
    ...(states?[expected("state-rejected",false),expected("state-open",true,93),expected("state-closed",true),
      ...(asyncVisual?[expected("async-open",true,93),expected("async-closed",true)]:[]),
      ...(recentStates?[expected("recent-no-cache",true)]:[])]:
      stockCache?[stock("stock-open",5),stock("stock-open-hit",5),stock("stock-closed",4),
        stock("stock-closed-hit",4),stock("stock-open-second-hit",5),expected("pe-committed",true),
        stock("stock-still-cached",4)]:[expected("pe-committed",true)])];
  assert.deepEqual(outcome.frames,Array.from({length:launches},()=>framesPerLaunch).flat());
  assert.equal(outcome.remaining,0);
  assert.deepEqual(outcome.violations,[]);
  if(recentStates) assert.ok(outcome.statPaths.includes(
    ["E:","Profiles","테스트","Recent","desktop.ini"].join(String.fromCharCode(92))));
  assert.ok(outcome.lookups.every(path=>
    /^C:\\(?:ExecuteFixture|windows\\system32)\\(?:kernel32|kernelbase|ntdll|shell32|comctl32|user32|gdi32|msvcrt)\.dll$/i.test(path)),
    JSON.stringify(outcome.lookups));
  const receipt={...outcome,sha256:{runtime:sha(read("assets/process.wasm")),
    ...Object.fromEntries(Object.entries(assets).map(([name,bytes])=>[name,sha(bytes)]))}};
  if(process.env.EXECUTE_LIVE_ICON_ARTIFACT_DIR) {
    const target=resolve(process.env.EXECUTE_LIVE_ICON_ARTIFACT_DIR);
    for(const [name,bytes] of Object.entries(assets)) writeFileSync(join(target,name),bytes,{flag:"wx"});
    writeFileSync(join(target,"receipt.json"),JSON.stringify(receipt,null,2)+"\n",{flag:"wx"});
  }
  console.log(JSON.stringify(receipt));
} finally {
  socket?.close();
  if(chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
