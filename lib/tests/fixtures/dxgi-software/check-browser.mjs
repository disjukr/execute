import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createReadStream, existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { basename, extname, join, resolve } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { runCommand } from '../../../build-tools.js';
import { buildBuiltins, builtinExports } from '../../../process/builtins-pe.js';

assert(process.argv[2], 'Usage: node lib/tests/fixtures/dxgi-software/check-browser.mjs BUILD');
const build=resolve(process.argv[2]);
const zig=process.env.ZIG ?? 'zig';
const doc=import.meta.dirname;
const lib=resolve(doc,'../../..');
const work=mkdtempSync(join(tmpdir(),'execute-dcomp-texture-'));
let chrome, server, socket;
try {
  function run(...args) { runCommand([zig,...args],work); }
  function importLib(dll) {
    const names=builtinExports(dll);
    writeFileSync(join(work,dll+'.def'),`LIBRARY ${dll}.dll\nEXPORTS\n${names.join('\n')}\n`);
    run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  buildBuiltins(zig,resolve(lib,'../vendor/wine'),work);
  importLib('kernel32');
  // These fixture import libraries resolve the normal runtime GUI DLL exports.
  for (const dll of ['user32','gdi32','dwmapi'])
    run('dlltool','-m','i386:x86-64','-d',join(lib,'wine/dlls',dll+'.def'),'-l',dll+'.lib');
  importLib('msvcrt');
  const cc=['-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-fno-stack-protector','-Werror'];
  run('cc',...cc,'-c',join(doc,'texture.c'),'-o','texture.obj');
  run('cc',...cc,'-DEXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE','-c',join(lib,'wine/dlls/dcomp.c'),'-o','dcomp.obj');
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/out:dcomp.dll','/implib:dcomp.lib',
      '/def:'+join(lib,'wine/dlls/dcomp.def'),
      '/export:ExecuteTestCreateSoftwareDevice=create_software_texture_device',
      '/export:ExecuteTestCreateView=create_software_texture_view',
      '/export:ExecuteTestClearView=clear_software_texture_view',
      '/export:ExecuteTestReleaseView=release_software_texture_view',
      '/export:ExecuteTestUpload=upload_software_texture','dcomp.obj','texture.obj','guest-gui.obj','kernel32.lib');
  run('c++',...cc,'-fno-exceptions','-fno-rtti','-c',join(doc,'dcomp-probe.cpp'),'-o','probe.obj');
  run('lld-link','/machine:x64','/subsystem:windows','/entry:start','/fixed','/nodefaultlib',
      '/out:dcomp-texture-probe.exe','probe.obj','dcomp.lib','gdi32.lib','user32.lib','kernel32.lib','msvcrt.lib');

  server=createServer((req,res)=>{
    const url=new URL(req.url,'http://localhost');
    const name=basename(url.pathname);
    const path=name==='dcomp-browser.html' ? join(doc,name)
      : ['dcomp.dll','dcomp-texture-probe.exe'].includes(name) && !url.pathname.startsWith('/assets/') ? join(work,name)
      : url.pathname.startsWith('/assets/') ? join(build,'assets',name) : join(build,name);
    if (!name || !existsSync(path)) { res.writeHead(404).end(); return; }
    res.writeHead(200,{
      'Content-Type': ({'.js':'text/javascript','.css':'text/css','.html':'text/html','.wasm':'application/wasm'})[extname(path)] ||
        'application/octet-stream',
      'Cross-Origin-Opener-Policy':'same-origin',
      'Cross-Origin-Embedder-Policy':'require-corp',
    });
    createReadStream(path).pipe(res);
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const profile=join(work,'browser');
  chrome=spawn(process.env.CHROME ?? 'google-chrome',[
    '--headless=new','--remote-debugging-port=0','--no-first-run','--user-data-dir='+profile,'about:blank',
  ],{stdio:'ignore'});
  let launchError;
  chrome.on('error',error=>{launchError=error;});
  async function until(test,description) {
    for (let i=0;i<160;i++) {
      if (launchError) throw launchError;
      if (await test()) return;
      await sleep(100);
    }
    throw Error('Timed out: '+description);
  }
  const active=join(profile,'DevToolsActivePort');
  await until(()=>existsSync(active),'Chromium port');
  const port=readFileSync(active,'utf8').split('\n')[0];
  const pages=await (await fetch(`http://127.0.0.1:${port}/json`)).json();
  socket=new WebSocket(pages.find(p=>p.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve; socket.onerror=reject;});
  let id=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data), handle=pending.get(reply.id);
    if (!handle) return;
    pending.delete(reply.id);
    if (reply.error) handle.reject(Error(reply.error.message)); else handle.resolve(reply.result);
  };
  function call(method,params={}) {
    const key=++id;
    const result=new Promise((resolve,reject)=>pending.set(key,{resolve,reject}));
    socket.send(JSON.stringify({id:key,method,params}));
    return result;
  }
  async function evaluate(expression) {
    const reply=await call('Runtime.evaluate',{expression,returnByValue:true});
    if (reply.exceptionDetails) throw Error(reply.exceptionDetails.exception.description);
    return reply.result.value;
  }
  async function key(name) {
    await evaluate('document.querySelector("canvas").focus()');
    for (const type of ['keyDown','keyUp'])
      await call('Input.dispatchKeyEvent',{type,key:name,code:'Key'+name,windowsVirtualKeyCode:name.charCodeAt(0)});
  }
  const read=`JSON.stringify({status:document.querySelector('#status')?.textContent,log:document.querySelector('#stdout')?.textContent,
    pixel:(()=>{const canvas=document.querySelector('canvas'); if(!canvas) return null;
      const ctx=canvas.getContext('2d'); return [[4,3],[5,4],[7,4],[8,4],[10,4],[11,4]].map(([x,y])=>[...ctx.getImageData(x,y,1,1).data]);})()})`;
  async function frame(marker,expected) {
    let seen;
    await until(async ()=>{
      const value=await evaluate(read);
      seen=JSON.parse(value);
      if (seen.status && seen.status!=='Running') throw Error(JSON.stringify(seen));
      return seen.log?.includes(marker+'\n') && expected.every((rgb,i)=>rgb.every((c,k)=>Math.abs(seen.pixel?.[i]?.[k]-c)<=1));
    },marker).catch(error=>{throw Error(`${error.message}: ${JSON.stringify(seen)}`);});
    console.log(marker,seen.pixel);
  }
  const blue=[0,0,255,255], red=[255,0,0,255], green=[0,128,127,255], yellow=[255,255,0,255];
  const background=Array(6).fill(blue);
  await call('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/dcomp-browser.html`});
  await frame('ready',background);
  await key('K'); await frame('open',background);
  await key('E'); await frame('ended',background);
  await key('C'); await frame('first',[red,red,red,green,green,blue]);
  await key('P'); await frame('staged',[red,red,red,green,green,blue]);
  await key('D'); await frame('dirty',[blue,blue,yellow,yellow,green,green]);
  await key('R'); await frame('released',[blue,blue,yellow,yellow,green,green]);
  await key('X'); await frame('removed',background);
  await key('Q');
  await until(async()=>await evaluate('document.querySelector("#status").textContent')==='Exit code 42','guest exit 42');
  console.log('DComp software texture uploaded and cleared actual guest pixels; publication and COM lifetime checks passed');
} finally {
  socket?.close();
  if (chrome?.pid && chrome.exitCode===null && !chrome.signalCode) {
    const done=new Promise(resolve=>chrome.once('exit',resolve));
    chrome.kill();
    await done;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true});
}
