// Browser test wiring only: inject the reserved operation into copied
// runtime sources served from the fixture origin, never the shipped files.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createServer } from "node:http";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { dirname,extname,join,resolve } from "node:path";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";
import { setTimeout as delay } from "node:timers/promises";
import { fixturePickerDispatch } from "./wire-fixture.mjs";

const here=dirname(fileURLToPath(import.meta.url));
const [, ,runtime,capsule,mode]=process.argv;
const legacy=mode==="--legacy";
const print=mode==="--print";
const executable=print?"print-file-dialog.exe":legacy?"legacy-file-dialog-browser.exe":"file-dialog-browser.exe";
assert.ok(runtime&&capsule,"usage: node lib/tests/file-dialog/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=(dir,name)=>readFileSync(join(dir,name));
const runtimeAssets=resolve(runtime,"assets");
function patch(source,marker,insert,before=false) {
  assert.ok(source.includes(marker),"missing isolated fixture patch anchor: "+marker);
  return source.replace(marker,()=>before ? insert+marker : marker+insert);
}
const runSource=print ? read(runtimeAssets,"run.js") : patch(read(runtimeAssets,"run.js").toString(),"    guiRequest(hwnd,op,arg,reply) {",
  fixturePickerDispatch("if (!options.request) return 0x80004001;",String.raw`
        const output=new SharedArrayBuffer(520);
        const replyData=options.request({op:'fixtureFileDialogPick',picker:requested,output});
        if (replyData.status) return replyData.status;
        const [length,resultFlags]=replyData.values;
        if (!length || length>=capacity) return 0x80070057;
        const answer={status:0,path:String.fromCharCode(...new Uint16Array(output,0,length)),flags:resultFlags};
`));
const serverSource=print ? read(runtimeAssets,"server-worker.js") : patch(read(runtimeAssets,"server-worker.js").toString(),"        if(q.op==='guestStat') {",String.raw`
        if (q.op==='fixtureFileDialogPick') {
          let result;
          try { result=await requestHost({kind:'fixtureFileDialogPick',request:q.picker}); }
          catch { if (server.liveThread(pid,tid)) respond(caller,0x80004005);return; }
          if (!server.liveThread(pid,tid)) return;
          if (result?.kind==='absent') { respond(caller,0x80004001);return; }
          if (result?.kind==='cancel') { respond(caller,0x800704c7);return; }
          if (result?.kind!=='selected') { respond(caller,0x80004005);return; }
          try {
            const chosen=scopedWorkspacePath(result.path);
            const out=new Uint16Array(q.output);
            if (!chosen.length || chosen.length>=out.length) { respond(caller,0x80070057);return; }
            for(let i=0;i<chosen.length;++i) out[i]=chosen.charCodeAt(i);
            out[chosen.length]=0;
            respond(caller,0,[chosen.length,(result.overwriteConfirmed===true?1:0)|(result.writable===true?2:0)]);
          } catch { respond(caller,0x80070057); }
          return;
        }
`,true);
const mainSource=print ? read(runtime,"process-group.js") : patch(read(runtime,"process-group.js").toString(),"    broker.onmessage = ({data}) => {",String.raw`
      if (data.kind==='fixtureFileDialogPick') {
        Promise.resolve().then(()=>options.fixturePicker?.(data.request,options.signal)).then(
          reply=>{
            if(!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:reply??{kind:'absent'}});
          },
          ()=>{
            if(!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,error:'Guest picker provider failed'});
          },
        );
        return;
      }
`);
const pages=new Map([
  ["/",read(here,"browser.html")],
  ["/browser.mjs",read(here,print?"print-browser.mjs":"browser.mjs")],
  ["/workspace-picker.js",read(resolve(here,"../../wine/file-dialog"),"workspace-picker.js")],
  ["/process-group.js",mainSource],
  ["/assets/run.js",runSource],
  ["/assets/server-worker.js",serverSource],
  ["/assets/comdlg32.dll",read(capsule,"comdlg32.dll")],
  ["/assets/"+executable,read(capsule,executable)],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","process-services.js",
                    "threads.js","pe.js","api-set-schema.js","kernelbase.dll","shell32.dll"])
  pages.set("/assets/"+name,read(runtimeAssets,name));
if (print) for (const name of ["user32.dll","gdi32.dll"])
  pages.set("/assets/"+name,read(runtimeAssets,name));
const server=createServer((req,res)=>{
  const path=new URL(req.url,"http://127.0.0.1").pathname;
  const data=pages.get(path);
  if (data===undefined) {res.writeHead(404).end();return;}
  const type=path==="/" ? "text/html" :
    ({".mjs":"text/javascript",".js":"text/javascript",".wasm":"application/wasm"}[extname(path)]||
      "application/octet-stream");
  res.writeHead(200,{"Content-Type":type,"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"});
  res.end(data);
});
await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));

const profile=mkdtempSync(join(tmpdir(),"execute-chromium-picker-"));
const chrome=spawn(process.env.CHROME||"google-chrome",[
  "--headless","--disable-gpu","--remote-debugging-port=0","--user-data-dir="+profile,
  "--disable-background-networking","about:blank",
],{stdio:"ignore"});
let socket;
let failure;
chrome.on("error",error=>{failure=error;});
async function until(work,label) {
  for (let i=0;i<160;++i) {
    if (failure) throw failure;
    const val=await work();
    if (val) return val;
    await delay(100);
  }
  throw Error("Timed out: "+label);
}
try {
  const portFile=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(portFile),"Chromium connection");
  const [port]=readFileSync(portFile,"utf8").split("\n");
  const tabs=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(tabs.find(tab=>tab.type==="page").webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  const pending=new Map(), diagnostics=[];
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    if (message.method==="Runtime.exceptionThrown") diagnostics.push(message.params.exceptionDetails);
    if (message.method==="Log.entryAdded" && message.params.entry.level==="error") diagnostics.push(message.params.entry);
    const callback=pending.get(message.id);
    if (callback) {pending.delete(message.id);callback(message);}
  };
  let id=0;
  async function call(method,params={}) {
    const seq=++id;
    const reply=new Promise(resolve=>pending.set(seq,resolve));
    socket.send(JSON.stringify({id:seq,method,params}));
    const response=await reply;
    if (response.error) throw Error(response.error.message);
    return response.result;
  }
  async function evalPage(expression) {
    const result=await call("Runtime.evaluate",{expression,returnByValue:true});
    if(result.exceptionDetails) throw Error(JSON.stringify(result.exceptionDetails));
    return result.result.value;
  }
  const query=selector=>"document.querySelector("+JSON.stringify(selector)+")";
  async function click(selector) {
    const node=query(selector);
    const position=await until(()=>evalPage(
      `(()=>{const e=${node};if(!e||e.disabled||!e.getClientRects().length)return null;
      const r=e.getBoundingClientRect();return {x:r.x+r.width/2,y:r.y+r.height/2}})()`),selector);
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{...position,type,button:"left",clickCount:1});
  }
  const visible="dialog[open]";
  const ready=visible+" [data-entries][aria-busy=false]";
  await call("Runtime.enable");
  await call("Log.enable");
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"+(legacy?"?legacy":"")});
  if (print) {
    const result=await until(()=>evalPage(
      "document.querySelector('#result')?.textContent.match(/^(?!Running$).+/)?.[0]"),"AMD64 headless print metadata");
    assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
    assert.equal(await evalPage("document.querySelectorAll('dialog[open]').length"),0);
    console.log("Chromium AMD64 COMDLG print metadata: real guest DLLs and no modal UI, host printing or runtime overrides");
  } else {
  await until(async ()=>{
    const {ready:listed,text}=await evalPage(`({ready:!!(${query(ready)}),text:document.querySelector('#result')?.textContent})`);
    if (text && text!=="Running") throw Error(text+" "+JSON.stringify(diagnostics));
    if (diagnostics.length) throw Error(JSON.stringify(diagnostics));
    return listed;
  },"initial guest folder listing");
  if (legacy) {
    const readyTitle=async title=>until(()=>evalPage(`!!(${query(ready)}) &&
      ${query(visible+" h2")}.textContent===${JSON.stringify(title)}`),title);
    async function nextPicker(selector,round) {
      await evalPage(`${query(visible)}.dataset.testRound=${JSON.stringify(round)}`);
      await click(selector);
      await until(()=>evalPage(`!!(${query(ready)}) &&
        ${query(visible)}.dataset.testRound!==${JSON.stringify(round)}`),"next picker "+round);
    }
    await readyTitle("Open legacy guest file");
    await nextPicker(visible+" [data-cancel]","open cancel");
    await readyTitle("Open legacy guest file");
    for (const round of ["unicode selection","short buffer"]) {
      await click(visible+' [data-entry="日本.txt"]');
      await nextPicker(visible+" [data-choose]",round);
    }
    await readyTitle("Save legacy guest file");
    await nextPicker(visible+" [data-cancel]","save cancel");
    await readyTitle("Save legacy guest file");
    await click(visible+' [data-entry="Notes.md"]');
    await click(visible+" [data-choose]");
    await click(visible+" [data-replace]");
    const result=await until(()=>evalPage(
      "document.querySelector('#result').textContent.match(/^(?!Running$).+/)?.[0]"),"AMD64 legacy guest acceptance");
    assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
    const data=await evalPage("Object.assign({},document.querySelector('#result').dataset)");
    assert.deepEqual(JSON.parse(data.choices),[
      {kind:"cancel"},
      {kind:"selected",path:"C:\\Workspace\\日本.txt"},
      {kind:"selected",path:"C:\\Workspace\\日本.txt"},
      {kind:"cancel"},
      {kind:"selected",path:"C:\\Workspace\\Notes.md",writable:true,overwriteConfirmed:true},
    ]);
    assert.ok(JSON.parse(data.accesses).every(([,path])=>path==="C:\\Workspace" || path.startsWith("C:\\Workspace\\")));
    console.log("Chromium AMD64 legacy picker used real cancel, Unicode selection, overwrite confirmation and separate guest TLS errors");
  } else {
  assert.equal(await evalPage(`${query(visible+" h2")}.textContent`),"Open guest text");
  assert.ok(await evalPage(`${query(visible+" [data-up]")}.disabled`));
  assert.equal(await evalPage(`document.querySelectorAll('dialog [data-entry]').length`),2);
  await click(visible+' [data-entry="Projects"]');
  await until(()=>evalPage(`!!(${query(visible+' [data-entry="日本어.txt"]')})`),"Unicode file in guest subfolder");
  assert.equal(await evalPage(`document.querySelectorAll('dialog [data-entry]').length`),1);
  await click(visible+' [data-entry="日本어.txt"]');
  await evalPage(`${query(visible)}.dataset.firstPicker="true"`);
  await click(visible+" [data-choose]");
  await until(()=>evalPage(`!!(${query(ready)}) &&
    !${query(visible)}.dataset.firstPicker`),"guest veto reopened the picker");
  assert.match(await evalPage(`${query(visible+" [data-folder]")}.textContent`),/Projects$/);
  assert.equal(await evalPage("document.querySelector('#result').textContent"),"Running");
  await click(visible+' [data-entry="日本어.txt"]');
  await click(visible+" [data-choose]");
  await until(()=>evalPage(`(${query(visible+" [data-folder]")})?.textContent==="C:\\\\Workspace"`),
    "second Open restored start folder");
  await click(visible+" [data-cancel]");

  const save='dialog[open][data-guest-picker=save]';
  await click(save+" [data-choose]");
  await until(()=>evalPage(`!!(${query(save+" [data-overwrite]:not([hidden])")})`),"real overwrite confirmation");
  assert.match(await evalPage(`${query(save+" [data-overwrite-path]")}.textContent`),/Existing\.txt/);
  assert.equal(await evalPage("document.querySelector('#result').textContent"),"Running");
  await click(save+" [data-keep]");
  assert.equal(await evalPage(`${query(save+" [data-overwrite]")}.hidden`),true);
  await click(save+" [data-choose]");
  await click(save+" [data-replace]");

  await until(()=>evalPage(`!!(${query(save+" [data-entries][aria-busy=false]")}) &&
    ${query(save+" [data-filename]")}.value==="Existing.txt"`),"second Save guest picker");
  async function replaceName(text) {
    await click(save+" [data-filename]");
    for (const type of ["keyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,modifiers:2,key:"a",code:"KeyA",windowsVirtualKeyCode:65});
    await call("Input.insertText",{text});
  }
  await replaceName("../Escape.txt");
  await click(save+" [data-choose]");
  assert.match(await evalPage(`${query(save+" [data-error]")}.textContent`),/valid guest file name/);
  assert.equal(await evalPage("document.querySelector('#result').textContent"),"Running");
  await replaceName("新しい");
  await click(save+" [data-choose]");
  assert.equal(await evalPage(`${query(save+" [data-filename]")}.value`),"新しい.txt");
  assert.match(await evalPage(`${query(save+" [data-error]")}.textContent`),/Review the file name/);
  assert.equal(await evalPage("document.querySelector('#result').textContent"),"Running");
  await click(save+" [data-choose]");
  const result=await until(()=>evalPage(
    "document.querySelector('#result').textContent.match(/^(?!Running$).+/)?.[0]"),"AMD64 guest acceptance");
  assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
  const data=await evalPage("Object.assign({},document.querySelector('#result').dataset)");
  assert.deepEqual(JSON.parse(data.choices),[
    {kind:"selected",path:"C:\\Workspace\\Projects\\日本어.txt"},
    {kind:"selected",path:"C:\\Workspace\\Projects\\日本어.txt"},
    {kind:"cancel"},
    {kind:"selected",path:"C:\\Workspace\\Existing.txt",writable:true,overwriteConfirmed:true},
    {kind:"selected",path:"C:\\Workspace\\新しい.txt",writable:true,overwriteConfirmed:false},
  ]);
  const accesses=JSON.parse(data.accesses);
  assert.deepEqual(accesses.filter(([op])=>op==="list").map(([,path])=>path),
    ["C:\\Workspace","C:\\Workspace\\Projects","C:\\Workspace\\Projects","C:\\Workspace","C:\\Workspace","C:\\Workspace"]);
  assert.ok(accesses.every(([,path])=>/^C:\\Workspace(?:$|\\)/u.test(path)));
  assert.equal(data.freshCreated,"false");
  console.log("Chromium reopened on a real guest veto, selected/canceled guest files and confirmed overwrite without writing");
  }
  }
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode===null) {
    const exited=new Promise(resolve=>chrome.once("exit",resolve));chrome.kill();await exited;
  }
  server.closeAllConnections();
  server.close();
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
