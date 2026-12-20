import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runCommand} from '../../build-tools.js';

const [arg,mode]=process.argv.slice(2);
assert(arg && process.env.CHROME && (!mode || mode==='--expect-no-wndproc'),
  'Usage: ZIG=zig CHROME=chromium node check.mjs BUILD [--expect-no-wndproc]');
const expectNoProc=mode==='--expect-no-wndproc';
const stage=resolve(arg),where=import.meta.dirname;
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
      '-c',join(where,name+'.c'),'-o',name+'.obj');
}
function assertOrdinalImports(image) {
  const u16=p=>image.readUInt16LE(p),u32=p=>image.readUInt32LE(p);
  const pe=u32(0x3c),opt=pe+24,sec=opt+u16(pe+20);
  assert.equal(u16(pe+4),0x8664);
  function offset(rva) {
    for (let n=0;n<u16(pe+6);++n) {
      const s=sec+n*40,d=rva-u32(s+12);
      if (d>=0 && d<u32(s+16)) return u32(s+20)+d;
    }
    throw Error('Fixture RVA outside file '+rva.toString(16));
  }
  function str(rva) {
    const p=offset(rva);
    return image.toString('ascii',p,image.indexOf(0,p));
  }
  const found=[];
  for (let desc=offset(u32(opt+120));u32(desc+12);desc+=20) {
    if (str(u32(desc+12)).toLowerCase()!=='comctl32.dll') continue;
    for (let thunk=offset(u32(desc));image.readBigUInt64LE(thunk);thunk+=8) {
      const val=image.readBigUInt64LE(thunk);
      assert(val&(1n<<63n),'Fixture must really import by ordinal');
      found.push(Number(val&0xffffn));
    }
  }
  assert.deepEqual(found.sort((a,b)=>a-b),[410,411,412,413]);
}
let server,chrome,socket;
try {
  importLib('kernel32',['GetProcessHeap','HeapAlloc','HeapFree','GetCurrentProcessId','GetCurrentThreadId',
    'CreateThread','WaitForSingleObject','GetExitCodeThread','CloseHandle','ExitProcess']);
  importLib('ntdll',['RtlEnterCriticalSection','RtlLeaveCriticalSection']);
  importLib('user32',['GetWindowThreadProcessId','IsWindowUnicode','GetWindowLongPtrW','SetWindowLongPtrW',
    'GetPropW','SetPropW','RemovePropW','CallWindowProcW','DefWindowProcW','RegisterClassW','CreateWindowExW',
    'DestroyWindow','DispatchMessageW']);
  importLib('comctl32',['SetWindowSubclass @410 NONAME','GetWindowSubclass @411 NONAME','RemoveWindowSubclass @412 NONAME',
    'DefSubclassProc @413 NONAME'],'ordinal');
  compile('subclass');
  compile('probe');
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/dynamicbase','/def:'+join(where,'subclass.def'),
    '/out:comctl32.dll','subclass.obj','kernel32.lib','ntdll.lib','user32.lib');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
    '/out:probe.exe','probe.obj','kernel32.lib','user32.lib','ordinal.lib');
  assertOrdinalImports(read('probe.exe'));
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
        const baseURL=new URL("/assets/",location.href),path=["C:","ExecuteFixture","comctl-subclass.exe"].join(String.fromCharCode(92));
        const files={[path]:await get("/probe.exe"),"comctl32.dll":await get("/comctl32.dll")};
        await Promise.all(["kernelbase.dll","user32.dll","gdi32.dll"].map(async name=>{
          files[name]=await get("/assets/"+name);
        }));
        const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
        const code=await runProcessGroup(core,files,path,()=>{},{baseURL,display});
        if (code!==42) throw Error("AMD64 window subclass fixture exit "+code);
        if (opened<2) throw Error("No real browser window surfaces: "+opened);
        output.textContent="PASS 410/411/412/413 in actual AMD64 windows, callbacks, siblings and destroy";
      } catch (error) {output.textContent="FAIL "+String(error);}
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (path==='/probe.exe' || path==='/comctl32.dll')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'}).end(read(path.slice(1)));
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
  await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'});
  const result=await until(async()=>{
    const {result}=await call('Runtime.evaluate',{
      expression:'document.querySelector("#result")?.textContent',returnByValue:true,
    });
    return result.value && result.value!=='running' ? result.value : undefined;
  });
  if (expectNoProc) assert.equal(result,'FAIL Error: AMD64 window subclass fixture exit 33');
  else assert.match(result,/^PASS /);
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
