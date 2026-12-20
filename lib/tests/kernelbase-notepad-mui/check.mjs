import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as sleep} from 'node:timers/promises';
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runCommand} from '../../build-tools.js';
import {stripTypeScriptTypes} from 'node:module';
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
  importLib('kernel32',['ExitProcess','GetCommandLineW','LocalFree']);
  importLib('kernelbase',['LoadLibraryW','LoadStringW','FindResourceW','FindResourceExW','SizeofResource','LoadResource','LockResource','FormatMessageW']);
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
  const satellite=en.indexOf(signature,en.length-65536);
  assert(satellite>=0 && en.readUInt32LE(satellite+16)===0x12);
  write('satellite-marker.bin',en.subarray(satellite,satellite+en.readUInt32LE(satellite+4)));
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/out:probe.dll','probe.res');
  for (const [name,label] of [['first','First'],['second','Second']]) {
    // One Unicode MESSAGE_RESOURCE_ENTRY for message 42 in each satellite.
    const text=Buffer.from(label+"\0","utf16le");
    const table=Buffer.alloc((20+text.length+3)&~3);
    table.writeUInt32LE(1,0);
    table.writeUInt32LE(42,4);
    table.writeUInt32LE(42,8);
    table.writeUInt32LE(16,12);
    table.writeUInt16LE(table.length-16,16);
    table.writeUInt16LE(1,18);
    text.copy(table,20);
    write(name+'.bin',table);
    write(name+'.rc','LANGUAGE 9, 1\n1 MUI "satellite-marker.bin"\n1 11 "'+name+'.bin"\nSTRINGTABLE BEGIN\n  4 "'+label+'"\nEND\n');
    run('rc','/fo',name+'.res','--',name+'.rc');
    run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/out:'+name+'.mui',name+'.res');
  }
  const html=`<!doctype html><meta charset=utf-8>
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    import {guestFiles} from "/guest-files.ts";
    import {memoryFileSystem} from "/file-system.ts";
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
      const module=await get("/probe.dll");
      for (const name of ["first","second"]) {
        const folder=["C:","MUI",name,""].join(slash);
        files[folder+name+".dll"]=module;
        files[folder+"en-US"+slash+name+".dll.mui"]=await get("/"+name+".mui");
      }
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
      const fallbackFiles=guestFiles(memoryFileSystem({[directory+"ko-KR"+slash+"notepad.exe.mui"]:ko}));
      const request=fallbackFiles.request.bind(fallbackFiles);
      let attempts=0;
      const missing=(directory+"en-US"+slash+"notepad.exe.mui").toLowerCase();
      fallbackFiles.request=async (pid,q)=>{
        // A transient access failure must be retried. Once the file is known
        // to be absent, only an explicit language request should probe again.
        if (q.op==="fileOpen" && q.path.toLowerCase()===missing && ++attempts===1) return {status:5};
        return request(pid,q);
      };
      code=await runProcessGroup(core,files,path,()=>{},{...options,guestFiles:fallbackFiles,commandLine:"Fallback"});
      if (code===42 && attempts!==3) throw Error("Unexpected preferred MUI open count: "+attempts);
      output.textContent=code===42 ? "PASS native Notepad MUI resources, loaded DLL cache isolation, fallback, and checksum rejection" : "FAIL fallback guest exit "+code;
    } catch (error) { output.textContent="FAIL "+error.stack; }
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (['/guest-files.ts','/file-system.ts','/directory-query.ts','/memory-directory-watch.ts','/windows-path.ts'].includes(path))
        rs.writeHead(200,{...headers,'Content-Type':'text/javascript'})
          .end(stripTypeScriptTypes(readFileSync(join(import.meta.dirname,'../../browser',path.slice(1)),'utf8')));
      else if (['/probe.exe','/probe.dll','/en-US.mui','/ko-KR.mui','/first.mui','/second.mui'].includes(path))
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(read(path.slice(1)));
      else if (['/process-group.js','/openal.js','/stream-stretch.js'].includes(path) || /^\/assets\/[a-z0-9_.-]+$/.test(path))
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
