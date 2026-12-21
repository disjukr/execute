// Exercise the same guest picker dispatch used by the browser runtime.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createServer } from "node:http";
import { existsSync,mkdtempSync,readFileSync,rmSync } from "node:fs";
import { dirname,extname,join,resolve } from "node:path";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";
import { setTimeout as delay } from "node:timers/promises";

const here=dirname(fileURLToPath(import.meta.url));
const [, ,runtime,capsule,mode]=process.argv;
const legacy=mode==="--legacy";
const print=mode==="--print";
const browse=mode==="--browse";
const executable=browse?"browse-folder-browser.exe":print?"print-file-dialog.exe":legacy?"legacy-file-dialog-browser.exe":"file-dialog-browser.exe";
assert.ok(runtime&&capsule,"usage: node lib/tests/file-dialog/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=(dir,name)=>readFileSync(join(dir,name));
const runtimeAssets=resolve(runtime,"assets");
const pages=new Map([
  ["/",read(here,"browser.html")],
  ["/browser.mjs",read(here,print?"print-browser.mjs":"browser.mjs")],
  ["/browser/shell/names.js",read(resolve(here,"../../browser/shell"),"names.js")],
  ["/workspace-picker.js",read(resolve(here,"../../wine/file-dialog"),"workspace-picker.js")],
  ["/process-group.js",read(runtime,"process-group.js")],
  ["/openal.js",read(runtime,"openal.js")],
  ["/stream-stretch.js",read(runtime,"stream-stretch.js")],
  ["/assets/run.js",read(runtimeAssets,"run.js")],
  ["/assets/server-worker.js",read(runtimeAssets,"server-worker.js")],
  ["/assets/comdlg32.dll",read(capsule,"comdlg32.dll")],
  ["/assets/"+executable,read(capsule,executable)],
]);
for (const name of ["process.wasm","process-server.wasm","process-worker.js","process-services.js",
                    "threads.js","pe.js","api-set-schema.js","kernelbase.dll","shell32.dll"])
  pages.set("/assets/"+name,read(runtimeAssets,name));
if (print || browse) for (const name of ["user32.dll","gdi32.dll"])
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
  async function click(selector,modifiers=0) {
    const node=query(selector);
    const position=await until(()=>evalPage(
      `(()=>{const e=${node};if(!e||e.disabled||!e.getClientRects().length)return null;
      const r=e.getBoundingClientRect();return {x:r.x+r.width/2,y:r.y+r.height/2}})()`),selector);
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{...position,type,button:"left",clickCount:1,modifiers});
  }
  const visible="dialog[open]";
  const ready=visible+" [data-entries][aria-busy=false]";
  await call("Runtime.enable");
  await call("Log.enable");
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"+(browse?"?browse":legacy?"?legacy":"")});
  if (print) {
    const result=await until(()=>evalPage(
      "document.querySelector('#result')?.textContent.match(/^(?!Running$).+/)?.[0]"),"AMD64 headless print metadata");
    assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
    assert.equal(await evalPage("document.querySelectorAll('dialog[open]').length"),0);
    console.log("Chromium AMD64 COMDLG print metadata: real guest DLLs and no modal UI, host printing or runtime overrides");
  } else {
  async function chooseSecondType() {
    const selector=visible+" [data-filter]";
    await evalPage(query(selector)+".focus()");
    for (const type of ["keyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key:"End",code:"End",windowsVirtualKeyCode:35});
    await until(()=>evalPage('!!('+query(ready)+') && '+query(selector)+'.value==="2"'),"select second file type");
  }
  await until(async ()=>{
    const {ready:listed,text}=await evalPage(`({ready:!!(${query(ready)}),text:document.querySelector('#result')?.textContent})`);
    if (text && text!=="Running") throw Error(text+" "+JSON.stringify(diagnostics));
    if (diagnostics.length) throw Error(JSON.stringify(diagnostics));
    return listed;
  },"initial guest folder listing");
  if (browse) {
    const root="C:\\Workspace\\Projects";
    const read=sel=>evalPage(query(visible+" "+sel)+".textContent");
    assert.equal(await read("h2"),"게스트 폴더");
    assert.equal(await read("[data-folder]"),root+"\\자료");
    assert.equal(await read("[data-choose]"),"여기 선택");
    await click(visible+" [data-up]");
    await until(async()=>await read("[data-folder]")===root,"parent folder");
    assert.equal(await evalPage(query(visible+" [data-up]")+".disabled"),true);
    assert.equal(await evalPage("document.querySelectorAll('dialog [data-entry]').length"),1);
    await click(visible+" [data-choose]");
    await until(async()=>await evalPage(query(visible+" h2")+"?.textContent")==="Cancel folder","second folder dialog");
    await click(visible+" [data-cancel]");
    await until(async()=>await evalPage(query(visible+" h2")+"?.textContent")==="ANSI folder","ANSI folder dialog");
    assert.equal(await read("[data-folder]"),root);
    await click(visible+" [data-choose]");
    const result=await until(()=>evalPage(
      "document.querySelector('#result').textContent.match(/^(?!Running$).+/)?.[0]"),"folder browser");
    assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
    const choices=await evalPage("document.querySelector('#result').dataset.choices");
    assert.deepEqual(JSON.parse(choices),[{kind:"selected",path:root},{kind:"cancel"},{kind:"selected",path:root}]);
    console.log("SHBrowseForFolderW/A returned guest folder PIDLs with selection callbacks, root bounds and cancellation");
  } else if (legacy) {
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
    await nextPicker(visible+" [data-replace]","save overwrite");
    await readyTitle("Open several guest files");
    const first=visible+' [data-entry="Existing.txt"]', last=visible+' [data-entry="日本.txt"]';
    const selected=()=>evalPage('document.querySelectorAll("dialog[open] [aria-pressed=true]").length');
    await click(last);
    await nextPicker(visible+" [data-choose]","single Explorer selection");
    await click(first);
    await click(last,8); // Shift selects a range.
    assert.equal(await selected(),2);
    await nextPicker(visible+" [data-choose]","short Explorer buffer");
    await click(first);
    await click(last,2); // Ctrl adds or removes one entry.
    assert.equal(await selected(),2);
    await click(last,2);
    assert.equal(await selected(),1);
    await click(last,2);
    await nextPicker(visible+" [data-choose]","accepted Explorer selection");
    await readyTitle("Save a guest copy");
    assert.equal(await evalPage(query(visible+" [data-filename]")+".value"),"新しい.md");
    await click(visible+" [data-choose]");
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
      {kind:"selected",path:"C:\\Workspace\\日本.txt"},
      {kind:"selected",path:"C:\\Workspace\\Existing.txt",additionalPaths:["C:\\Workspace\\日本.txt"]},
      {kind:"selected",path:"C:\\Workspace\\Existing.txt",additionalPaths:["C:\\Workspace\\日本.txt"]},
      {kind:"selected",path:"C:\\Workspace\\新しい.md",writable:true,overwriteConfirmed:false},
    ]);
    assert.deepEqual(JSON.parse(data.recent),["C:\\Workspace\\Existing.txt","C:\\Workspace\\日本.txt","C:\\Workspace\\新しい.md"]);
    assert.equal(data.freshCreated,"false");
    assert.ok(JSON.parse(data.accesses).every(([,path])=>path==="C:\\Workspace" || path.startsWith("C:\\Workspace\\")));
    console.log("Chromium AMD64 legacy picker passed cancel, Unicode, overwrite, TLS, Explorer Ctrl/Shift selections and guest recent documents");
  } else {
  assert.equal(await evalPage(`${query(visible+" h2")}.textContent`),"Open guest text");
  assert.ok(await evalPage(`${query(visible+" [data-up]")}.disabled`));
  assert.equal(await evalPage(`document.querySelectorAll('dialog [data-entry]').length`),2);
  await chooseSecondType();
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
  await chooseSecondType();
  assert.equal(await evalPage(query(save+" [data-filename]")+".value"),"Existing.md");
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
  assert.equal(await evalPage(query(save+" [data-filename]")+".value"),"新しい.md");
  assert.match(await evalPage(`${query(save+" [data-error]")}.textContent`),/Review the file name/);
  assert.equal(await evalPage("document.querySelector('#result').textContent"),"Running");
  await click(save+" [data-choose]");
  const result=await until(()=>evalPage(
    "document.querySelector('#result').textContent.match(/^(?!Running$).+/)?.[0]"),"AMD64 guest acceptance");
  assert.equal(result,"Exit code 42",JSON.stringify(diagnostics));
  const data=await evalPage("Object.assign({},document.querySelector('#result').dataset)");
  assert.deepEqual(JSON.parse(data.choices),[
    {kind:"selected",path:"C:\\Workspace\\Projects\\日本어.txt",filterIndex:2},
    {kind:"selected",path:"C:\\Workspace\\Projects\\日本어.txt"},
    {kind:"cancel"},
    {kind:"selected",path:"C:\\Workspace\\Existing.txt",writable:true,overwriteConfirmed:true},
    {kind:"selected",path:"C:\\Workspace\\新しい.md",writable:true,overwriteConfirmed:false,filterIndex:2},
  ]);
  const accesses=JSON.parse(data.accesses);
  assert.deepEqual(accesses.filter(([op])=>op==="list").map(([,path])=>path),
    ["C:\\Workspace","C:\\Workspace","C:\\Workspace\\Projects","C:\\Workspace\\Projects",
      "C:\\Workspace","C:\\Workspace","C:\\Workspace","C:\\Workspace"]);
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
