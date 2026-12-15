import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runCommand} from '../../build-tools.js';
import {capsuleCoverage} from './coverage.mjs';

const [arg,comctl,shell,mode,gdi]=process.argv.slice(2);
assert(arg && comctl && shell && process.env.CHROME &&
    ((!gdi && (!mode || mode==='--notify')) || (['--compact-alpha','--notify-alpha'].includes(mode) && gdi)) &&
    process.argv.length<=7,
  'Usage: ZIG=zig CHROME=chromium node check.mjs BUILD COMCTL_PE SHELL_71_PE [--notify | --compact-alpha GDI_PE | --notify-alpha GDI_PE]');
const stage=resolve(arg),where=import.meta.dirname;
const notify=mode==='--notify' || mode==='--notify-alpha';
const alpha=mode==='--compact-alpha' || mode==='--notify-alpha';
const caps=readFileSync(resolve(comctl)),shellPe=readFileSync(resolve(shell));
const alphaPe=alpha ? readFileSync(resolve(gdi)) : null;
console.log(JSON.stringify(capsuleCoverage(caps,{notify})));
if (alpha) console.log('Genuine compact fixture GDI PE '+createHash('sha256').update(alphaPe).digest('hex'));
const work=mkdtempSync(join(tmpdir(),'execute-comctl-subclass-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const write=(name,data)=>writeFileSync(join(work,name),data);
const read=name=>readFileSync(join(work,name));

function importLib(name,exports,stem=name) {
  write(stem+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+exports.join('\n')+'\n');
  run('dlltool','-m','i386:x86-64','-d',stem+'.def','-l',stem+'.lib');
}
function compile(name) {
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
      ...(notify?['-DCOMCTL_NOTIFY']:[]),...(alpha?['-DCOMCTL_COMPACT_ALPHA']:[]),'-c',join(where,name+'.c'),'-o',name+'.obj');
}
let server,chrome,socket;
try {
  importLib('kernel32',['GetModuleHandleW','GetProcAddress','ExitProcess']);
  importLib('user32',['DefWindowProcW','RegisterClassW','CreateWindowExW','DestroyWindow','DispatchMessageW',
    ...(alpha?['InvalidateRect','BeginPaint','EndPaint','FillRect']:[])]);
  if (alpha) importLib('msvcrt',['_cputs']);
  importLib('gdi32',['CreateCompatibleDC','CreateDIBSection','DeleteDC','DeleteObject','SelectObject',
    ...(alpha?['CreateSolidBrush','CreateRectRgn','CombineRgn','SelectClipRgn']:[])]);
  importLib('shell32',['Shell_GetImageLists @71 NONAME','ExecuteTestRetireShellImageLists']);
  importLib('comctl32',['SetWindowSubclass @410 NONAME','RemoveWindowSubclass @412 NONAME',
    'DefSubclassProc @413 NONAME','execute_Str_SetPtrW @236 NONAME',
    'execute_DPA_Create @328 NONAME','execute_DPA_Destroy @329 NONAME',
    'execute_DPA_InsertPtr @334 NONAME','execute_DPA_GetPtr @332 NONAME',
    'execute_DSA_Create @320 NONAME','execute_DSA_InsertItem @324 NONAME',
    'execute_DSA_GetItem @322 NONAME','execute_DSA_DestroyCallback @388 NONAME',
    'ImageList_GetIconSize','ImageList_GetImageCount','ImageList_Draw','ImageList_Destroy',
    'HIMAGELIST_QueryInterface','CreatePropertySheetPageW','DestroyPropertySheetPage','InitCommonControlsEx',
    ...(notify?['execute_SendNotify @341 NONAME']:[])]);
  compile('probe');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
    '/out:probe.exe','probe.obj','kernel32.lib','user32.lib','gdi32.lib','shell32.lib','comctl32.lib',
    ...(alpha?['msvcrt.lib']:[]));
  const html=`<!DOCTYPE html><meta charset="utf-8"><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
      import {runProcessGroup} from "/process-group.js";
      const output=document.querySelector("#result"),display=document.querySelector("#workarea");
      try {
        let opened=0;
        new MutationObserver(events=>{
          for (const event of events) for (const node of event.addedNodes)
            if (node instanceof Element && (node.matches("canvas") || node.querySelector("canvas"))) ++opened;
        }).observe(display,{childList:true,subtree:true});
        const get=async path=>new Uint8Array(await (await fetch(path)).arrayBuffer());
        const baseURL=new URL("/assets/",location.href),path=["C:","ExecuteFixture","comctl-capsule.exe"].join(String.fromCharCode(92));
        const files={[path]:await get("/probe.exe"),"shell32.dll":await get("/shell32.dll")};
        await Promise.all(["kernelbase.dll","user32.dll","gdi32.dll"].map(async name=>{
          files[name]=await get("/assets/"+name);
        }));
        const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
        let missing;
        try {await runProcessGroup(core,files,path,()=>{},{baseURL,display});}
        catch (reason) {missing=String(reason);}
        if (!/Missing dependency comctl32[.]dll/i.test(missing ?? ""))
          throw Error("Default guest must not install this capsule: "+missing);
        files["comctl32.dll"]=await get("/comctl32.dll");
        const ordinaryGdi=files["gdi32.dll"];
        const approvedGdi=${alpha} ? await get("/gdi32-alpha.dll") : null;
        if (${notify}) {
          if (${alpha}) files["gdi32.dll"]=approvedGdi;
          let unsupported;
          try {await runProcessGroup(core,files,path,()=>{},{baseURL,display});}
          catch (reason) {unsupported=String(reason);}
          if (!/Missing export SendMessageW in .*user32[.]dll/i.test(unsupported ?? ""))
            throw Error("Default USER must not expose the scoped Notify adapter: "+unsupported);
          files["user32.dll"]=await get("/assets/user32-notify-fixture.dll");
        }
        if (${alpha}) {
          files["gdi32.dll"]=ordinaryGdi;
          let unsupported;
          try {await runProcessGroup(core,files,path,()=>{},{baseURL,display});}
          catch (reason) {unsupported=String(reason);}
          if (!/Missing export GdiAlphaBlend in .*gdi32[.]dll/i.test(unsupported ?? ""))
            throw Error("Default GDI must not expose scoped GdiAlphaBlend: "+unsupported);
          files["gdi32.dll"]=approvedGdi;
        }
        const frames=[];
        const code=await runProcessGroup(core,files,path,output=>{
          if (!${alpha}) return;
          const marker=new TextDecoder().decode(output).trim();
          if (!marker.startsWith("frame-compact-")) return;
          const canvas=[...display.querySelectorAll("canvas")].find(c=>c.width===75 && c.height===50);
          const point=(x,y)=>Array.from(canvas.getContext("2d").getImageData(x,y,1,1).data);
          frames.push(canvas ? [marker,[[13,2],[47,20],[14,2],[48,20],[0,0],[50,10]].map(([x,y])=>point(x,y))] :
                              [marker,"no compact HWND canvas"]);
        },{baseURL,display});
        if (code!==42) throw Error("AMD64 same COMCTL capsule fixture exit "+code);
        if (opened<1) throw Error("No real browser window surfaces: "+opened);
        if (${alpha}) {
          const pixel=v=>[v,v,v,255],guard=v=>Array.from({length:4},()=>pixel(v));
          const expected=[
            ["frame-compact-black",[pixel(44),pixel(53),...guard(0)]],
            ["frame-compact-white",[pixel(213),pixel(218),...guard(255)]],
          ];
          if (JSON.stringify(frames)!==JSON.stringify(expected))
            throw Error("Shell alpha into compact HWND pixel mismatch: "+JSON.stringify(frames));
        }
        output.textContent="PASS default absent; one COMCTL in real AMD64 Shell 71, arrays, strings, page callback and Windows subclass"
          + (${notify} ? "; opted ordinal 341 sends scoped WM_NOTIFY through that live subclass" : "")
          + (${alpha} ? "; real Shell 16/32 pixels over two compact HWND backgrounds: "+JSON.stringify(frames) : "");

      } catch (error) {output.textContent="FAIL "+String(error);}
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (path==='/probe.exe' || path==='/comctl32.dll' || path==='/shell32.dll')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(path==='/comctl32.dll'?caps:path==='/shell32.dll'?shellPe:read('probe.exe'));
      else if (alpha && path==='/gdi32-alpha.dll')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'}).end(alphaPe);
      else if (path==='/process-group.js' || path==='/style.css' || /^\/assets\/[a-z0-9_.-]+$/.test(path))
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
