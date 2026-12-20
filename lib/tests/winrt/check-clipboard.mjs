import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runCommand} from '../../build-tools.js';
const [runtime,,test,arch]=process.argv.slice(2);
const x86=arch==='x86';
const drop=test==='drop',drag=test==='drag';
assert(!drag || !x86,"Local OLE drag sources require AMD64");
assert(runtime && process.env.CHROME, "Usage: CHROME=chromium node lib/tests/winrt/check-clipboard.mjs RUNTIME [COM_ASSETS] [clipboard|drop|drag] [x86]");
const stage=resolve(runtime),com=resolve(process.argv[3] ?? join(stage,'assets'));

const work=mkdtempSync(join(tmpdir(),'execute-ole-clipboard-fixture-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const write=(name,data)=>writeFileSync(join(work,name),data);
const read=name=>readFileSync(join(work,name));
function importLib(name,exports) {
  const names=Object.entries(exports).map(([key,count])=>x86 ? key+'@'+count*4 : key);
  write(name+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+names.join('\n')+'\n');
  run('dlltool','-m',x86?'i386':'i386:x86-64',...(x86?['-k']:[]),'-d',name+'.def','-l',name+'.lib');
}
let server,chrome,socket;
try {
  importLib('kernel32',{ExitProcess:1,GlobalAlloc:2,GlobalLock:1,GlobalUnlock:1});
  importLib('user32',{OpenClipboard:1,CloseClipboard:0,EmptyClipboard:0,SetClipboardData:2,RegisterClassW:1,
    DefWindowProcW:4,CreateWindowExW:12,GetMessageW:4,DispatchMessageW:1,DestroyWindow:1,PostQuitMessage:1,
    ...(drop?{ShowWindow:2}:{}),
    ...(drag?{SetCursorPos:2,PostMessageW:4,GetCapture:0}:{})});
  importLib('ole32',{OleInitialize:1,OleUninitialize:0,OleGetClipboard:1,ReleaseStgMedium:1,
    RegisterDragDrop:2,RevokeDragDrop:1,...(drag?{DoDragDrop:4}:{})});
  run('cc','-target',x86?'x86-windows-gnu':'x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin',
    '-c',join(import.meta.dirname,drag?'drag-fixture.c':drop?'drop-fixture.c':'clipboard-fixture.c'),'-o','probe.obj');
  run('lld-link',x86?'/machine:x86':'/machine:x64','/entry:start','/subsystem:windows','/nodefaultlib',
    ...(x86?['/fixed','/safeseh:no']:[]),
    '/out:probe.exe','probe.obj','kernel32.lib','user32.lib','ole32.lib');
  const html=`<!doctype html><meta charset=utf-8>
    <link rel="stylesheet" href="/style.css">
    <style>.execute-workarea{position:relative;width:700px;height:450px}</style>
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const get=async p=>new Uint8Array(await (await fetch(p)).arrayBuffer());
    const output=document.querySelector("#result");
    try {
      const baseURL=new URL("/assets/",location.href),path=["C:","clip.exe"].join(String.fromCharCode(92));
      const files={[path]:await get("/probe.exe"),"combase.dll":await get("/combase.dll"),"ole32.dll":await get("/ole32.dll"),
        "user32.dll":await get("/assets/user32.dll"),"gdi32.dll":await get("/assets/gdi32.dll"),"kernelbase.dll":await get("/assets/kernelbase.dll")};
      if (${x86}) {
        for (const name of ['wow64host.exe','i386-ole32.dll','i386-advapi32.dll','i386-rpcrt4.dll',
            'i386-user32.dll','i386-kernel32.dll','i386-ntdll.dll','i386-gdi32.dll','i386-comctl32.dll','rpcrt4.dll'])
          files[name]=await get('/assets/'+name);
      } else if (${drop||drag}) files["comctl32.dll"]=await get("/assets/comctl32.dll");
      const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const code=await runProcessGroup(core,files,path,()=>{},{baseURL,display:document.querySelector("#workarea")});
      output.textContent=code===42 ? (${drop} ? "PASS Chromium Unicode text drop, reentrant revoke, and HWND destruction" :
        ${drag} ? "PASS OLE local drop, Escape cancellation, effect filtering and reentrant revoke" :
        "PASS OLE paired init, empty clipboard, Unicode IDataObject snapshot, actual enumeration and release") : "FAIL guest exit "+code;
    } catch (error) { output.textContent="FAIL "+error.stack; }
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (path==='/combase.dll' || path==='/ole32.dll')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'}).end(readFileSync(join(com,path.slice(1))));
      else if (path==='/probe.exe')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(read('probe.exe'));
      else if (path==='/style.css')
        rs.writeHead(200,{...headers,'Content-Type':'text/css'}).end(readFileSync(join(stage,'style.css')));
      else if (['/process-group.js','/openal.js','/stream-stretch.js'].includes(path))
        rs.writeHead(200,{...headers,'Content-Type':'text/javascript'})
          .end(readFileSync(new URL('../../browser'+path,import.meta.url)));
      else if (/^\/assets\/[a-z0-9_.-]+$/.test(path))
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
  await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'});
  if (drop) {
    const point=await until(async()=>{
      const {result}=await call('Runtime.evaluate',{expression:
        '(()=>{const out=document.querySelector("#result")?.textContent;if(out?.startsWith("FAIL"))return {failure:out};'+
        'const canvas=document.querySelector("canvas");if(!canvas)return;const b=canvas.getBoundingClientRect();'+
        'if(b.width>40&&b.height>40)return {x:b.left+33,y:b.top+39};})()',returnByValue:true});
      return result.value;
    });
    assert(!point.failure,point.failure);
    const data={items:[{mimeType:'text/plain',data:'AβZ'}],dragOperationsMask:1};
    for (const type of ['dragEnter','dragOver','drop'])
      await call('Input.dispatchDragEvent',{type,...point,data});
  }
  const result=await until(async()=>{
    const {result}=await call('Runtime.evaluate',{
      expression:'document.querySelector("#result")?.textContent',returnByValue:true,
    });
    return result.value && result.value!=='running' ? result.value : undefined;
  });
  assert.match(result,/^PASS /);
  console.log(result);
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
