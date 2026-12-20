import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runCommand} from '../../build-tools.js';
const [runtime]=process.argv.slice(2);
assert(runtime && process.env.CHROME, "Usage: CHROME=chromium node lib/tests/user32-edit-production/check.mjs BUILD_WITH_TESTS");
const stage=resolve(runtime);

const work=mkdtempSync(join(tmpdir(),'execute-edit-control-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const write=(name,data)=>writeFileSync(join(work,name),data);
const read=name=>readFileSync(join(work,name));
function buildProbe(x86) {
  function importLib(name,entries) {
    const exports=Object.entries(entries).map(([symbol,args])=>x86 ? symbol+'@'+args*4 : symbol);
    write(name+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+exports.join('\n')+'\n');
    run('dlltool','-m',x86?'i386':'i386:x86-64',...(x86?['-k']:[]),'-d',name+'.def','-l',name+'.lib');
  }
  importLib('kernel32',{ExitProcess:1,GetModuleHandleW:1,GetLastError:0,LocalAlloc:2,LocalReAlloc:3,LocalLock:1,LocalUnlock:1,LocalFree:1,LocalSize:1});
  importLib('user32',{RegisterClassW:1,GetClassInfoW:3,DefWindowProcW:4,CreateWindowExW:12,GetParent:1,GetClassNameW:3,MoveWindow:6,GetWindowRect:2,
    GetWindowTextLengthW:1,GetWindowTextW:3,SetWindowTextW:2,GetDlgItemInt:4,SetDlgItemInt:4,GetWindowLongW:2,SendMessageW:4,SetFocus:1,GetFocus:0,
    PostMessageW:4,WaitMessage:0,PeekMessageW:5,GetMessageW:4,TranslateMessage:1,DispatchMessageW:1,DestroyWindow:1});
  run('cc','-target',x86?'x86-windows-gnu':'x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-fno-stack-protector',
    '-c',join(import.meta.dirname,'fixture.c'),'-o','probe.obj');
  run('lld-link',x86?'/machine:x86':'/machine:x64',...(x86?['/safeseh:no']:[]),'/entry:start','/subsystem:windows',
    '/nodefaultlib','/out:probe.exe','probe.obj','kernel32.lib','user32.lib');
  return read('probe.exe');
}
let server,chrome,socket;
try {
  const probes=new Map([['/x64.exe',buildProbe(false)],['/x86.exe',buildProbe(true)]]);
  const html=`<!doctype html><meta charset=utf-8><link rel=stylesheet href="/style.css">
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const get=async p=>new Uint8Array(await (await fetch(p)).arrayBuffer());
    const output=document.querySelector("#result");
    try {
      const baseURL=new URL("/assets/",location.href),path=["C:","editprobe.exe"].join(String.fromCharCode(92));
      const arch=location.search.slice(1),files={[path]:await get("/"+arch+".exe")};
      const libraries=["user32.dll","gdi32.dll","kernelbase.dll"];
      if (arch==="x86") libraries.push("wow64host.exe","ucrtbase.dll","i386-ntdll.dll","i386-kernel32.dll","i386-user32.dll","i386-gdi32.dll");
      for (const library of libraries) files[library]=await get("/assets/"+library);
      const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const code=await runProcessGroup(core,files,path,()=>{},{baseURL,display:document.querySelector("#workarea")});
      output.textContent=code===42 ? "PASS Unicode Edit, dialog integers, password masking, clipboard, undo, paint and browser typing" : "FAIL guest exit "+code;
    } catch (error) { output.textContent="FAIL "+error.stack; }
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (probes.has(path))
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(probes.get(path));
      else if (['/process-group.js','/openal.js','/stream-stretch.js','/style.css'].includes(path) || /^\/assets\/[a-z0-9_.-]+$/.test(path))
        rs.writeHead(200,{...headers,'Content-Type':contentType ?? 'application/octet-stream'})
          .end(readFileSync(join(stage,path.slice(1))));
      else rs.writeHead(404).end();
    } catch {if (!rs.headersSent) rs.writeHead(404);rs.end();}
  }).listen(0,'127.0.0.1');
  await once(server,'listening');
  chrome=spawn(process.env.CHROME,['--headless','--no-sandbox','--disable-dev-shm-usage',
      '--remote-debugging-port=0','--user-data-dir='+join(work,'chrome'),'about:blank'],{stdio:'ignore'});
  async function until(check) {
    for (let i=0;i<300;++i) {
      const result=await check();
      if (result) return result;
      await sleep(100);
    }
    throw Error('Chromium guest fixture timed out');
  }
  const active=join(work,'chrome','DevToolsActivePort');
  await until(()=>existsSync(active));
  const port=readFileSync(active,'utf8').split('\n')[0];
  const pages=await (await fetch('http://127.0.0.1:'+port+'/json')).json();
  socket=new WebSocket(pages.find(page=>page.type==='page').webSocketDebuggerUrl);
  await new Promise((ok,bad)=>{socket.onopen=ok;socket.onerror=bad;});
  let id=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data),target=pending.get(reply.id);
    if (target) {pending.delete(reply.id);target(reply);}
  };
  const call=(method,params)=>new Promise((ok,bad)=>{
    const key=++id;pending.set(key,r=>r.error?bad(r.error):ok(r.result));
    socket.send(JSON.stringify({id:key,method,params}));
  });
  for (const arch of ['x64','x86']) {
    await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/?'+arch});
    let paint;
    try { await until(async()=>{
      const {result}=await call('Runtime.evaluate',{expression:`(() => {
        const status=document.querySelector("#result")?.textContent;
        if (status?.startsWith("FAIL")) return status;
        const canvas=[...document.querySelectorAll("canvas")].find(it=>it.width===380&&it.height===160);
        if (!canvas) return undefined;
        const bits=canvas.getContext("2d").getImageData(3,2,38,16).data;
        let ink=0,white=0;
        for (let i=0;i<bits.length;i+=4) {
          if (bits[i+3]===255 && bits[i]<100) ++ink;
          if (bits[i+3]===255 && bits[i]>240) ++white;
        }
        const field=width=>[...document.querySelectorAll("canvas")].find(it=>it.width===width&&it.height===24)
          ?.getContext("2d").getImageData(0,0,130,24).data;
        const secret=field(130), reference=field(131);
        const masked=secret && reference && reference.some((v,i)=>i%4===3 && v===255 && reference[i-3]<180)
          && reference.every((v,i)=>secret[i]===v);
        return {ink,white,masked};
      })()`,returnByValue:true});
      if (typeof result.value==='string') throw Error(result.value);
      paint=result.value;
      return paint?.ink>20 && paint?.white>100 && paint?.masked;
    }); } catch (error) { throw Error(error.message+" (Edit raster "+JSON.stringify(paint)+")"); }
    // Focus the browser canvas without changing the guest selection.
    await call('Runtime.evaluate',{expression:'[...document.querySelectorAll("canvas")].find(c=>c.width===380).focus()'});
    for (const [key,code,windowsVirtualKeyCode] of [['h','KeyH',72],['é','KeyE',69],['Enter','Enter',13],['x','KeyX',88]]) {
      await call('Input.dispatchKeyEvent',{type:'keyDown',key,code,windowsVirtualKeyCode});
      await call('Input.dispatchKeyEvent',{type:'keyUp',key,code,windowsVirtualKeyCode});
    }
    const result=await until(async()=>{
      const {result}=await call('Runtime.evaluate',{
        expression:'document.querySelector("#result")?.textContent',returnByValue:true,
      });
      return result.value && result.value!=='running' ? result.value : undefined;
    });
    assert.match(result,/^PASS /);
    console.log(arch,result);
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const exit=once(chrome,'exit');
    chrome.kill();
    await Promise.race([exit,sleep(1500)]);
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:5,retryDelay:100});
}
