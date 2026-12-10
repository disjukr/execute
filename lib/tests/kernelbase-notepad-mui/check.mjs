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
assert(runtime && process.env.CHROME, "Usage: CHROME=chromium node lib/tests/kernelbase-notepad-mui/check.mjs BUILD_WITH_TESTS");
const stage=resolve(runtime);

const work=mkdtempSync(join(tmpdir(),'execute-mui-fixture-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const write=(name,data)=>writeFileSync(join(work,name),data);
const read=name=>readFileSync(join(work,name));
function importLib(name,exports) {
  write(name+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+exports.join('\n')+'\n');
  run('dlltool','-m','i386:x86-64','-d',name+'.def','-l',name+'.lib');
}
let server,chrome,socket;
try {
  importLib('kernel32',['ExitProcess','GetCommandLineW']);
  importLib('kernelbase',['LoadStringW','FindResourceW','FindResourceExW','SizeofResource','LoadResource','LockResource']);
  importLib('user32',['LoadMenuW','GetSubMenu','GetMenuItemID','LoadAcceleratorsW']);
  const win=process.env.windir + '/System32/';
  const app=readFileSync(win+'notepad.exe');
  const en=readFileSync(win+'en-US/notepad.exe.mui'),ko=readFileSync(win+'ko-KR/notepad.exe.mui');
  const signature=Buffer.from('cdfecdfe','hex');
  const marker=app.indexOf(signature,app.length-65536);
  assert(marker>=0 && app.readUInt32LE(marker+16)===0x11);
  write('marker.bin',app.subarray(marker,marker+app.readUInt32LE(marker+4)));
  write('probe.rc','1 MUI "marker.bin"\n');
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-DUNICODE',
    '-c',join(import.meta.dirname,'fixture.c'),'-o','probe.obj');
  run('rc','/fo','probe.res','--','probe.rc');
  run('lld-link','/machine:x64','/entry:start','/subsystem:windows','/nodefaultlib',
    '/out:probe.exe','probe.obj','probe.res','kernel32.lib','kernelbase.lib','user32.lib');
  write('en-US.mui',en);
  write('ko-KR.mui',ko);
  const html=`<!doctype html><meta charset=utf-8>
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const get=async p=>new Uint8Array(await (await fetch(p)).arrayBuffer());
    const output=document.querySelector("#result");
    try {
      const baseURL=new URL("/assets/",location.href),slash=String.fromCharCode(92);
      const directory=["C:","Windows","System32",""].join(slash),path=directory+"notepad.exe";
      const en=await get("/en-US.mui"),ko=await get("/ko-KR.mui");
      const files={[path]:await get("/probe.exe"),
        [directory+"en-US"+slash+"notepad.exe.mui"]:en,[directory+"ko-KR"+slash+"notepad.exe.mui"]:ko,
        "user32.dll":await get("/assets/user32.dll"),"gdi32.dll":await get("/assets/gdi32.dll"),
        "kernelbase.dll":await get("/assets/kernelbase.dll")};
      const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const options={baseURL,display:document.querySelector("#workarea")};
      let code=await runProcessGroup(core,files,path,()=>{},options);
      if (code !== 42) throw Error("localized guest exit " + code);
      const marker=en.findIndex((byte,i)=>i>512 && byte===205 && en[i+1]===254 && en[i+2]===205 && en[i+3]===254);
      en[marker+29]^=1;

      code=await runProcessGroup(core,files,path,()=>{},{...options,commandLine:"Bad"});
      if (code!==42) throw Error("bad checksum guest exit "+code);
      const image=files[path];
      const config=image.findIndex((byte,i)=>i>512 && byte===205 && image[i+1]===254 && image[i+2]===205 && image[i+3]===254);
      const fallback=new DataView(image.buffer).getUint32(config+124,true);
      if (!fallback) throw Error("Neutral MUI configuration has no fallback language");
      for (const [i,ch] of [..."ko-KR"].entries()) image[config+fallback+i*2]=ch.charCodeAt(0);
      delete files[directory+"en-US"+slash+"notepad.exe.mui"];
      code=await runProcessGroup(core,files,path,()=>{},{...options,commandLine:"Fallback"});
      output.textContent=code===42 ? "PASS native Notepad MUI strings, fallback, real menu and accelerators, and checksum rejection" : "FAIL fallback guest exit "+code;
    } catch (error) { output.textContent="FAIL "+error.stack; }
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (path==='/probe.exe' || path==='/en-US.mui' || path==='/ko-KR.mui')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(read(path.slice(1)));
      else if (path==='/process-group.js' || /^\/assets\/[a-z0-9_.-]+$/.test(path))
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
