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
assert(runtime && process.env.CHROME, "Usage: CHROME=chromium node verify-controls.mjs BUILD_WITH_TESTS");
const stage=resolve(runtime);

const work=mkdtempSync(join(tmpdir(),'execute-status-fixture-'));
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
  importLib('kernel32',['ExitProcess','GetModuleHandleW','CreateFileMappingW','CloseHandle']);
  importLib('gdi32',['CreateDIBSection','DeleteObject','GetPixel','CreateSolidBrush','SelectObject','GetStockObject']);
  importLib('user32',['RegisterClassW','DefWindowProcW','CreateWindowExW','GetParent','GetClientRect','SendMessageW','PostMessageW','IsWindowEnabled','DestroyWindow','LoadImageW','DestroyIcon','GetDC','ReleaseDC','FillRect',
    'BeginDeferWindowPos','DeferWindowPos','EndDeferWindowPos','GetMessageW','DispatchMessageW','ShowWindow',
    'DrawTextExW','UpdateWindow','SetWindowTextW','GetWindowLongW','GetWindow','GetFocus','SetFocus',
    'GetWindowRect','ClientToScreen','ScreenToClient','SetWindowPos',
    'GetClassInfoExW','GetClassLongPtrW','SetClassLongPtrW','GetIconInfo','UnregisterClassW']);
  importLib('comctl32',['CreateStatusWindowW','TaskDialogIndirect @345','ImageList_Create','ImageList_GetImageCount',
    'ImageList_Destroy','ImageList_ReplaceIcon','ImageList_Draw','ImageList_SetIconSize','ImageList_GetIconSize',
    'ImageList_GetIcon','ImageList_Remove','ImageList_Add']);
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-c',join(import.meta.dirname,'controls-probe.c'),'-o','probe.obj');
  run('rc','/fo','tray.res','--',join(import.meta.dirname,'../../tests/fixtures/tray.rc'));
  write('panel.rc',`STRINGTABLE
BEGIN
  210 "Next step"
  211 "Confirm choice"
  212 "Select an action."
  213 "Remember &choice"
  214 "&Open && resume"
END`);
  run('rc','/fo','panel.res','--','panel.rc');
  run('lld-link','/machine:x64','/entry:start','/subsystem:windows','/nodefaultlib','/out:probe.exe','probe.obj','tray.res','panel.res','kernel32.lib','user32.lib','gdi32.lib','comctl32.lib');
  const html=`<!doctype html><meta charset=utf-8>
    <main class="execute-workarea" id="workarea"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const get=async p=>new Uint8Array(await (await fetch(p)).arrayBuffer());
    const output=document.querySelector("#result");
    try {
      const baseURL=new URL("/assets/",location.href),path=["C:","statusprobe.exe"].join(String.fromCharCode(92));
      const files={[path]:await get("/probe.exe"),"comctl32.dll":await get("/assets/comctl32.dll"),"user32.dll":await get("/assets/user32.dll"),"gdi32.dll":await get("/assets/gdi32.dll"),"kernelbase.dll":await get("/assets/kernelbase.dll")};
      let modal=0;
      const observer=new MutationObserver(()=>{
        const panel=document.querySelector("dialog[open]");
        if (!panel) return;
        const buttons=[...panel.querySelectorAll("button")], input=panel.querySelector("input");
        const ok=!modal ?
            buttons[0]?.autofocus && buttons[0].textContent==="Choose this" &&
                panel.querySelector("h2")?.textContent==="Inspect controls" && !input :
            panel.getAttribute("aria-label")==="Next step" &&
                panel.querySelector("h2")?.textContent==="Confirm choice" &&
                panel.querySelector("p")?.textContent==="Select an action." &&
                panel.querySelector("label")?.textContent==="Remember choice" &&
                input?.checked===(modal===2) && buttons[0]?.textContent==="Open & resume" &&
                buttons[0].getAttribute("aria-keyshortcuts")==="Alt+O" && buttons[1]?.autofocus;
        if (!ok) { output.textContent="FAIL task panel controls "+modal; return; }
        ++modal;
        input?.click();
        if (modal===3) panel.dispatchEvent(new Event("cancel",{cancelable:true}));
        else if (modal===2) panel.dispatchEvent(new KeyboardEvent("keydown",{key:"o",altKey:true}));
        else buttons[0].click();
      });
      observer.observe(document.body,{childList:true,subtree:true,attributes:true});
      const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const code=await runProcessGroup(core,files,path,()=>{},{baseURL,display:document.querySelector("#workarea")});
      output.textContent=code===42 && modal===3 ? "PASS toolbar commands, rebar sizing, mapped alpha strips, progress range and state, tree hierarchy and navigation, report and owner-data lists, tab items and selection, status parts, resource icon replacement and alpha drawing, and task dialogs with resources, mnemonics and verification" : "FAIL guest exit "+code;
    } catch (error) { output.textContent="FAIL "+error.stack; }
    </script>`;
  server=createServer((rq,rs)=>{
    const path=new URL(rq.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    const contentType=({js:'text/javascript',wasm:'application/wasm',css:'text/css'})[path.split('.').at(-1)];
    try {
      if (path==='/') rs.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      else if (path==='/probe.exe')
        rs.writeHead(200,{...headers,'Content-Type':'application/octet-stream'})
          .end(read('probe.exe'));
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
  const tree=await until(async()=>{
    const {result}=await call('Runtime.evaluate',{returnByValue:true,expression:`(()=>{
      const status=document.querySelector('#result')?.textContent;
      if(status?.startsWith('FAIL')) return {error:status};
      if(!document.querySelector('canvas[aria-label="tree-insets"]')) return;
      const canvas=document.querySelector('canvas[aria-label="outline"]');
      if(!canvas) return;
      const child=canvas.parentElement,rect=canvas.getBoundingClientRect();
      // Browser transitions can scale the frame while the app is opening.
      return {x:rect.left,y:rect.top,rect:[child.offsetLeft,child.offsetTop,canvas.width,canvas.height]};
    })()`});
    return result.value;
  });
  assert(!tree.error,tree.error);
  assert.deepEqual(tree.rect,[8,10,196,156]);
  for (const type of ['mousePressed','mouseReleased'])
    await call('Input.dispatchMouseEvent',{type,x:tree.x+4,y:tree.y+4,button:'left',clickCount:1});
  // Sample the foreground Static directly. A sibling without
  // WS_CLIPSIBLINGS may overwrite it, and hiding it restores the Static.
  for (const [title,foreground] of [['child-painted','0,255,0'],['child-hidden','255,0,0']]) {
    const point=await until(async()=>{
      const {result}=await call('Runtime.evaluate',{returnByValue:true,expression:`(()=>{
        const status=document.querySelector('#result')?.textContent;
        if(status?.startsWith('FAIL')) return {error:status};
        if(!document.querySelector('canvas[aria-label="${title}"]')) return;
        const cover=document.querySelector('canvas[aria-label="cover"]');
        if(!cover) return;
        const pixel=x=>cover.getContext('2d').getImageData(x,15,1,1).data.slice(0,3).join(',');
        const rect=cover.getBoundingClientRect();
        return {x:rect.left+15,y:rect.top+15,colors:[pixel(15),pixel(55)]};
      })()`});
      return result.value;
    });
    assert(!point.error,point.error);
    assert.deepEqual(point.colors,[foreground,'255,0,0']);
    for (const type of ['mousePressed','mouseReleased'])
      await call('Input.dispatchMouseEvent',{type,x:point.x,y:point.y,button:'left',clickCount:1});
  }
  const keyboardTarget=await until(async()=>{
    const {result}=await call('Runtime.evaluate',{returnByValue:true,expression:`(()=>{
      const status=document.querySelector('#result')?.textContent;
      if(status?.startsWith('FAIL')) return status;
      const frame=document.querySelector('canvas[aria-label="child-keyboard"]');
      if(frame) return document.activeElement===frame ? 'parent' : document.activeElement.tagName;
    })()`});
    return result.value;
  });
  assert.equal(keyboardTarget,'parent');
  for (const type of ['rawKeyDown','keyUp'])
    await call('Input.dispatchKeyEvent',{type,key:'F8',code:'F8',windowsVirtualKeyCode:119});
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
