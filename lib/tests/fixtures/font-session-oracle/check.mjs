import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createReadStream,existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {extname,join,resolve,sep} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {runCommand} from '../../../build-tools.js';
import {builtinExports} from '../../../process/builtins-pe.js';

assert(process.argv[2],'Usage: node lib/tests/fixtures/font-session-oracle/check.mjs BUILD');
const dir=resolve(process.argv[2]),here=import.meta.dirname;
const temp=mkdtempSync(join(tmpdir(),'execute-font-oracle-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],temp);
let server,chrome,socket,chromeDone;
try {
  for (const [dll,symbols] of Object.entries({
    kernel32:builtinExports('kernel32'),
    gdi32:['AddFontResourceExW','RemoveFontResourceExW','EnumFontFamiliesExW',
      'CreateCompatibleDC','DeleteDC','CreateFontIndirectW','SelectObject',
      'GetTextMetricsW','GetTextExtentPoint32W','DeleteObject']
  })) {
    writeFileSync(join(temp,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+symbols.join('\n')+'\n');
    run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  for (const role of ['controller','producer','consumer']) {
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
      '-D'+role.toUpperCase(),'-c',join(here,'guest.c'),'-o',role+'.obj');
    run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
      '/out:'+role+'.exe',role+'.obj','kernel32.lib','gdi32.lib');
  }
  server=createServer((req,res)=>{
    const url=new URL(req.url,'http://localhost');
    const role=/^\/oracle\/(controller|producer|consumer)\.exe$/.exec(url.pathname);
    const runtime=resolve(dir,'.'+url.pathname);
    const file=url.pathname==='/' ? join(here,'scenario.html') : role ? join(temp,role[1]+'.exe') : runtime;
    if ((!role && url.pathname!=='/' && !runtime.startsWith(dir+sep)) || !existsSync(file))
      return res.writeHead(404).end();
    res.writeHead(200,{
      'Content-Type':{'.html':'text/html','.js':'text/javascript','.wasm':'application/wasm'}[extname(file)] ??
        'application/octet-stream',
      'Cross-Origin-Opener-Policy':'same-origin',
      'Cross-Origin-Embedder-Policy':'require-corp'
    });
    createReadStream(file).pipe(res);
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const profile=join(temp,'profile');
  chrome=spawn(process.env.CHROME ?? 'google-chrome',
    ['--headless=new','--remote-debugging-port=0','--user-data-dir='+profile,'--no-first-run','about:blank'],
    {stdio:'ignore'});
  let launchError;
  chromeDone=new Promise(resolve=>{
    chrome.once('error',error=>{launchError=error;resolve();});
    chrome.once('exit',resolve);
  });
  async function until(check) {
    for (let i=0;i<300;i++) {
      if (launchError) throw launchError;
      const result=await check();
      if (result) return result;
      await delay(100);
    }
    throw Error('Timed out: '+check);
  }
  const portFile=join(profile,'DevToolsActivePort');
  await until(()=>existsSync(portFile));
  const port=readFileSync(portFile,'utf8').split('\n')[0];
  const pages=await (await fetch('http://127.0.0.1:'+port+'/json')).json();
  socket=new WebSocket(pages.find(page=>page.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{
    socket.addEventListener('open',resolve,{once:true});
    socket.addEventListener('error',reject,{once:true});
  });
  const pending=new Map();
  let seq=0;
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const complete=pending.get(message.id);
    if (complete) {pending.delete(message.id);complete(message);}
  };
  async function call(method,params) {
    const id=++seq;
    const reply=new Promise(resolve=>pending.set(id,resolve));
    socket.send(JSON.stringify({id,method,params}));
    const message=await reply;
    if (message.error) throw Error(message.error.message);
    return message.result;
  }
  await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'});
  const result=await until(async()=>{
    const value=await call('Runtime.evaluate',{
      expression:"document.querySelector('#status')?.textContent",
      returnByValue:true
    });
    const text=value.result.value;
    return text && text!=='Running' ? text : undefined;
  });
  assert.equal(result,JSON.stringify(['ready','failed','absent','cancelled']));
  console.log('AMD64 compact GDI consumed the validated catalog in two private browser guest processes; independent failure, absent and cancellation passed');
} finally {
  socket?.close();
  chrome?.kill();
  if (chromeDone) await chromeDone;
  if (server) await new Promise(resolve=>server.close(resolve));
  rmSync(temp,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
