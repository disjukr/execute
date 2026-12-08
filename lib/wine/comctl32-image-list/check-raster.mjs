import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {mkdtempSync,readdirSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {runInThisContext} from 'node:vm';
import {runCommand} from '../../build-tools.js';
import {readWorkerKernelThunks} from '../../tests/wine-gdi-dpi-overlay.mjs';

const [build,wine,mode,supplied,...extra]=process.argv.slice(2);
const noBitBlt=mode==='--expect-no-bitblt',noAlpha=mode==='--expect-no-alpha';
const composed=mode==='--alpha-capsule';
const draw=mode==='--alpha-draw' || noAlpha || composed,pair=mode==='--alpha-pair' || draw;
assert(build && wine && (!mode || noBitBlt || pair) && !!supplied===composed && !extra.length,
  'Usage: check-raster.mjs BUILD PINNED_WINE_DLLS [--expect-no-bitblt | --alpha-pair | --alpha-draw | --expect-no-alpha | --alpha-capsule FILE]');

const handoff=process.env.EXECUTE_COMCTL_ALPHA_FIXTURE_DIR;
const shell71=process.env.EXECUTE_COMCTL_SHELL71_FIXTURE==='1';
assert(!shell71 || handoff, 'Shell #71 proofs require the explicit COMCTL handoff directory');
assert(!composed || (!handoff && !shell71),
  'The composed-alpha diagnostic must not emit a reusable Shell/kernel fixture');
if (handoff) assert(draw && !noAlpha && readdirSync(handoff).length===0,
  'Alpha fixture handoff requires --alpha-draw and an existing empty directory');
const here=import.meta.dirname;
const assets=join(resolve(build),'assets');
const work=mkdtempSync(join(tmpdir(),'execute-imagelist-raster-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const read=name=>readFileSync(join(assets,name));
const scripts=['process-services.js','pe.js','api-set-schema.js','run.js'];
const file=(name,content)=>writeFileSync(join(work,name),content);
const get=name=>readFileSync(join(work,name));
const cc=(source,name,...flags)=>run('cc','-target','x86_64-windows-gnu','-O2',
  '-ffreestanding','-fno-builtin','-Werror',...flags,'-c',source,'-o',name+'.obj');
const link=(...args)=>run('lld-link','/machine:x64','/nodefaultlib',...args);
function importLibrary(name,symbols) {
  file(name+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+symbols.join('\n')+'\n');
  run('dlltool','-m','i386:x86-64','-d',name+'.def','-l',name+'.lib');
}

function verify(launch,core,image,libraries,noBitBlt,noAlpha,pair,draw) {
  let code,next=1;
  const handles=new Map();
  function request(q) {
    if (q.op==='libraryOpen') {
      const name=q.name.toLowerCase();
      if (!Object.hasOwn(libraries,name)) return {status:2};
      const data=libraries[name],handle=next++;
      const path='C:\\ExecuteComctlFixture\\'+name;
      new Uint16Array(q.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
      handles.set(handle,data);
      return {status:0,values:[handle,data.length,path.length]};
    }
    if (q.op==='libraryRead') {
      const data=handles.get(q.handle);
      new Uint8Array(q.buffer).set(data.subarray(q.offset,q.offset+q.count));
      return {status:0,values:[q.count]};
    }
    if (q.op==='libraryClose') {
      handles.delete(q.handle);
      return {status:0,values:[]};
    }
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error('Unexpected fixture request '+q.op);
  }
  try { code=launch(core,image,()=>{},{request,wineGdiMemoryNamespace:1}); }
  catch (error) {
    if (noBitBlt && /kwemu event 1 at win32u[.]dll\+0xcc44\b/.test(error.message))
      return 'Old AMD64 runtime reached the genuine, unserved NtGdiBitBlt anchor';
    if (noAlpha && /kwemu event 1 at win32u[.]dll\+0xcae4\b/.test(error.message))
      return 'Old AMD64 runtime reached the genuine, unserved NtGdiAlphaBlend anchor';
    throw error;
  }
  if (noBitBlt || noAlpha || code!==42)
    throw Error('AMD64 COMCTL probe exit '+code+'; see '+(pair ? 'alpha-pair-probe.c' : 'raster-probe.c'));
  if (draw) return 'AMD64 COMCTL pair Draw: exact pinned alpha pixels, clipping, and owner lifetime passed';
  return pair ? 'AMD64 COMCTL pair: exact owned BGRA, atomic publication and lifetime passed' :
    'AMD64 COMCTL raster: owned BGRX indices, both orientations, clipping, and release passed';
}

let server,chrome;
try {
  const wasm=read('process.wasm');
  const module=new WebAssembly.Module(wasm);
  const libraries={};
  // Only fixture companions are synthetic. Unused imports trap; no bitmap
  // input, drawing, or return values are implemented by those companions.
  for (const [name,sha] of Object.entries({
    gdi32:'85499663dbfcd7d05c702f2836e75aff4143c81f794ea624370c47e5382726fa',
    ntdll:'77fa5fc22e1c7ffe353bd2919005f4ea51a55c6c91262b8a0ca5a7b12e4f0706',
    win32u:'c0285199d6e66e21e1a6aa429c0a2565864ed9e09a2d4bde8e9806532fb2d3d5',
  })) {
    const key=name+'.dll';
    libraries[key]=readFileSync(join(resolve(wine),name,'x86_64-windows',key));
    assert.equal(createHash('sha256').update(libraries[key]).digest('hex'),sha,key);
  }
  importLibrary('gdi32',['CreateCompatibleDC','DeleteDC','DeleteObject','CreateDIBSection',
    'GetObjectW','GetCurrentObject','SelectObject','BitBlt',...(draw ? ['GdiAlphaBlend'] : [])]);
  importLibrary('kernel32',['GetCurrentThreadId','GetProcessHeap','HeapAlloc','HeapFree']);
  importLibrary('ntdll',['LdrDisableThreadCalloutsForDll','RtlEnterCriticalSection','RtlLeaveCriticalSection']);
  const trapOnly={
    advapi32:'RegCloseKey RegEnumValueW RegOpenKeyA RegOpenKeyW RegQueryValueExW',
    kernel32:'ConvertDefaultLocale CreateFileA CreateFileMappingA CreateFileMappingW CreateFileW DelayLoadFailureHook '+
      'FindResourceW FreeLibrary GetACP GetCPInfo GetFileSize GetFileSizeEx GetLocaleInfoW GetModuleHandleW '+
      'GetOEMCP GetProcAddress GetProfileStringW GetStringTypeW GetSystemDirectoryW GetTickCount GetVersion GlobalLock GlobalUnlock '+
      'HeapReAlloc HeapSize IsBadStringPtrA IsBadStringPtrW IsDBCSLeadByte IsDBCSLeadByteEx IsValidLocale '+
      'LoadLibraryW LoadResource LockResource MapViewOfFile MulDiv MultiByteToWideChar RaiseException '+
      'ReadFile ResolveDelayLoadedAPI UnmapViewOfFile WideCharToMultiByte WriteFile',
    ucrtbase:'__acrt_iob_func __stdio_common_vsprintf __stdio_common_vswprintf _assert _strdup _wcsicmp _wcsnicmp bsearch calloc '+
      'floor free fwrite getenv iswdigit malloc memchr memcmp memcpy memmove memset qsort realloc strchr strcmp strcspn strlen '+
      'strnlen strrchr wcscat wcschr wcscpy wcslen',
    user32:'GetDpiForSystem',
  };
  for (const [name,list] of Object.entries(trapOnly)) {
    const resolver=handoff && name==='kernel32' ? ['GetModuleHandleW','GetProcAddress'] : [];
    // The full Shell IAT is eager even though the focused image-list
    // fixture never enters these unrelated Shell API implementations.
    // These additional handoff-only entries share the existing UD2
    // mechanism, and any actual execution is a test failure.
    const shellEager=shell71 && name==='kernel32' ?
      'CreateProcessW CreateThread GetCurrentProcessId GetEnvironmentVariableW GetLastError '+
      'GetModuleFileNameW GlobalFree GlobalSize LocalAlloc LocalFree SetLastError WaitForSingleObject' : '';
    // The composed PE also *declares* dependencies of its other genuine
    // leaves. This diagnostic executes only image-list draws. Trap any
    // unrelated entry that is missing from the isolated alpha harness.
    const composedEager=!composed?'':name==='kernel32' ?
      'GetCurrentProcessId HeapValidate LocalAlloc LocalFree' : name==='user32' ?
      'GetWindowThreadProcessId IsWindowUnicode GetWindowLongPtrW SetWindowLongPtrW GetPropW SetPropW RemovePropW CallWindowProcW' : '';
    const symbols=(list+' '+shellEager+' '+composedEager).split(' ').filter(name=>name && !resolver.includes(name));
    const exports=symbols.map((name,i)=>name+'=unused_'+i);
    let c=symbols.map((_,i)=>
      String.raw`void unused_${i}(void) { __asm__ volatile("ud2\n.long ${i}"); }`).join('\n');
    if (name==='kernel32') {
      const pass=['GetCurrentThreadId','GetProcessHeap','CloseHandle',...resolver];
      exports.push('DisableThreadLibraryCalls','EnterCriticalSection','LeaveCriticalSection',...pass,'HeapAlloc','HeapFree');
      c+='\n__asm__('+JSON.stringify(readWorkerKernelThunks(module,pass,{fontHeap:true}))+');';
      c+=`__declspec(dllimport) long __stdcall LdrDisableThreadCalloutsForDll(void *);
        __declspec(dllimport) long __stdcall RtlEnterCriticalSection(void *);
        __declspec(dllimport) long __stdcall RtlLeaveCriticalSection(void *);
        void __stdcall EnterCriticalSection(void *section) { RtlEnterCriticalSection(section); }
        void __stdcall LeaveCriticalSection(void *section) { RtlLeaveCriticalSection(section); }
        int __stdcall DisableThreadLibraryCalls(void *instance) {
          return LdrDisableThreadCalloutsForDll(instance)>=0;
        }`;
    }
    file(name+'-probe.def','LIBRARY '+name+'.dll\nEXPORTS\n'+exports.join('\n')+'\n');
    file(name+'-probe.c',c);
    cc(name+'-probe.c',name+'-probe');
    link('/dll','/noentry','/def:'+name+'-probe.def','/out:'+name+'.dll',
      '/implib:'+name+'-unused.lib',name+'-probe.obj','ntdll.lib');
    libraries[name+'.dll']=get(name+'.dll');
  }

  const rasterExports=['ImageList_Add','ImageList_Draw'];
  if (pair) rasterExports.push('ExecuteBeginOwnedImageListPair','ExecuteAppendOwnedImageListPixels',
    'ExecuteCommitOwnedImageListPair','ExecuteBorrowOwnedImageListPair','ExecuteRetireOwnedImageListPair',
    'ExecuteTestReadOwnedImagePixel');
  const drawFlags=draw ? ['-DCOMCTL_ALPHA_DRAW'] : [];
  if (composed) {
    const {capsuleCoverage}=await import('../comctl32-capsule/coverage.mjs');
    libraries['comctl32.dll']=readFileSync(resolve(supplied));
    const report=capsuleCoverage(libraries['comctl32.dll']);
    console.log('Explicit composed alpha-only guest PE: '+report.sha256+
      ' (other COMCTL leaves are not invoked by this probe)');
    const base=readFileSync(join(here,'imagelist.def'),'utf8').trim().split(/\r?\n/).slice(2).map(s=>s.trim());
    importLibrary('comctl32',[...base,...rasterExports]);
  } else {
    file('comctl32.def',readFileSync(join(here,'imagelist.def'),'utf8')+rasterExports.join('\n')+'\n');
    cc(join(here,'imagelist.c'),'imagelist','-DCOMCTL_RASTER',...(pair ? ['-DCOMCTL_ALPHA_PAIR'] : []),...drawFlags);
    link('/dll','/noentry','/def:comctl32.def','/out:comctl32.dll','/implib:comctl32.lib',
      'imagelist.obj','gdi32.lib','kernel32.lib','ntdll.lib');
    libraries['comctl32.dll']=get('comctl32.dll');
  }
  cc(join(here,pair ? 'alpha-pair-probe.c' : 'raster-probe.c'),'probe',...drawFlags);
  link('/entry:start','/subsystem:console','/fixed','/out:probe.exe',
    'probe.obj','comctl32.lib','gdi32.lib');
  const image=get('probe.exe');
  const execute=runInThisContext(scripts.map(name=>read(name).toString('utf8')).join('\n')+'\nrunExecutable');
  console.log('Node/Wasm:',verify(execute,module,image,libraries,noBitBlt,noAlpha,pair,draw));

  if (process.env.CHROME) {
    const files=Object.keys(libraries);
    const html=`<!DOCTYPE html><output id="result">running</output>
      ${scripts.map(name=>'<script src="/'+name+'"></script>').join('')}
      <script type="module">
      const output=document.getElementById("result");
      try {
        const get=async name=>new Uint8Array(await (await fetch("/"+name)).arrayBuffer());
        const libraries=Object.fromEntries(await Promise.all(${JSON.stringify(files)}
          .map(async name=>[name,await get(name)])));
        const core=await WebAssembly.compileStreaming(fetch("/process.wasm"));
        output.textContent="PASS "+(${verify})(runExecutable,core,await get("probe.exe"),libraries,${noBitBlt},${noAlpha},${pair},${draw});
      } catch (error) { output.textContent="FAIL "+String(error); }
      </script>`;
    const content=new Map([['/',[html,'text/html']],['/probe.exe',[image,'application/octet-stream']],
      ['/process.wasm',[wasm,'application/wasm']],...scripts.map(name=>['/'+name,[read(name),'text/javascript']]),
      ...Object.entries(libraries).map(([name,data])=>['/'+name,[data,'application/octet-stream']])]);
    server=createServer((rq,rs)=>{
      const value=content.get(rq.url);
      if (!value) {rs.writeHead(404).end();return;}
      rs.writeHead(200,{'Content-Type':value[1],'Cross-Origin-Opener-Policy':'same-origin',
        'Cross-Origin-Embedder-Policy':'require-corp'}).end(value[0]);
    }).listen(0,'127.0.0.1');
    await once(server,'listening');
    chrome=spawn(process.env.CHROME,['--headless','--no-sandbox','--disable-dev-shm-usage','--disable-gpu',
      '--dump-dom','--virtual-time-budget=30000','--user-data-dir='+join(work,'chrome'),
      'http://127.0.0.1:'+server.address().port+'/'],{stdio:['ignore','pipe','ignore']});
    let htmlResult='';
    for await (const chunk of chrome.stdout) htmlResult+=chunk;
    assert.match(htmlResult,/<output id="result">PASS [^<]+<\/output>/,htmlResult);
    console.log('Chromium:',htmlResult.match(/<output[^>]+>PASS ([^<]+)/)[1]);
  }
  if (handoff) {
    const sha=data=>createHash('sha256').update(data).digest('hex');
    const files=Object.entries(libraries);
    for (const [name,bytes] of files) writeFileSync(join(handoff,name),bytes,{flag:'wx'});
    writeFileSync(join(handoff,'manifest.json'),JSON.stringify({wasm:sha(wasm),
      libraries:Object.fromEntries(files.map(([name,bytes])=>[name,sha(bytes)]))},null,2)+'\n',{flag:'wx'});
  }
} finally {
  chrome?.kill();
  server?.close();
  rmSync(work,{recursive:true,force:true});
}
