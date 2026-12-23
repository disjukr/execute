// Run with node lib/tests/check.mjs <runtime build directory>.
import assert from 'node:assert/strict';
import './file-operations.mjs';
import './network-adapters.mjs';
import './loopback.mjs';
import './launch-locale.mjs';
import './pe-resources.mjs';
import { launchLocale } from '../browser/locale.ts';
import './api-set-routing.mjs';
import './d3d9-broker.mjs';
import './pcm-queue.mjs';
import './spirv.mjs';
import './video-codecs.mjs';
import './composition-timing.mjs';
import './click-focus.mjs';
import './openal.mjs';
import { checkSharedJit } from './shared-jit.mjs';
import { checkServerWorker } from './server-worker.mjs';
import { checkJobObjects } from './job-objects.mjs';
import { checkProcessTimes } from './process-times.mjs';
import { checkGuestSections } from './guest-sections.mjs';
import { checkFrameClock } from './frame-clock.mjs';
import { checkDrawPreflight } from './d3d9-preflight.mjs';
import { checkDxt } from './d3d9-dxt.mjs';
import { checkGuestMemory } from './guest-memory.mjs';
import { checkBuiltinLeaves, checkPrecompiledCrt, checkPulmuPacks } from './builtin-leaves.mjs';
import {checkDwriteMetadata} from './dwrite-metadata.mjs';
import './registry.mjs';
import './user32-case-data.mjs';
import { recentDocumentList } from '../browser/recent-documents.ts';
import { prepareLaunch } from '../browser/launch-spec.ts';
import { checkDelayImports } from './delay-import.mjs';
import { checkKernelBaseOrdinalMap } from './kernelbase-ordinal-map.mjs';
import { builtHeapCases } from './kernelbase-heap-allocation/cases.mjs';
import { checkWin32uDispatch } from './win32u-dispatch.mjs';
import { checkWin32uInput } from './win32u-input.mjs';
import { checkThreadInput } from './thread-input.mjs';
import { checkWindowStyle } from './window-style.mjs';
import { checkWindowIdentity } from './window-identity.mjs';
import { checkWindowProperties } from './window-properties.mjs';
import { checkWindowMonitor } from './window-monitor.mjs';
import { checkDialogControlText } from './dialog-control-text.mjs';
import { checkClipboardFormats } from './clipboard-formats.mjs';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { runInNewContext, runInThisContext } from 'node:vm';

const read = name => readFileSync(join(process.argv[2], name));
checkJobObjects(read);
checkProcessTimes(read);
checkGuestSections();
checkDxt(read);
await checkDrawPreflight(read);
await checkServerWorker(read);
checkFrameClock(read);
await checkSharedJit();
checkKernelBaseOrdinalMap(read);
const runtime = [read('assets/process-services.js'), read('assets/pe.js'), read('assets/api-set-schema.js'), read('assets/run.js'), 'runExecutable'].join('\n');
const run = runInThisContext(runtime);
const module = new WebAssembly.Module(read('assets/process.wasm'));
assert.equal(run(module,read('tests/media-foundation.exe'),()=>{},{
  libraries:Object.fromEntries(['kernelbase.dll','ucrtbase.dll','combase.dll','mfplat.dll','mf.dll'].map(name=>[name,read('assets/'+name)])),
}),42,'media-foundation');
await checkGuestMemory(module);
function renameImport(exe,from,to) {
  const copy=Buffer.from(exe);
  assert(copy.includes(from+'\0'));
  assert.equal(to.length,from.length);
  for (let i=copy.indexOf(from+'\0');i>=0;i=copy.indexOf(from+'\0',i+from.length)) copy.write(to,i);
  return copy;
}
{
  const imports=runInNewContext(read('assets/amd64-imports.js')+'\namd64Imports');
  const exe=read('tests/desktop-imports.exe');
  const libraries={'kernelbase.dll':read('assets/kernelbase.dll')};
  const check=(commandLine,file=exe)=>run(module,file,()=>{},{libraries,commandLine,getAMD64Imports:()=>imports});
  assert.equal(check('skip'),42);
  assert.throws(()=>check('vulkan'),/Missing export vkEnumerateInstanceVersion in vulkan-1\.dll, imported by/);
  assert.throws(()=>check('wic'),/Missing export WICConvertBitmapSource in windowscodecs\.dll, imported by/i);
  assert.throws(()=>check('ordinal'),/Missing export #11 in dsound\.dll, imported by/);
  assert.throws(()=>check('kernel'),/Missing export FatalAppExitA in kernel32\.dll/);
  assert.throws(()=>run(module,exe,()=>{},{libraries}),/Missing dependency (vulkan-1|dsound|windowscodecs)\.dll/);
  assert.throws(()=>check('skip',renameImport(exe,'vulkan-1.dll','not-real.dll')),/Missing dependency not-real\.dll/);
  assert.throws(()=>check('skip',renameImport(exe,'FatalAppExitA','FalseAppExitX')),/Missing export FalseAppExitX/);
  const launcher=read('tests/desktop-backend.exe'), backend=read('tests/desktop-backend.dll');
  const nested=(commandLine,dll=backend)=>run(module,launcher,()=>{},{
    libraries:{...libraries,'desktop-backend.dll':dll},commandLine,getAMD64Imports:()=>imports,
  });
  assert.equal(nested('skip'),42);
  assert.throws(()=>nested('wic'),/Missing export WICConvertBitmapSource in windowscodecs\.dll.*imported by .*desktop-backend\.dll/i);
  assert.throws(()=>nested('skip',renameImport(backend,'WICConvertBitmapSource','WICUnknownBitmapSource')),/Missing export WICUnknownBitmapSource/);
  assert.throws(()=>nested('kernel'),/Missing export FatalAppExitA in kernel32\.dll.*imported by .*desktop-backend\.dll/i);
  assert.throws(()=>nested('ordinal'),/Missing export #11 in dsound\.dll, imported by .*desktop-backend\.dll/i);
  assert.throws(()=>nested('skip',renameImport(backend,'vulkan-1.dll','not-real.dll')),/Missing dependency not-real\.dll/);
  assert.throws(()=>nested('skip',renameImport(backend,'FatalAppExitA','FalseAppExitX')),/Missing export FalseAppExitX/);
  const plugin=read('tests/desktop-plugin.dll');
  const late=(commandLine,dll=plugin)=>run(module,exe,()=>{},{
    libraries:{...libraries,'desktop-plugin.dll':dll,'oleaut32.dll':read('assets/oleaut32.dll'),
      'combase.dll':read('assets/combase.dll'),'ucrtbase.dll':read('assets/ucrtbase.dll')},
    commandLine,getAMD64Imports:()=>imports,
  });
  assert.equal(late('d'),42);
  assert.throws(()=>late('a'),/Missing export _fgetchar in api-ms-win-crt-stdio-l1-1-0\.dll.*ucrtbase\.dll.*desktop-plugin\.dll/i);
  assert.equal(late('u',renameImport(plugin,'_fgetchar','_notfound')),40);
  assert.throws(()=>late('t'),/Missing export #161 in oleaut32\.dll.*imported by .*desktop-plugin\.dll/i);
  assert.throws(()=>late('D'),/Missing export FatalAppExitA in kernel32\.dll.*imported by .*desktop-plugin\.dll/i);
  assert.equal(late('u',renameImport(plugin,'FatalAppExitA','FalseAppExitX')),40);
}
{
  const libraries={'kernelbase.dll':read('assets/kernelbase.dll'),'dsound.dll':read('assets/dsound.dll')};
  const packets=[];
  const sleeper=new Int32Array(new SharedArrayBuffer(4));
  assert.equal(run(module,read('tests/amd64-dsound.exe'),()=>{},{
    libraries,audio:p=>packets.push(p),
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,2);
      assert.equal(q.handle,0xfffffffe);
      assert([24,80].includes(q.timeout));
      Atomics.wait(sleeper,0,0,q.timeout);
      return {status:258,values:[]};
    },
  }),42);
  const loop=packets.find(p=>p.op===4);
  assert.deepEqual([loop.rate,loop.channels,loop.bits,loop.position,loop.bytes.length],[8000,2,16,16,3200]);
  assert.deepEqual([...loop.bytes.subarray(0,4)],[0,128,0,16]);
  const patch=packets.find(p=>p.op===10);
  assert.deepEqual([patch.id,patch.offset,patch.size,patch.bytes.length],[loop.id,3196,3200,12]);
  assert.deepEqual([...patch.bytes.slice(0,8)],[120,86,52,18,33,67,101,135]);
  assert(packets.some(p=>p.op===1 && p.id===loop.id && p.rate===16000));
  assert(packets.some(p=>p.op===2 && p.id===loop.id));
  console.log('AMD64 DirectSound ordinal and named imports, split PCM locks, playback and stop passed');
}
{
  const libraries=Object.fromEntries(['kernelbase.dll','gdi32.dll','msimg32.dll']
    .map(name=>[name,read('assets/'+name)]));
  assert.equal(run(module,read('tests/gdi-images.exe'),()=>{},{libraries}),42);
  console.log('MSIMG32 forwarders and GDI32 render exact alpha, color-key, rectangle and triangle pixels');
}
{
  const libraries=Object.fromEntries(['kernelbase','user32','gdi32','combase','ole32','ucrtbase',
    'shcore','gdiplus','windowscodecs'].map(name=>[name+'.dll',read('assets/'+name+'.dll')]));
  assert.equal(run(module,read('tests/windowscodecs.exe'),()=>{},{libraries}),42);
  console.log('WIC memory streams, COM decoders, frame lifetime and pixel conversion passed');
}
{
  const libraries=Object.fromEntries(['kernelbase.dll','wininet.dll','ucrtbase.dll',
    'shlwapi.dll','version.dll','user32.dll','gdi32.dll','wintrust.dll']
    .map(name=>[name,read('assets/'+name)]));
  assert.equal(run(module,read('tests/amd64-wininet.exe'),()=>{},{libraries}),42);
  console.log('AMD64 WinINet preserves pointer-sized context and closes child handles');
}
{
  const libraries=Object.fromEntries(['kernelbase.dll','dbghelp.dll'].map(name=>[name,read('assets/'+name)]));
  assert.equal(run(module,read('tests/amd64-dbghelp.exe'),()=>{},{libraries}),42);
}
const wow64Libraries=Object.fromEntries(['wow64host.exe','i386-kernel32.dll','i386-ntdll.dll','kernelbase.dll','user32.dll','gdi32.dll','ucrtbase.dll']
  .map(name=>[name,read('assets/'+name)]));
for (const arch of ['x86','x64']) {
  assert.equal(run(module,read('tests/legacy-string-'+arch+'.exe'),()=>{},{
    systemDllPaths:true,
    getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
    libraries:wow64Libraries,
  }),42,'Legacy string copy, overlap and invalid pointers '+arch);
  assert.equal(run(module,read('tests/parameterized-iid-'+arch+'.exe'),()=>{},{
    systemDllPaths:true,
    getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
    libraries:{...wow64Libraries,'combase.dll':read('assets/combase.dll'),'i386-combase.dll':read('assets/i386-combase.dll')},
  }),42,'WinRT parameterized IID '+arch);
  assert.equal(run(module,read('tests/shell-task-allocator-'+arch+'.exe'),()=>{},{
    getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
    libraries:{...wow64Libraries,...Object.fromEntries(['shell32.dll','ole32.dll','combase.dll',
      'i386-shell32.dll','i386-combase.dll','i386-ole32.dll','i386-rpcrt4.dll','i386-advapi32.dll']
      .map(name=>[name,read('assets/'+name)]))},
  }),42,'Shell and COM task allocator '+arch);
  assert.equal(run(module,read('tests/shlwapi-strret-'+arch+'.exe'),()=>{},{
    getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
    libraries:{...wow64Libraries,...Object.fromEntries(['shlwapi.dll','version.dll','ole32.dll','combase.dll',
      'i386-shlwapi.dll','i386-combase.dll','i386-ole32.dll','i386-rpcrt4.dll','i386-advapi32.dll']
      .map(name=>[name,read('assets/'+name)]))},
  }),42,'Shell STRRET string conversion and ownership '+arch);
}
for (const arch of ['x86','x64']) {
  const exe=read('tests/pe-alignment-'+arch+'.exe');
  const nt=exe.readUInt32LE(60), opt=nt+24, table=opt+exe.readUInt16LE(nt+20);
  const start=image=>run(module,image,()=>{},{libraries:wow64Libraries});
  assert.equal(exe.readUInt32LE(opt+32),8192);
  assert.equal(start(exe),42);
  const malformed=(offset,value)=>{
    const copy=Buffer.from(exe);
    copy.writeUInt32LE(value,offset);
    assert.throws(()=>start(copy),arch==='x86' ? /Unsupported i386 PE layout/ : /Unsupported image layout/);
  };
  malformed(opt+32,0);
  malformed(opt+32,2048);
  malformed(opt+32,12288);
  malformed(opt+56,exe.readUInt32LE(opt+56)+4096);
  malformed(table+12,exe.readUInt32LE(table+12)+4096);
}
{
  const imports=runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports');
  const exe=read('tests/wow64-imports.exe');
  const check=(commandLine,file=exe)=>run(module,file,()=>{},{
    libraries:wow64Libraries,commandLine,getI386Imports:()=>imports,
  });
  assert.equal(check('skip'),42);
  const mapped=name=>run(module,exe,()=>{},{
    libraries:{...wow64Libraries,
      'i386-schema-default.dll':read('assets/i386-version.dll'),
      'i386-schema-importer.dll':read('assets/i386-shlwapi.dll')},
    imagePath:'C:\\apps\\'+name,apiSetSchema:read('tests/api-set-override.bin'),
    commandLine:'api',getI386Imports:()=>imports,
  });
  assert.equal(mapped('unlisted.exe'),42);
  assert.equal(mapped('api-set-override-eager.exe'),43);
  assert.throws(()=>check('device'),/Missing i386 export d3d9\.dll!Direct3DCreate9, imported by/);
  assert.throws(()=>check('ordinal'),/Missing i386 export oleaut32\.dll!#2, imported by/);
  const dormant=renameImport(exe,'GetLargePageMinimum','CreateVirtualBuffer');
  assert.equal(check('skip',dormant),42);
  assert.throws(()=>check('kernel',dormant),/Missing i386 export kernel32\.dll!CreateVirtualBuffer/);
  assert.throws(()=>check('kernel'),/Missing i386 export kernel32\.dll!GetLargePageMinimum, imported by/);
  assert.throws(()=>check('skip',renameImport(exe,'d3d9.dll','game.dll')),/Missing i386 dependency game\.dll, imported by .*\.exe/i);
  assert.throws(()=>check('skip',renameImport(exe,'Direct3DCreate9','Direct3DCreateX')),/Missing i386 export d3d9\.dll!Direct3DCreateX/);
}
for (const name of ['wow64-arithmetic','wow64-actctx','wow64-memory','wow64-memory-walk','wow64-memory-walk-wide',
                   'wow64-clocks','wow64-locale','wow64-sync']) {
  assert.equal(run(module,read('tests/'+name+'.exe'),()=>{},{libraries:wow64Libraries}),42,name);
}
{
  const debug=console.debug, lines=[];
  try {
    console.debug=(...fields)=>lines.push(fields);
    assert.equal(run(module,read('tests/wow64-exception.exe'),()=>{},{
      libraries:{...wow64Libraries,
        'i386-msvcrt.dll':read('assets/i386-msvcrt.dll')},
    }),42,'wow64-exception');
  } finally {
    console.debug=debug;
  }
  assert.deepEqual(lines,[
    ['[Win32 debug]','00000261:00000008: trace -7 1122334455667788'],
    ['[Win32 debug]','00000007:00000001: '+'0'.repeat(1004)],
  ]);
}
assert.equal(run(module,read('tests/gdi-regions32.exe'),()=>{},{
  libraries:{...wow64Libraries,'i386-gdi32.dll':read('assets/i386-gdi32.dll')},
}),42,'gdi-regions32');
assert.equal(run(module,read('tests/wow64-trace.exe'),()=>{},{
  getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
  libraries:{...wow64Libraries,'i386-advapi32.dll':read('assets/i386-advapi32.dll'),
    'sechost.dll':read('assets/sechost.dll')},
  imagePath:'C:\\Apps\\trace.exe',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op==='fileAttributes') {
      assert.equal(q.path,'C:\\Apps\\trace.exe');
      return {status:0x80};
    }
    if (q.op==='fileOpen') {
      assert.equal(q.path,'C:\\Apps\\trace.exe');
      assert.equal(q.access,0x160000); // SYNCHRONIZE | READ_CONTROL | WRITE_DAC
      assert.equal(q.mode,3);
      assert.equal(q.allowDirectory,true);
      return {status:0,values:[0x40000001,0]};
    }
    if (q.op==='fileFlags' || q.op==='fileClose') {
      assert.equal(q.handle,0x40000001);
      return {status:0,values:[0]};
    }
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error('Unexpected WoW64 security request '+q.op);
  },
}),42,'wow64-trace');
{
  const values=new Map();
  assert.equal(run(module,read('tests/wow64-registry.exe'),()=>{},{
    getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
    libraries:{...wow64Libraries,'i386-advapi32.dll':read('assets/i386-advapi32.dll'),
      'i386-iphlpapi.dll':read('assets/i386-iphlpapi.dll'),'i386-msvcrt.dll':read('assets/i386-msvcrt.dll'),
      'sechost.dll':read('assets/sechost.dll')},
    registryProvider:true,
    request(q) {
      switch (q.op) {
      case 'registryOpen':
        if (q.handle===0x80000002) {
          if (q.path.toLowerCase()==='system\\currentcontrolset\\services\\tcpip\\parameters') return {status:0,values:[42]};
          if (q.path.toLowerCase()==='system\\currentcontrolset\\services\\netbt\\parameters') return {status:0,values:[43]};
          return {status:2};
        }
        assert.equal(q.access&0x300,0x200);
        if (q.handle===0x80000001) {
          assert.equal(q.path,'Software\\Fixture');
          return {status:0,values:[40]};
        }
        assert.equal(q.handle,40);
        assert.equal(q.path,'Child');
        return {status:0,values:[41,2]};
      case 'registryEnumKey': {
        assert.equal(q.handle,40);
        assert.equal(q.infoClass,1);
        if (q.index) return {status:259};
        const node=new DataView(q.buffer);
        node.setUint32(12,34,true);
        node.setUint32(20,10,true);
        for (let i=0;i<5;i++) node.setUint16(24+2*i,'Child'.charCodeAt(i),true);
        return {status:0,values:[34]};
      }
      case 'registryWrite':
        assert.equal(q.type,1);
        assert.equal(q.name,'');
        values.set(q.handle,Uint8Array.from(q.bytes));
        return {status:0};
      case 'registryQuery': {
        if (q.handle===42 || q.handle===43) {
          const bytes=q.handle===43 && q.name==='ScopeID' ? Buffer.from('fixture\0','utf16le') :
            q.handle===42 && q.name==='NameServer' ? Buffer.from('192.0.2.5, ::1 198.51.100.1\0','utf16le') :
            q.handle===42 && q.name==='IPEnableRouter' ? Uint8Array.of(1,0,0,0) : null;
          if (!bytes) return {status:2};
          if (q.buffer) new Uint8Array(q.buffer).set(bytes.subarray(0,q.capacity));
          return {status:0,values:[q.name==='IPEnableRouter'?4:1,bytes.length]};
        }
        assert.equal(q.name,'');
        const bytes=values.get(q.handle);
        if (!bytes) return {status:2};
        if (q.buffer) new Uint8Array(q.buffer).set(bytes.subarray(0,q.capacity));
        return {status:0,values:[1,bytes.length]};
      }
      case 'registryClose': return {status:0};
      case 'libraryOpen': return {status:2};
      case 7: return {status:0,values:[q.timeout]};
      default: throw Error('Unexpected PE32 registry fixture request '+q.op);
      }
    },
  }),42,'wow64-registry');
  assert.deepEqual([...values.keys()],[40,41]);
}
assert.equal(run(module,read('tests/wow64-psapi.exe'),()=>{},{
  libraries:{...wow64Libraries,'i386-psapi.dll':read('assets/i386-psapi.dll')},
}),42,'wow64-psapi');
assert.equal(run(module,read('tests/wow64-workstation.exe'),()=>{},{
  libraries:{...wow64Libraries,...Object.fromEntries(['i386-wkscli.dll','i386-netutils.dll','i386-msvcrt.dll']
    .map(name=>[name,read('assets/'+name)]))},
}),42,'wow64-workstation');
assert.equal(run(module,read('tests/wow64-crypto.exe'),()=>{},{
  libraries:{...wow64Libraries,...Object.fromEntries(['i386-advapi32.dll','i386-cryptsp.dll','i386-bcrypt.dll','i386-crypt32.dll',
      'i386-msvcrt.dll','cryptsp.dll','bcrypt.dll']
    .map(name=>[name,read('assets/'+name)]))},
}),42,'wow64-crypto');
assert.equal(run(module,read('tests/wow64-mfplat.exe'),()=>{},{
  libraries:{...wow64Libraries,'i386-mfplat.dll':read('assets/i386-mfplat.dll')},
}),42,'wow64-mfplat');
assert.equal(run(module,read('tests/embedded-object.exe'),()=>{},{
  libraries:Object.fromEntries(['kernelbase.dll','ole32.dll','combase.dll'].map(name=>[name,read('assets/'+name)])),
}),42,'embedded-object');
for (const name of ['wow64-com','wow64-automation','wow64-embedded-object']) {
  assert.equal(run(module,read('tests/'+name+'.exe'),()=>{},{
    libraries:{...wow64Libraries,...Object.fromEntries(['i386-ole32.dll','i386-combase.dll','i386-oleaut32.dll','i386-rpcrt4.dll',
      'i386-advapi32.dll','combase.dll','rpcrt4.dll'].map(name=>[name,read('assets/'+name)]))},
  }),42,name);
}
{
  const classes="Software\\Microsoft\\WindowsRuntime\\ActivatableClassId";
  const keys=new Map();
  let next=0x9040,queries=0;
  assert.equal(run(module,read("tests/wow64-winrt.exe"),()=>{},{
    libraries:{...wow64Libraries,...Object.fromEntries(["i386-ole32.dll","i386-ntdll.dll","i386-combase.dll",
      "i386-advapi32.dll","i386-rpcrt4.dll","combase.dll","rpcrt4.dll"].map(name=>[name,read("assets/"+name)])),
      "i386-winrt-probe.dll":read("tests/winrt-probe.dll")},
    registryProvider:true,
    request(q) {
      switch (q.op) {
        case "libraryOpen": return {status:2};
        case 7: return {status:0,values:[q.timeout]};
        case "registryOpen": {
          const prefix=keys.get(q.handle);
          const path=prefix ? prefix+"\\"+q.path : q.path;
          if (path!==classes && path!==classes+"\\Execute.Test.InProcess") return {status:2};
          if (!prefix) {
            assert.equal(q.handle,0x80000002);
            assert.equal(q.access&0x300,0x200,"PE32 activation uses the 32-bit registry");
          }
          keys.set(++next,path);
          return {status:0,values:[next]};
        }
        case "registryQuery": {
          if (keys.get(q.handle)!==classes+"\\Execute.Test.InProcess" || q.name!=="DllPath") return {status:2};
          queries++;
          const bytes=Buffer.from("C:\\Windows\\SysWOW64\\winrt-probe.dll\0","utf16le");
          if (q.buffer) new Uint8Array(q.buffer).set(bytes);
          return {status:0,values:[1,bytes.length]};
        }
        case "registryClose":
          assert.ok(keys.delete(q.handle));
          return {status:0};
        default: throw Error("Unexpected WinRT request "+q.op);
      }
    },
  }),42,"wow64-winrt");
  assert.ok(queries);
  assert.equal(keys.size,0);
}
for (const name of ['wow64-mime','wow64-urlmon-security']) {
  assert.equal(run(module,read('tests/'+name+'.exe'),()=>{},{
    libraries:{...wow64Libraries,...Object.fromEntries(['i386-urlmon.dll','i386-ole32.dll','i386-advapi32.dll',
      'i386-rpcrt4.dll','i386-msvcrt.dll','i386-oleaut32.dll','i386-shlwapi.dll',
      'shlwapi.dll','version.dll','combase.dll','rpcrt4.dll'].map(name=>[name,read('assets/'+name)]))},
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      if (q.driveType) {
        assert.match(q.path,/^[CDG]:\\$/);
        return {status:q.path[0]==="C" ? 3 : q.path[0]==="D" ? 4 : 0};
      }
      assert.equal(q.securityZone,true);
      const zones={'C:\\Program Files\\Test.dll':0,'C:\\Download.dll':3,'C:\\Bogus':99};
      return {status:zones[q.path] ?? 0x80070005};
    },
  }),42,name);
}
assert.equal(run(module,read('tests/wow64-startup.exe'),()=>{},{
  getI386Imports:()=>runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports'),
  libraries:{...wow64Libraries,...Object.fromEntries(['i386-shell32.dll','i386-winmm.dll','i386-user32.dll','i386-gdi32.dll',
    'i386-shfolder.dll','shell32.dll','i386-kernelbase.dll','i386-advapi32.dll']
    .map(name=>[name,read('assets/'+name)]))},
}),42,'wow64-startup');
assert.equal(run(module,read('tests/wow64-crt.exe'),()=>{},{
  libraries:{...wow64Libraries,...Object.fromEntries(['i386-msvcrt.dll']
    .map(name=>[name,read('assets/'+name)]))},
}),42,'wow64-crt');
{
  const imports=runInNewContext(read('assets/wow64-imports.js')+'\nwow64Imports');
  const load=dynamic=>run(module,read('tests/wow64-module.exe'),()=>{},{
    libraries:{...wow64Libraries,'i386-wow-wrong.dll':wow64Libraries['kernelbase.dll'],
      'i386-wow-static.dll':read('tests/wow-static.dll'),'i386-wow-reject.dll':read('tests/wow-reject.dll'),
      'i386-wow-dynamic.dll':dynamic},
    getI386Imports:()=>imports,
  });
  const dynamic=read('tests/wow-dynamic.dll');
  assert.equal(load(dynamic),42,'wow64-module');
  const tls=dynamic.readUInt32LE(60)+24+96+9*8;
  assert.equal(dynamic.readUInt32LE(tls+4),24);
  const malformed=Buffer.from(dynamic);
  malformed.writeUInt32LE(20,tls+4);
  assert.equal(load(malformed),15,'Reject a truncated TLS directory before initializing the DLL');
  assert.equal(load(renameImport(dynamic,'GetLargePageMinimum','GetLargePageMissing')),15);
  assert.equal(load(renameImport(dynamic,'MiniDumpReadDumpStream','MiniDumpReadDumpStreaX')),15);
  assert.equal(load(renameImport(dynamic,'dbghelp.dll','private.dll')),15);
}
assert.equal(run(module,read('tests/text-services.exe'),()=>{},{
  libraries:Object.fromEntries(['msctf.dll','user32.dll','gdi32.dll','kernelbase.dll','ucrtbase.dll','oleaut32.dll','ole32.dll','combase.dll','rpcrt4.dll']
    .map(name=>[name,read('assets/'+name)])),
}),42);
assert.equal(run(module,read('tests/guest-hotpaths.exe'),()=>{},{
  libraries:{'kernelbase.dll':read('assets/kernelbase.dll'),'ucrtbase.dll':read('assets/ucrtbase.dll')},
}),42);
const expectedImports = [['browser','audioBuffer'], ['browser','namedPipe'], ['browser','fileOpen'], ['browser','fileInformation'], ['browser','fileRead'], ['browser','fileReadSection'], ['browser','knownDllImage'], ['browser','fileMapping'], ['browser','fileWrite'], ['browser','fileClose'], ['browser','ticks'], ['browser','performanceCounter'], ['browser','cpuEntropy'], ['browser','sectionAccess'], ['browser','beginMapping'], ['browser', 'consoleWrite'], ['browser', 'callbackFault'], ['browser', 'compositionCommit'], ['browser', 'nativeReadFile'], ['browser', 'nativeSyncObject'], ['browser', 'nativeJob'], ['browser', 'nativeIoCompletion'], ['browser', 'userApc'], ['browser', 'nativeWaitMultiple'], ['browser', 'nativeAlpcPort'], ['browser', 'nativeAlpcExchange'], ['browser', 'dllAttachFailed'], ['browser', 'loadLocaleNls'], ['browser', 'loadCodePageNls'], ['browser', 'openNativeRegistryKey'], ['browser', 'readNativeRegistryValue'], ['browser', 'writeNativeRegistryValue'], ['browser', 'registryWrite'], ['browser', 'closeNativeRegistryKey'], ['browser','endMapping'], ['browser', 'endProcess'], ['browser','endThread'], ['browser', 'fault'], ['browser','forgetMappedImage'], ['browser','futexWait'], ['browser','futexWake'], ['browser','guiRequest'], ['browser','windowUserData'], ['browser', 'mapLibrary'], ['browser', 'knownSystemImport'], ['browser','wow64Module'], ['browser','wow64ModulePath'], ['browser','memory'], ['browser','pollMapping'], ['browser', 'processRequest'], ['browser','observePulmu'], ['browser','profilePulmu'], ['browser','pulmuClock'], ['browser','publishSharedJit'], ['browser','requestSharedJit'], ['browser', 'readImage'], ['browser','registryOpen'], ['browser','registryQuery'], ['browser','registryClose'], ['browser','registryExtended'], ['browser','registerClass'], ['browser','registerThread'], ['browser','retirePulmu'], ['browser','retireSharedJit'], ['browser','surfaceOpen'], ['browser','surfacePresent'], ['browser','systemTime'], ['browser','yieldCpu']];
const compilers=WebAssembly.Module.customSections(module,'execute.pulmu');
const standalone=compilers.length>0;
if (standalone) {
  assert.equal(compilers.length,1);
  const legacy=new Set(['requestSharedJit','retireSharedJit','publishSharedJit','retirePulmu','observePulmu','profilePulmu','cpuEntropy']);
  for (let i=expectedImports.length-1;i>=0;--i)
    if (legacy.has(expectedImports[i][1])) expectedImports.splice(i,1);
  expectedImports.push(['browser','pulmuRun'],['browser','fillImage'],['browser','pinImage'],['browser','captureImage']);
}
assert.deepEqual(WebAssembly.Module.imports(module).map(i => [i.module, i.name]).sort(),expectedImports.sort());
assert.deepEqual(WebAssembly.Module.imports(new WebAssembly.Module(standalone ? compilers[0] : read('assets/pulmu.wasm'))), []);
assert.equal(run(module, read('tests/pulmu.exe'), () => {}), 42);
assert.equal(run(module, read('tests/pulmu-leaf.exe'), () => {}), 42);
assert.equal(run(module, read('tests/pulmu-accessors.exe'), () => {}), 42);
if (standalone) {
  assert.equal(run(module,read('tests/pulmu-heap.exe'),()=>{}),42);
} else {
  await checkBuiltinLeaves(run,module,read('tests/pulmu-heap.exe'));
  checkPrecompiledCrt(read);
  await checkPulmuPacks(read);
}
assert.equal(run(module, read('tests/main-stack.exe'), () => {}), 42);
{
  const sparse=Buffer.from(read('tests/main-stack.exe'));
  sparse.writeBigUInt64LE(32n<<30n,sparse.readUInt32LE(60)+24+72);
  assert.equal(run(module,sparse,()=>{}),42);
  const large=read('tests/main-stack-large.exe');
  assert.equal(run(module,large,()=>{}),42);
  const opt=large.readUInt32LE(60)+24;
  const adjusted=Buffer.from(large);
  adjusted.writeBigUInt64LE(0x7fffffn,opt+72); // Round reserve to the next allocation granularity.
  assert.equal(run(module,adjusted,()=>{}),42);
  adjusted.writeBigUInt64LE(0x100000n,opt+72);
  adjusted.writeBigUInt64LE(0x700001n,opt+80); // A larger commit rounds up to a full MiB.
  assert.equal(run(module,adjusted,()=>{}),42);
  adjusted.writeBigUInt64LE(0xffffffffffffffffn,opt+72);
  assert.throws(()=>run(module,adjusted,()=>{}),error=>error.ntstatus===0xc0000017);
}
assert.throws(() => run(module, read('tests/main-stack-guard.exe'), () => {}),
  /Guest access violation.*access 2/);
assert.throws(() => run(module, read('tests/main-stack-overflow.exe'), () => {}),
  error=>error.ntstatus===0xc00000fd);
console.log('AMD64 startup stack: sparse PE reservations, commit, guard growth and exhaustion passed');
assert.equal(run(module, read('tests/x87-main-startup.exe'), () => {}), 42);
console.log('AMD64 initial thread starts with an empty x87 stack before the first FLD1');
assert.equal(run(module, read('tests/shared-user-data.exe'), () => {}), 42);
assert.throws(() => run(module, read('tests/shared-user-data-write.exe'), () => {}),
  /Guest access violation at 0x7ffe0382 \(access 2\)/);
console.log('Windows shared user data publishes live system and interrupt times and remains read-only');
assert.equal(run(module, read('tests/user-pfn.exe'), () => {}), 42);
console.log('Wine NTDLL USER callbacks preserve the guest AMD64 ABI');
assert.equal(run(module, read('tests/process-environment.exe'), () => {}, {
  libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
}), 42);
for (const registryQueryPath of [false,true]) {
  const keys=new Map();
  let serial=0, overrides=0;
  assert.equal(run(module, read('tests/process-environment.exe'), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
    commandLine:'!profile',
    profileEnvironment:true, registryProvider:true, registryQueryPath,
    request(q) {
      switch (q.op) {
        case 'libraryOpen': return {status:2};
        case 7: return {status:0,values:[q.timeout]};
        case 'registryOpen': {
          const handle=++serial;
          keys.set(handle,q);
          return {status:0,values:[handle]};
        }
        case 'registryClose':
          assert.ok(keys.delete(q.handle));
          return {status:0};
        case 'registryQuery': {
          const {handle,path}=q.path!==undefined ? q : keys.get(q.handle);
          if (path==='Control Panel\\International') {
            assert.equal(handle,0x80000001);
            assert.equal(q.name,'sDecimal');
            const value=[':\0',',\0','|','|'][overrides++];
            const bytes=Buffer.from(value,'utf16le');
            new Uint8Array(q.buffer).set(bytes);
            return {status:0,values:[1,bytes.length]};
          }
          assert.equal(q.path!==undefined,registryQueryPath);
          const machine=handle===0x80000002 && path==='System\\CurrentControlSet\\Control\\Session Manager\\Environment';
          let value;
          if (path==='Volatile Environment' && q.name==='USERPROFILE') value='D:\\Guest';
          if (machine && q.name==='Path') value='%WinDir%\\System32;'+'D:\\tools;'.repeat(300);
          if (path==='Environment' && q.name==='Path') value='%USERPROFILE%\\bin';
          if (machine && q.name==='PATHEXT') value='.EXE;.CMD';
          if (!value) return {status:2};
          const bytes=Buffer.from(value+'\0','utf16le');
          new Uint8Array(q.buffer).set(bytes);
          return {status:0,values:[2,bytes.length]};
        }
        default: throw Error('Unexpected profile operation '+q.op);
      }
    },
  }),42);
  assert.equal(keys.size,0);
  assert.equal(overrides,registryQueryPath ? 4 : 3);
  if (registryQueryPath) assert.equal(serial,1,'only unterminated data retries through Wine');
}
console.log('Wine KernelBase reads and expands the guest process environment');
for (const fixture of ['kernelbase-error-mode', 'api-set-error-mode']) {
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
}
console.log('KernelBase process error mode replaces the raw UINT and preserves guest LastError');
for (const fixture of ['kernelbase-heap-query', 'api-set-heap-query']) {
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
}
console.log('KernelBase HeapQueryInformation shares real guest heap data and Win32/NT error status');
for (const fixture of ['kernelbase-heap-walk', 'api-set-heap-walk']) {
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
}
console.log('KernelBase HeapWalk maps real guest regions, busy blocks and end-of-walk status');
for (const fixture of builtHeapCases(join(process.argv[2], 'tests'))) {
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
}
console.log('KernelBase allocation names share live guest heap state with Kernel32 and Wine NTDLL');
for (const fixture of ['kernelbase-module-lookup', 'api-set-module-lookup']) {
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    imagePath: 'C:\\ExecuteFixture\\module-lookup.exe',
    libraries: {
      'kernelbase.dll': read('assets/kernelbase.dll'),
      'module-lookup-target.dll': read('tests/module-lookup-target.dll'),
    },
  }), 42, fixture);
}
console.log('KernelBase module lookups resolve real guest filenames, ordinal and forwarded exports');
assert.equal(run(module, read('tests/comdlg32-common.exe'), () => {}, {
  libraries: {'comdlg32.dll': read('tests/comdlg32-common-fixture.dll')},
}), 42);
console.log('Guest common-dialog file titles and extended error round-trip passed');
for (const fixture of ['kernelbase-pathcch', 'api-set-pathcch'])
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
console.log('Wine KernelBase PathCch lexical rules and guest LocalFree work through direct and API-set imports');
for (const fixture of ['kernelbase-ordinal', 'api-set-ordinal'])
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
console.log('Wine KernelBase ordinal comparisons and searches use guest NTDLL casing for real AMD64 imports');
for (const fixture of ['kernelbase-ctype', 'api-set-ctype'])
  assert.equal(run(module, read(`tests/${fixture}.exe`), () => {}, {
    libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
  }), 42, fixture);
console.log('Wine KernelBase GetStringTypeW matches all 196,608 reference UTF-16 classifications');
for (const page of [932,936,949,950]) {
  const dll=page===932 ? 'kernelbase.dll' : 'kernelbase-'+page+'.dll';
  assert.equal(run(module, read('tests/kernelbase-codepage.exe'), () => {}, {
    commandLine:String(page),codePage:page,
    regionalSettings:await launchLocale(({932:"ja_JP",936:"zh_CN",949:"ko_KR",950:"zh_TW"})[page],
      undefined, new AbortController().signal),libraries:{'kernelbase.dll': read('assets/'+dll)},
  }),42,dll);
}
assert.equal(run(module, read('tests/kernelbase-codepage.exe'), () => {}, {
  commandLine:'949 mixed',codePage:949,regionalSettings:{system:0x412,user:0x411,ui:0x409},
  libraries:{'kernelbase.dll':read('assets/kernelbase-949.dll')},
}),42,'independent system, user and UI languages');
console.log('KernelBase ANSI and OEM conversions agree for all four guest locales');
{
  const opened=new Map();
  let last=0,entries=0;
  assert.equal(run(module,read('tests/kernelbase-codepage.exe'),()=>{},{
    libraries:{'kernelbase.dll':read('assets/kernelbase.dll')},
    registryProvider:true, commandLine:'!nls',
    request(q) {
      switch (q.op) {
      case 'libraryOpen': return {status:2};
      case 7: return {status:0,values:[q.timeout]};
      case 'registryOpen': {
        const path=q.path.toLowerCase();
        if (!/^system\\currentcontrolset\\control\\nls\\(language groups|codepage)$/.test(path))
          return {status:2};
        assert.equal(q.handle,0x80000002);
        opened.set(++last,path);
        return {status:0,values:[last]};
      }
      case 'registryQuery': {
        assert.ok(opened.get(q.handle).endsWith('language groups'));
        const value={a:'1',3:'0'}[q.name.toLowerCase()];
        if (value===undefined) return {status:2};
        new Uint16Array(q.buffer).set([value.charCodeAt(0),0]);
        return {status:0,values:[1,4]};
      }
      case 'registryEnumValue': {
        assert.ok(opened.get(q.handle).endsWith('codepage'));
        assert.equal(q.index,entries++);
        const name=['ACP','0','949','123','1252'][q.index];
        assert.ok(name,'the callback stopped enumeration');
        const bytes=Buffer.from(name,'utf16le'),offset=(20+bytes.length+3)&~3;
        new Uint32Array(q.buffer).set([0,name==='123' ? 4 : 1,offset,4,bytes.length]);
        new Uint8Array(q.buffer,20).set(bytes);
        new Uint16Array(q.buffer,offset).set([49,0]);
        return {status:0,values:[offset+4]};
      }
      case 'registryClose':
        assert.ok(opened.delete(q.handle));
        return {status:0};
      default: throw Error('Unexpected NLS operation '+q.op);
      }
    },
  }),42);
  assert.equal(entries,5);
  assert.equal(opened.size,0);
}
console.log('Language groups and code pages use the guest registry and honor callback cancellation');
assert.equal(run(module, read('tests/rtl-nls.exe'), () => {}), 42);
console.log('Wine NTDLL ANSI sizing and conversion execute in guest-addressed Wasm');
assert.equal(run(module, read('tests/rtl-codepages.exe'), () => {}), 42);
console.log('Wine NTDLL caller-supplied code pages preserve SBCS and DBCS bytes and output boundaries');
{
  const debug = console.debug, lines = [];
  try {
    console.debug = (...fields) => lines.push(fields);
    assert.equal(run(module, read('tests/ntdll-printf.exe'), () => {}), 42);
  } finally {
    console.debug = debug;
  }
  assert.deepEqual(lines,[
    ['[Win32 debug]','00000000:00000001: debug hello -7'],
    ['[Win32 debug]','00004501:80000000: [   sa]:1122334455667788:Z'],
    ['[Win32 debug]','00000009:10000004: direct 42'],
    ['[Win32 debug]','00000000:00000004: 100%: 42'],
    ['[Win32 debug]','00000000:00000001: '+'0'.repeat(1004)],
  ]);
}
console.log('Wine NTDLL formatting and debug output preserve Win64 variadic arguments and truncate output safely');
assert.equal(run(module, read('tests/rtl-error.exe'), () => {}), 42);
console.log('Wine NTDLL error functions share the guest TEB and preserve NTSTATUS semantics');
assert.equal(run(module, read('tests/rtl-bitmap.exe'), () => {}), 42);
assert.throws(() => run(module, read('tests/rtl-bitmap-readonly.exe'), () => {}),
  /Guest access violation.*access 2/);
console.log('Wine NTDLL bitmaps operate on guest memory and respect its page permissions');
assert.equal(run(module, read('tests/rtl-memory.exe'), () => {}), 42);
assert.throws(() => run(module, read('tests/rtl-memory-readonly.exe'), () => {}),
  /Guest access violation.*access 2/);
console.log('Wine NTDLL memory routines compare, fill and move guest buffers across page boundaries');
assert.equal(run(module, read('tests/rtl-decompress.exe'), () => {}), 42);
console.log('Wine NTDLL decompresses LZNT1 back-references and offset fragments through AMD64 exports');
assert.equal(run(module, read('tests/rtl-strings.exe'), () => {}), 42);
console.log('Wine NTDLL counted strings initialize, convert, allocate and free within guest memory');
assert.equal(run(module, read('tests/rtl-counted-strings.exe'), () => {}), 42);
console.log('Wine NTDLL counted-string edits, prefixes, hashes and searches respect the AMD64 call layout');
assert.equal(run(module, read('tests/rtl-guid.exe'), () => {}), 42);
console.log('Wine NTDLL GUID text round-trips across guest imports, formatter and heap');
assert.equal(run(module, read('tests/rtl-sid.exe'), () => {}), 42);
console.log('Wine NTDLL SID data functions share guest heap and validate readable SID headers');
assert.equal(run(module, read('tests/rtl-descriptor.exe'), () => {}), 42);
console.log('Wine NTDLL interprets absolute and self-relative guest security descriptor structures');
assert.equal(run(module, read('tests/rtl-ip.exe'), () => {}), 42);
console.log('Wine NTDLL parses IPv4 and IPv6 addresses through real guest A/W imports');
assert.equal(run(module, read('tests/rtl-ip-format.exe'), () => {}), 42);
console.log('Wine NTDLL formats IPv4 and IPv6 through real guest A/W imports with Windows buffer contracts');
assert.equal(run(module, read('tests/rtl-calendar.exe'), () => {}), 42);
console.log('Wine NTDLL FILETIME calendar, elapsed and epoch conversions run without host time services');
assert.equal(run(module, read('tests/rtl-case.exe'), () => {}), 42);
console.log('Wine NTDLL ordinal casing, comparison and hashing agree on non-ASCII guest text');
assert.equal(run(module, read('tests/rtl-normalize.exe'), () => {}), 42);
console.log('Wine NTDLL normalizes Unicode using its pinned canonical and compatibility tables');
assert.equal(run(module, read('tests/rtl-convert.exe'), () => {}), 42);
console.log('Wine NTDLL integer and UTF-8 conversions preserve widths, counted buffers and result status');
assert.equal(run(module, read('tests/activation-context.exe'), () => {}), 42);
console.log('Wine process and thread activation contexts query embedded manifests, settings, versioned window classes and COM classes');
const guestShell = read('assets/shell32.dll');
const guestShellPath = 'C:\\ExecuteWineGui\\shell32.dll';
for (const mode of ['chunked','bulk','shared','sections']) {
  let image=guestShell, execution;
  if (mode==='sections') {
    // Move every raw section past the header scratch area. The image
    // layout after loading and the nested imports must stay identical.
    const nt=guestShell.readUInt32LE(60), opt=nt+24;
    const headers=guestShell.readUInt32LE(opt+60), gap=512*1024;
    image=Buffer.alloc(guestShell.length+gap);
    guestShell.copy(image,0,0,headers);
    guestShell.copy(image,headers+gap,headers);
    const table=opt+guestShell.readUInt16LE(nt+20);
    for (let i=0;i<guestShell.readUInt16LE(nt+6);++i) {
      const p=table+40*i+20, off=image.readUInt32LE(p);
      if (off) image.writeUInt32LE(off+gap,p);
    }
    const Execution=runInNewContext(read('assets/threads.js')+'\nProcessExecution');
    execution=new Execution(1);
  }
  const bundled=new Uint8Array(new SharedArrayBuffer(guestShell.length));
  if (mode==='shared') bundled.set(guestShell);
  // A larger host-selected image must override a same-name bundle, arrive
  // in one read, and keep its bytes across nested dependency resolution.
  const size=mode==='bulk' ? guestShell.length+4*1024*1024 : image.length;
  let guestShellReads=0, closes=0, trayNotifications=0;
  assert.equal(run(module, read('tests/shell-argv.exe'), () => {}, {
    imagePath: 'C:\\Apps\\Shell Test.exe',
    libraries: {'shell32.dll':bundled,'kernelbase.dll': read('assets/kernelbase.dll')},
    execution,
    request(message,retainMapping) {
      switch (message.op) {
        case 'libraryOpen':
          assert.notEqual(message.name, 'display.dll', 'Shell32 must not probe System32 for the private browser bridge');
          if (message.name !== 'shell32.dll') return {status: 2};
          new Uint16Array(message.pathBuffer).set(Uint16Array.from(guestShellPath, c => c.charCodeAt(0)));
          assert.equal(message.bundled, 'shell32.dll');
          if (mode==='sections') {
            assert.equal(message.sections,true);
            new Uint8Array(message.inline).set(image.subarray(0,message.inline.byteLength));
            return {status:0,values:[1,size,guestShellPath.length,0xa0000]};
          }
          if (mode==='shared') return {status:0,values:[0,size,guestShellPath.length,0x40000]};
          return {status:0,values:[1,size,guestShellPath.length,mode==='bulk' ? 0x20000 : 0]};
        case 'libraryRead':
          assert.equal(message.handle, 1);
          ++guestShellReads;
          if (mode==='sections') {
            assert(retainMapping && execution.mappingDepth>0);
            assert(message.target.buffer instanceof SharedArrayBuffer);
            assert.equal(message.target.length,message.count);
            assert(message.offset>=512*1024);
            message.target.set(image.subarray(message.offset,message.offset+message.count));
            return {status:0,values:[message.count]};
          }
          if (mode==='bulk') {
            assert.equal(message.offset,0);
            assert.equal(message.buffer.byteLength,size);
            assert.equal(message.count,size);
          } else assert.ok(message.count<=65536);
          new Uint8Array(message.buffer).set(guestShell.subarray(message.offset, message.offset + message.count));
          return {status: 0, values: [message.count]};
        case 'libraryClose': ++closes; return {status: 0};
        case 'tray':
          ++trayNotifications;
          assert.deepEqual(message, {op: 'tray', action: 0, hwnd: 1, id: 42, flags: 5,
            callback: 0x8007, version: 0, handle: '0/0', tip: 'Execute ♫'});
          return {status: 0, values: [1]};
        case 7: return {status: 0, values: [message.timeout]};
        default: throw Error('Unexpected shell32 fixture request ' + message.op);
      }
    },
  }), 42);
  if (mode==='sections') assert(guestShellReads>0 && execution.mappingDepth===0);
  else assert.equal(guestShellReads,mode==='shared' ? 0 : mode==='bulk' ? 1 : Math.ceil(size/65536));
  assert.equal(closes,mode==='shared' ? 0 : 1);
  assert.equal(trayNotifications, 1);
}
console.log('Wine shell32 argv preserves quoting, guest executable paths and LocalFree ownership; tray still uses the browser bridge');
const shellFileInfo = read('tests/shell-fileinfo.exe');
const iconFixturePath = 'C:\\Tools\\테스트.ExE';
let shellFile, shellOffset, shellFileCloses = 0;
const shellFileRequests = [];
assert.equal(run(module, shellFileInfo, () => {}, {
  libraries: {'shell32.dll':guestShell,'kernelbase.dll':read('assets/kernelbase.dll')},
  request(q) {
    switch(q.op) {
      case 'libraryOpen': return {status:2};
      case 'fileOpen':
        assert.equal(shellFile, undefined);
        assert.equal(q.access, 0x80100080); // GENERIC_READ | SYNCHRONIZE | FILE_READ_ATTRIBUTES
        assert.equal(q.mode, 3);
        shellFileRequests.push(q.path);
        if (q.path === iconFixturePath) shellFile = shellFileInfo;
        else if (q.path.endsWith('not-pe.exe')) shellFile = new Uint8Array(64);
        else return {status:2, values:[]};
        shellOffset = 0;
        return {status:0, values:[0x40000001,shellFile.length]};
      case 'fileBeginRead': {
        assert.equal(q.handle, 0x40000001);
        const length = Math.min(q.count,shellFile.length-shellOffset);
        const start = shellOffset;
        shellOffset += length;
        return {status:0,values:[start,length]};
      }
      case 'fileRead':
        assert.equal(q.handle, 0x40000001);
        new Uint8Array(q.buffer).set(shellFile.subarray(q.offset,q.offset+q.count));
        return {status:0,values:[q.count]};
      case 'fileClose':
        assert.equal(q.handle, 0x40000001);
        shellFile = undefined;
        ++shellFileCloses;
        return {status:0};
      case 7: return {status:0,values:[q.timeout]};
      default: throw Error('Unexpected shell file information request '+q.op);
    }
  }
}),42);
assert.deepEqual(shellFileRequests,[iconFixturePath,'C:\\Tools\\missing.exe','C:\\Tools\\not-pe.exe']);
assert.equal(shellFileCloses,2);
console.log('Shell32 queries COM PIDLs and resolves actual guest PE icon locations');

const shellPidlLibraries = {'shell32.dll': guestShell, 'kernelbase.dll': read('assets/kernelbase.dll')};
assert.equal(run(module, read('tests/shell-pidls.exe'), () => {}, {
  libraries: shellPidlLibraries,
}), 42);
assert.equal(run(module, read('tests/shell-pidls-com.exe'), () => {}, {
  libraries: {...shellPidlLibraries, 'combase.dll': read('tests/shell-allocator.dll')},
}), 42);
console.log('Shell32 PIDL ordinals and names bind, preserve packed lists, and share the guest COM allocator');
assert.equal(run(module, read('tests/shell-drop.exe'), () => {}, {
  libraries: shellPidlLibraries,
}), 42);
console.log('Wine HDROP queries validate packed ANSI/UTF-16 file lists in real guest global memory');
const shellReveal = read('tests/shell-reveal.exe'), reveals = [];
assert.equal(run(module, shellReveal, () => {}, {
  libraries: shellPidlLibraries,
  commandLine: 'shell-reveal.exe 2',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(q.op,'shellReveal');
    reveals.push(q);
    return {status:0};
  },
}), 42);
assert.deepEqual(reveals, [
  {op:'shellReveal',folder:'C:\\Tools',items:['C:\\Tools\\first.txt','C:\\Tools\\second.txt'],edit:false},
  {op:'shellReveal',folder:'C:\\Tools',items:['C:\\Tools\\first.txt'],edit:true},
  {op:'shellReveal',folder:'C:\\Tools',items:['C:\\Tools\\first.txt'],edit:false},
]);
assert.equal(run(module, shellReveal, () => {}, {
  libraries: shellPidlLibraries,
  commandLine: 'shell-reveal.exe 0',
}), 42);
assert.equal(run(module, shellReveal, () => {}, {
  libraries: shellPidlLibraries,
  commandLine: 'shell-reveal.exe 1',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(q.op,'shellReveal');
    return {status:0x80004005};
  },
}), 42);
console.log('Shell32 reveals scoped files only after the workspace acknowledges them');
const recentRequests = [];
assert.equal(run(module, read('tests/shell-recent.exe'), () => {}, {
  libraries: shellPidlLibraries,
  commandLine: 'shell-recent.exe 1',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==='guestStat') {
      assert.equal(q.path,'C:\\Tools\\日本.txt');
      return {status:1};
    }
    assert.equal(q.op,'shellRecent');
    recentRequests.push(q);
    return {status: ['C:\\Tools\\missing.txt','C:\\Tools'].includes(q.path) ? 0x80004005 : 0};
  },
}), 42);
assert.deepEqual(recentRequests, [
  {op:'shellRecent',path:'C:\\Tools\\日本.txt'},
  {op:'shellRecent',path:'C:\\Tools\\ascii.txt'},
  {op:'shellRecent',path:'C:\\TOOLS\\ASCII.TXT'},
  {op:'shellRecent',path:'C:\\Tools\\missing.txt'},
  {op:'shellRecent',path:'C:\\Tools'},
  {op:'shellRecent',path:'C:\\Tools\\日本.txt'},
  {op:'shellRecent',path:'C:\\Tools\\日本.txt',appId:'Execute.Test.App'},
  {op:'shellRecent',path:'C:\\Tools\\日本.txt',appId:'EXECUTE.TEST.APP'},
  {op:'shellRecent',path:'C:\\Tools\\日本.txt'},
  {op:'shellRecent',path:null},
]);
assert.equal(run(module, read('tests/shell-recent.exe'), () => {}, {
  libraries: shellPidlLibraries,
  commandLine: 'shell-recent.exe 0',
}), 42);
let recentSnapshot;
const rememberDocument = recentDocumentList(list => { recentSnapshot = list; });
for (let i=0;i<40;++i) rememberDocument({path:'C:\\Documents\\'+i+'.txt'});
assert.equal(recentSnapshot.length,32);
assert.equal(recentSnapshot[0].path,'C:\\Documents\\39.txt');
assert.equal(recentSnapshot.at(-1).path,'C:\\Documents\\8.txt');
assert.ok(Object.isFrozen(recentSnapshot) && Object.isFrozen(recentSnapshot[0]));
rememberDocument(null);
assert.deepEqual(recentSnapshot,[]);
console.log('Guest Shell32 RecentDocs sends only typed document paths and a guest clear request');
const knownFolders = read('tests/shell-known-folders.exe');
const environmentKey = 'Volatile Environment';
const userFoldersKey = 'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders';
{
  const image=read('tests/shell-known-folder-item.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-known-folder-item.exe 0',
  }),42);
  const stats=[],keys=new Set();
  let next=0,personal=0;
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-known-folder-item.exe 1',registryProvider:true,
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='registryOpen') {
        assert.deepEqual(q,{op:'registryOpen',handle:0x80000001,access:1,path:userFoldersKey});
        const handle=++next;
        keys.add(handle);
        return {status:0,values:[handle]};
      }
      if (q.op==='registryClose') {
        assert.ok(keys.delete(q.handle));
        return {status:0};
      }
      if (q.op==='registryQuery') {
        assert.ok(keys.has(q.handle));
        assert.equal(q.name,'Personal');
        ++personal;
        const bytes=Buffer.from('E:\\Docs\0','utf16le');
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[1,bytes.length]};
      }
      assert.equal(q.op,'guestStat');
      stats.push(q.path);
      return {status:({
        'E:\\Docs':0, 'E:\\Docs\\日本語.txt':1, 'E:\\Docs\\Nested\\資料':0,
        'E:\\Docs\\Gone.txt':0x80070002, 'E:\\Docs\\Denied.txt':0x80070005,
      })[q.path] ?? 0x80070057};
    },
  }),42);
  assert.deepEqual([next,personal,keys.size],[5,5,0]);
  assert.deepEqual(stats,['E:\\Docs','E:\\Docs','E:\\Docs\\日本語.txt','E:\\Docs\\Nested\\資料',
    'E:\\Docs\\Gone.txt','E:\\Docs\\Denied.txt']);
  console.log('Shell32 creates real COM items for configured guest known folders and scoped Unicode children');
}
{
  const image=read('tests/shell-known-folder-pidl.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-known-folder-pidl.exe 0',
  }),42);
  for (const mode of [1,2]) {
    const stats=[],keys=new Set();
    let next=0,queries=0;
    assert.equal(run(module,image,()=>{},{
      libraries:{...shellPidlLibraries,...(mode===2?{'combase.dll':read('tests/shell-allocator.dll')}:{})},
      commandLine:'shell-known-folder-pidl.exe '+mode,registryProvider:true,
      request(q) {
        if (q.op==='libraryOpen') return {status:2};
        if (q.op===7) return {status:0,values:[q.timeout]};
        if (q.op==='registryOpen') {
          assert.deepEqual(q,{op:'registryOpen',handle:0x80000002,access:1,
            path:'Software\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList'});
          const handle=++next;
          keys.add(handle);
          return {status:0,values:[handle]};
        }
        if (q.op==='registryClose') {
          assert.ok(keys.delete(q.handle));
          return {status:0};
        }
        if (q.op==='registryQuery') {
          assert.ok(keys.has(q.handle));
          assert.equal(q.name,'Public');
          ++queries;
          const bytes=Buffer.from('E:\\共有\\Public\0','utf16le');
          new Uint8Array(q.buffer).set(bytes);
          return {status:0,values:[1,bytes.length]};
        }
        assert.equal(q.op,'guestStat');
        const deny=q.path==="E:\\共有\\Public" && stats.includes(q.path);
        stats.push(q.path);
        assert.ok(['C:\\windows','E:\\共有\\Public','C:\\windows','E:\\共有\\Public'].includes(q.path));
        return {status:deny ? 0x80070005 : 0};
      },
    }),42);
    assert.deepEqual([next,queries,keys.size],[4,4,0]);
    assert.deepEqual(stats,['C:\\windows','E:\\共有\\Public','C:\\windows','E:\\共有\\Public']);
  }
  console.log('Shell32 KnownFolderIDList and KnownFolderItem preserve verified physical ancestry and reject unsupported aliases');
}
for (const mode of [0,1,2,3]) {
  const keys = new Map();
  const verified = [], events = [];
  let handle = 0;
  const options = {
    libraries: {
      ...shellPidlLibraries, ...(mode === 2 ? {'combase.dll':read('tests/shell-allocator.dll')} : {}),
    },
    registryProvider: !!mode,
    commandLine: 'shell-known-folders.exe ' + mode,
  };
  if (mode) options.request = q => {
    switch (q.op) {
      case 'libraryOpen': return {status:2};
      case 7: return {status:0,values:[q.timeout]};
      case 'guestStat':
        verified.push(q.path);
        return {status:['C:\\windows','D:\\Profiles\\测试\\Cache'].includes(q.path) ? 0 : 0x80070003};
      case 'registryOpen':
        assert.equal(q.access,1);
        assert.ok([environmentKey,userFoldersKey].includes(q.path));
        keys.set(++handle,q);
        return {status:0,values:[handle]};
      case 'registryClose':
        assert.ok(keys.delete(q.handle));
        return {status:0};
      case 'registryQuery': {
        const key = keys.get(q.handle);
        assert.ok(key);
        events.push([key.handle,key.path,q.name]);
        let text, type=1;
        if (key.path === environmentKey && q.name === 'USERPROFILE') text = 'D:\\Profiles\\测试';
        else if (key.handle === 0x80000001 && q.name === 'Local AppData') {
          text = '%USERPROFILE%\\Cache';
          type = mode === 3 ? 4 : 2;
        } else if (key.handle === 0x80000001 && q.name === 'Personal') text='E:\\Docs';
        else if (key.handle === 0x80000002 && q.name === '{374DE290-123F-4565-9164-39C4925E467B}') {
          text='%SystemDrive%\\Shared\\Inbox'; type=2;
        } else if (key.handle === 0x80000001 && q.name === 'My Pictures') text='C:\\..\\Hidden';
        else if (key.handle === 0x80000001 && q.name === 'My Video') return {status:5};
        if (text === undefined) return {status:2};
        const bytes = Buffer.from(text + '\0','utf16le');
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[type,bytes.length]};
      }
      default: throw Error('Unexpected known folder request '+q.op);
    }
  };
  assert.equal(run(module,knownFolders,()=>{},options),42);
  assert.equal(keys.size,0);
  if (mode===1 || mode===2) {
    assert.deepEqual(verified,['D:\\Profiles\\测试\\Cache','E:\\Docs','C:\\windows']);
    assert.ok(events.some(([hive,path,name]) => hive===0x80000001 && path===environmentKey && name==='USERPROFILE'));
  } else assert.deepEqual(verified,[]);
}
console.log('Shell32 known folders honor scoped registry overrides, default paths, verification flags and COM ownership');
let shellExecRequest, shellUriRequest;
assert.equal(run(module, read('tests/shell-exec.exe'),()=>{}, {
  libraries:shellPidlLibraries,
  commandLine:'shell-exec.exe 0',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==='shellOpenUri') {
      assert.equal(shellUriRequest,undefined);
      shellUriRequest=q.uri;
      return {status:1155}; // ERROR_NO_ASSOCIATION
    }
    assert.equal(q.op,0); // RPC_PROCESS_CREATE
    assert.equal(shellExecRequest,undefined);
    shellExecRequest=q.path;
    return {status:0xc0000034,values:[]};
  },
}),42);
assert.equal(shellExecRequest,'C:\\Guest Apps\\missing.exe');
assert.equal(shellUriRequest,'ms-calculator:');
{
  const path='C:\\Guest Apps\\child payload.exe';
  const arg='x'.repeat(32766-path.length-4)+'한';
  const {commandLine}=prepareLaunch({path,args:[arg]});
  assert.equal(commandLine.length,32766);
  assert.throws(()=>prepareLaunch({path,args:[arg+'x']}),/command line/);
  const image=read('tests/shell-exec-child.exe');
  const options={libraries:shellPidlLibraries,imagePath:path,commandLine,cwd:'C:\\Guest Apps\\'};
  assert.equal(run(module,image,()=>{},options),42);
  assert.throws(()=>run(module,image,()=>{},{...options,commandLine:commandLine+'x'}),/Invalid startup string/);
  const longPath='C:\\'+'long directory\\'.repeat(180)+'child.exe';
  const launch=prepareLaunch({path:longPath,cwd:'C:\\'});
  assert.equal(run(module,image,()=>{},{...options,...launch,imagePath:longPath}),42);
}
console.log('Shell32 validates guest targets and preserves command lines through the CreateProcessW boundary');
assert.equal(run(module, read('tests/shell-items.exe'),()=>{}, {
  libraries:shellPidlLibraries,
  commandLine:'shell-items.exe 0',
}),42);
console.log('Shell32 filesystem items fail honestly without a workspace stat provider');
{
  const image=read('tests/shell-path-ordinal.exe');
  assert.equal(run(module,image,()=>{}, {
    libraries:shellPidlLibraries,commandLine:'shell-path-ordinal.exe 0',
  }),42);
  for (const mode of [1,2]) {
    const files=['C:\\Tools\\日本.ExE','C:\\Tools','C:\\Tools','C:\\Tools\\日本.ExE',
      'C:\\Tools\\missing.exe','C:\\Denied\\blocked.txt'];
    const visited=[];
    assert.equal(run(module,image,()=>{}, {
      libraries: mode===1 ? shellPidlLibraries :
        {...shellPidlLibraries,'combase.dll':read('tests/shell-allocator.dll')},
      commandLine:'shell-path-ordinal.exe '+mode,
      request(q) {
        if(q.op==='libraryOpen') return {status:2};
        if(q.op===7) return {status:0,values:[q.timeout]};
        assert.equal(q.op,'guestStat');
        const index=visited.push(q.path)-1;
        return {status:[1,0,0,1,0x80070002,0x80070005][index]};
      },
    }),42);
    assert.deepEqual(visited,files);
  }
  console.log('Shell32 #28 builds a real physical PIDL and writes the actual requested attribute intersection');
}
{
  const image=read('tests/shell-single-item-array.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-single-item-array.exe 0',
  }),42);
  const stats=[];
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-single-item-array.exe 1',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      stats.push(q.path);
      return {status:1};
    },
  }),42);
  assert.deepEqual(stats,['C:\\Tools\\日本.ExE']);
  console.log('Shell32 single-item arrays retain the original guest COM object and enumerate it independently');
}
assert.equal(run(module, read('tests/shell-item-array.exe'),()=>{}, {
  libraries:shellPidlLibraries,
  commandLine:'shell-item-array.exe 0',
}),42);
console.log('Shell32 data-object arrays free malformed, empty, unsupported and unverifiable guest DROPFILES');
const cidaServer = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
  {transport:{keysChanged(){},wake(){}}}).exports;
assert.equal(cidaServer.create(0),0);
const cidaResult=()=>new Uint32Array(cidaServer.memory.buffer,cidaServer.result(),4);
const [,,cidaPid,cidaTid]=cidaResult();
const cidaDirectory='C:\\Tools', cidaUnicode='C:\\Tools\\日本.ExE', cidaNested='C:\\Tools\\Sub\\leaf.txt';
const cidaLookups=[], cidaAtoms=[];
try {
  assert.equal(run(module,read('tests/shell-item-array.exe'),()=>{}, {
    libraries:{...shellPidlLibraries,'user32.dll':read('assets/user32.dll'),'gdi32.dll':read('assets/gdi32.dll')},
    commandLine:'shell-item-array.exe 3',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='guestStat') {
        cidaLookups.push(q.path);
        return {status:q.path===cidaDirectory ? 0 : [cidaUnicode,cidaNested].includes(q.path) ? 1 : 0x80070002};
      }
      assert.equal(q.op,'registerUserAtom');
      new Uint16Array(cidaServer.memory.buffer,cidaServer.userAtomNameBuffer(),q.name.length)
        .set(Array.from(q.name,c=>c.charCodeAt(0)));
      const status=cidaServer.registerUserAtom(cidaTid,q.name.length), atom=cidaResult()[0];
      cidaAtoms.push([q.name,atom]);
      return {status,values:[atom]};
    },
  }),42);
} finally { cidaServer.finishProcess(cidaPid,0); }
assert.deepEqual(cidaLookups,[
  cidaDirectory,cidaUnicode,cidaNested,cidaDirectory,cidaUnicode,cidaNested,cidaUnicode,cidaNested,
]);
assert.deepEqual(cidaAtoms.slice(0,2).map(([name])=>name),['Test prior named format','shell idLIST array']);
assert.notEqual(cidaAtoms[0][1],cidaAtoms[1][1]);
assert.equal(cidaAtoms.length,12); // Not queried after HDROP denied access.
assert.ok(cidaAtoms.slice(2).every(([name,id])=>name==='Shell IDList Array' && id===cidaAtoms[1][1]));
console.log('Shell32 uses the guest registered CIDA format, checks every PIDL span and keeps clipboard enumeration order');


{
  const image=read('tests/shell-settings.exe');
  assert.equal(run(module,image,()=>{},{libraries:shellPidlLibraries,commandLine:'shell-settings.exe 0'}),42);
  const records=[
    [4,[0,0,0,0]], [4,[1,0,0,0]], [4,[255,255,255,255]], [3,[0,0,0,0]], [4,[1,0,0]],
    234, // oversize
    2,   // no value
    5,   // provider denied value
  ];
  let opens=0,queries=0,closes=0,active=0;
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-settings.exe 1',registryProvider:true,
    request(q) {
      if (q.op==='libraryOpen') {
        assert.notEqual(q.name?.toLowerCase(),'advapi32.dll');
        return {status:2};
      }
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='registryOpen') {
        assert.deepEqual(q,{op:'registryOpen',handle:0x80000001,access:1,
          path:'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced'});
        assert.equal(active,0);
        if (++opens===9) return {status:5};
        active=opens;
        return {status:0,values:[active]};
      }
      assert.equal(q.handle,active);
      if (q.op==='registryClose') {
        ++closes;
        active=0;
        return {status:0};
      }
      assert.equal(q.op,'registryQuery');
      assert.equal(q.name,'HideFileExt');
      assert.equal(q.capacity,4);
      const record=records[queries++];
      if (record===234) return {status:234,values:[4,8]};
      if (typeof record==='number') return {status:record};
      const [type,bytes]=record;
      new Uint8Array(q.buffer).set(bytes);
      return {status:0,values:[type,bytes.length]};
    },
  }),42);
  assert.deepEqual([opens,queries,closes,active],[9,8,8,0]);
  console.log('Shell32 ordinal #68 inverts the real read-only guest extension setting and preserves other bytes');
}

{
  const image=read('tests/shell-cabinet-state.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-cabinet-state.exe 0',
  }),42,'CabinetState without a guest registry');
  const records=[
    [3,[12,0,2,0,0x21,0,0,0,0x20,0,0,0]],
    [3,[16,0,2,0,0x42,0,0,0,0x40,0,0,0,0xa1,0xb2,0xc3,0xd4]],
    [1,[12,0,2,0,0x21,0,0,0,0x20,0,0,0]], // wrong type
    [3,[12,0,2,0]], // short data
    [3,[16,0,2,0,0x21,0,0,0,0x20,0,0,0]], // bad recorded length
    [3,[12,0,3,0,0x21,0,0,0,0x20,0,0,0]], // unknown layout version
    234, // value does not fit
    2, // value missing
    null, // key denied
  ];
  let opens=0, queries=0, closes=0, active=0;
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-cabinet-state.exe 1',registryProvider:true,
    request(q) {
      if (q.op==='libraryOpen') {
        assert.notEqual(q.name?.toLowerCase(),'advapi32.dll');
        return {status:2};
      }
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='registryOpen') {
        assert.deepEqual(q,{op:'registryOpen',handle:0x80000001,access:1,
          path:'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\CabinetState'});
        assert.equal(active,0);
        if (records[opens++]===null) return {status:5};
        active=opens;
        return {status:0,values:[active]};
      }
      assert.equal(q.handle,active);
      if (q.op==='registryClose') {
        ++closes;
        active=0;
        return {status:0};
      }
      assert.equal(q.op,'registryQuery');
      assert.equal(q.name,'Settings');
      assert.equal(q.capacity,(active&1) ? 12 : 16);
      const record=records[queries++];
      if (record===234) return {status:234,values:[3,16]};
      if (typeof record==='number') return {status:record};
      const [type,bytes]=record;
      new Uint8Array(q.buffer).set(bytes);
      return {status:0,values:[type,bytes.length]};
    },
  }),42,'CabinetState with binary guest registry records');
  assert.deepEqual([opens,queries,closes,active],[9,8,8,0]);
  console.log('Shell32 #654 reads live guest CabinetState, closes read-only handles and uses Wine defaults for unusable settings');
}

await import('./shell-watch-broker.mjs');

const shellPathProbe = read('tests/shell-path-idlist.exe');
assert.equal(run(module,shellPathProbe,()=>{}, {
  libraries:shellPidlLibraries,commandLine:'shell-path-idlist.exe 0',
}),42);
const convertedPidlChecks=[];
assert.equal(run(module,shellPathProbe,()=>{}, {
  libraries:{...shellPidlLibraries,'combase.dll':read('tests/shell-parent-array-allocator.dll')},
  registryProvider:true,
  commandLine:'shell-path-idlist.exe 1',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==='guestStat') {
      convertedPidlChecks.push(q.path);
      return {status:q.path==='C:\\Tools\\日本.ExE' ? 1 : q.path==='D:\\Workspaces\\日本' ? 0 : 0x80070002};
    }
    if (q.op==='registryOpen') {
      assert.equal(q.handle,0x80000001);
      assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders');
      return {status:0,values:[1]};
    }
    if (q.op==='registryQuery') {
      assert.equal(q.name,'Desktop');
      const value=Buffer.from('D:\\Workspaces\\日本\0','utf16le');
      new Uint8Array(q.buffer).set(value);
      return {status:0,values:[1,value.length]};
    }
    if (q.op==='registryClose') return {status:0};
    throw Error('Unexpected guest PIDL-to-path request '+q.op);
  },
}),42);
assert.deepEqual(convertedPidlChecks,['C:\\Tools\\日本.ExE',...Array(5).fill('D:\\Workspaces\\日本')]);
console.log('Shell32 returns actual paths to caller buffers or ordinal #853 COM allocations and rejects virtual/malformed PIDLs');

const shellTemp=read('tests/shell-temporary.exe');
assert.equal(run(module,shellTemp,()=>{}, {
  libraries:shellPidlLibraries,commandLine:'shell-temporary.exe 0',
}),42);
const temporaryMetadata=[];
assert.equal(run(module,shellTemp,()=>{}, {
  libraries:shellPidlLibraries,commandLine:'shell-temporary.exe 1',registryProvider:true,
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==='registryOpen') {
      assert.equal(q.handle,0x80000001);
      assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders');
      return {status:0,values:[1]};
    }
    if (q.op==='registryQuery') {
      assert.equal(q.name,'Local AppData');
      const value=Buffer.from('D:\\Profile\\Local\0','utf16le');
      new Uint8Array(q.buffer).set(value);
      return {status:0,values:[1,value.length]};
    }
    if (q.op==='registryClose') return {status:0};
    assert.equal(q.op,'guestStat');
    assert.equal(q.temporary,true);
    temporaryMetadata.push(q.path);
    return {status:q.path==='E:\\Data\\flagged.txt' ? 1 :
      q.path==='E:\\Denied\\unknown.txt' ? 0x80070005 : 0};
  },
}),42);
assert.deepEqual(temporaryMetadata,[
  'D:\\Profile\\Local\\Temp-sibling','C:\\Windows\\Temp\\missing',
  'E:\\Data\\flagged.txt','E:\\Data\\ordinary.txt','E:\\Denied\\unknown.txt',
]);
console.log('Shell32 ordinal #714 recognizes the configured guest Temp subtree and real file metadata');

const shellRestrictionProbe = read('tests/shell-restricted.exe');
assert.equal(run(module,shellRestrictionProbe,()=>{},{
  libraries:shellPidlLibraries,commandLine:'shell-restricted.exe 0',
}),42);
for (const mode of [1,2,3]) {
  const keys=new Map(), lookups=[];
  let handle=0;
  assert.equal(run(module,shellRestrictionProbe,()=>{}, {
    libraries:shellPidlLibraries,registryProvider:true,
    commandLine:'shell-restricted.exe '+(mode===1 ? 1 : 0),
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='registryOpen') {
        assert.equal(q.access,1);
        assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer');
        assert.ok([0x80000002,0x80000001].includes(q.handle));
        if (mode===3 && q.handle===0x80000002) return {status:5};
        keys.set(++handle,q.handle);
        return {status:0,values:[handle]};
      }
      if (q.op==='registryClose') {
        assert.ok(keys.delete(q.handle));
        return {status:0};
      }
      assert.equal(q.op,'registryQuery');
      assert.equal(q.capacity,4);
      const key=keys.get(q.handle);
      assert.ok(key);
      lookups.push([key,q.name]);
      if (q.name==='NoNetConnectDisconnect' && (key===0x80000002 || mode!==1)) return {status:2};
      if (mode===2 && q.name==='NoViewOnDrive') return {status:5};
      const value=q.name==='NoViewOnDrive' ? 0x80420001 : q.name==='NoNetConnectDisconnect' ? 7 :
        mode===2 ? 0xffffffff : 0;
      new DataView(q.buffer).setUint32(0,value,true);
      return {status:0,values:[mode===2 ? 3 : 4,4]};
    },
  }),42);
  assert.equal(keys.size,0);
  assert.deepEqual(lookups,mode===3 ? [] : [
    [0x80000002,'NoViewOnDrive'],[0x80000002,'NoNetConnectDisconnect'],
    [0x80000001,'NoNetConnectDisconnect'],[0x80000002,'NoAddPrinter'],
  ]);
}
console.log('Shell32 ordinal #100 reads configured guest Explorer policy, preserves DWORD masks and never writes registry state');
const shellSimpleProbe = read('tests/shell-simple-idlist.exe');
assert.equal(run(module,shellSimpleProbe,()=>{}, {
  libraries:shellPidlLibraries,commandLine:'shell-simple-idlist.exe 0',
}),42);
const simplePidlStats=[];
assert.equal(run(module,shellSimpleProbe,()=>{}, {
  libraries:{...shellPidlLibraries,'combase.dll':read('tests/shell-allocator.dll')},
  commandLine:'shell-simple-idlist.exe 1',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(q.op,'guestStat');
    simplePidlStats.push(q.path);
    return {status:q.path==='C:\\Known' ? 0 : 0x80070002};
  },
}),42);
assert.deepEqual(simplePidlStats,['D:\\Missing\\日本.txt','C:\\Known']);
console.log('Shell32 ordinal #162 constructs actual simple Unicode PIDLs for nonexistent paths and respects COM ownership');

{
  const home='C:\\Workspace\\Start', cwd=home+'\\build';
  const verified=[], search=[];
  assert.equal(run(module,read('tests/shell-cwd.exe'),()=>{}, {
    imagePath:'C:\\Apps\\shell-cwd.exe',commandLine:'shell-cwd.exe 0',cwd:home+'\\',
    libraries:shellPidlLibraries,
    request(q) {
      if (q.op==='setDllDirectory') { search.push(q.path); return {status:0}; }
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==='guestStat') {
        verified.push(q.path);
        return {status:q.path===home || q.path===cwd ? 0 : 0x80070003};
      }
      if (q.op==='fileOpen') {
        assert.equal(q.path,'state.dat');
        assert.equal(q.cwd,cwd+'\\');
        return {status:0,values:[0x40000001]};
      }
      if (q.op==='fileBeginRead') return {status:0,values:[0,1]};
      if (q.op==='fileRead') {
        new Uint8Array(q.buffer)[0]=66;
        return {status:0,values:[1]};
      }
      if (q.op==='fileClose') return {status:0};
      throw Error('Unexpected CWD fixture request '+q.op);
    },
  }),42);
  assert.deepEqual(search,['C:\\Workspace\\テスト',null]);
  assert.deepEqual(verified,[home,cwd,cwd+'\\Missing',cwd+'\\state.dat']);
  console.log('Shell32 CWD updates the guest PEB, rejects unverified folders, and snapshots relative file paths');
}
{
  let stat=0;
  assert.equal(run(module,read('tests/shell-pidl-equal.exe'),()=>{},{
    libraries:shellPidlLibraries,
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      ++stat;
      return {status:0x80070002}; // Simple PIDLs may outlive the named files.
    },
  }),42);
  assert.equal(stat,6); // Construction only; relationship queries must not hit the workspace.
  console.log('Shell32 ILIsEqual/ILIsParent/ILFindChild ordinals compare Unicode PIDLs and return caller-owned suffixes without workspace access');
}
{
  const directory='C:\\Root\\Projects', document='C:\\Root\\日本語.txt', missing='C:\\Root\\Deleted.txt';
  const stats=[];
  assert.equal(run(module,read('tests/shell-pidl-array.exe'),()=>{},{
    libraries:shellPidlLibraries,
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      stats.push(q.path);
      return {status:q.path===directory?0:q.path===document?1:0x80070002};
    },
  }),42);
  assert.deepEqual(stats,[directory,document,missing,directory,directory,missing,directory,
    directory,document,directory]);
  console.log('Shell32 builds ordered COM arrays from filesystem PIDLs with independent input and enumeration lifetimes');
}
{
  const parent='C:\\Root\\Projects', file=parent+'\\日本語.txt', stale=parent+'\\Gone.txt';
  const next=parent+'\\Next', grand=next+'\\Grand.txt', stats=[];
  assert.equal(run(module,read('tests/shell-bind-parent.exe'),()=>{},{
    libraries:shellPidlLibraries,
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      stats.push(q.path);
      return {status:q.path===parent || q.path===next?0:q.path===file || q.path===grand?1:0x80070002};
    },
  }),42);
  assert.deepEqual(stats,[file,stale,parent,parent,file,stale,next,next,grand,grand]);
  console.log('Shell32 binds verified guest filesystem parents and exposes scoped relative Shell folder operations');
}
for (const name of ['shell-bind-folder-idlist-parent','shell-bind-folder-idlist-parent-ex']) {
  const image=read('tests/'+name+'.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:name+'.exe 0',
  }),42);
  const root='C:\\Root\\Projects', file=root+'\\日本語.txt';
  const next=root+'\\Next', grand=next+'\\Grand.txt', stats=[];
  assert.equal(run(module,image,()=>{},{
    libraries:{...shellPidlLibraries,'combase.dll':read('tests/shell-parent-array-allocator.dll')},
    commandLine:name+'.exe 1',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      stats.push(q.path);
      return {status:q.path===root || q.path===next ? 0 : q.path===file || q.path===grand ? 1 : 0x80070002};
    },
  }),42);
  assert.deepEqual(stats,[file,root,grand,next]);
  console.log(name==='shell-bind-folder-idlist-parent-ex' ?
    'Shell32 ParentEx forwards a live IBindCtx, preserves rejection and borrows the original suffix' :
    'Shell32 binds a supplied COM parent, frees the temporary clone and returns the original suffix');
}
for (const wow of [false,true]) {
  const suffix=wow?'32':'', prefix=wow?'i386-':'';
  const image=read('tests/shell-desktop-folder'+suffix+'.exe');
  const libraries=wow ? {...wow64Libraries,
    'i386-shell32.dll':read('assets/i386-shell32.dll')} : shellPidlLibraries;
  assert.equal(run(module,image,()=>{}, {
    libraries,commandLine:'shell-desktop-folder.exe 0',
  }),42);
  const root='E:\\Workspace\\Desktop', album=root+'\\資料';
  const dir='C:\\Guest\\Projects', file='C:\\Guest\\Test.txt', missing='C:\\Guest\\Missing';
  const stats=[],handles=new Map();
  let next=0,reads=0;
  assert.equal(run(module,image,()=>{}, {
    libraries:{...libraries,[prefix+'combase.dll']:read('tests/shell-parent-array-allocator'+suffix+'.dll')},
    commandLine:'shell-desktop-folder.exe 1',registryProvider:true,
    request(q) {
      switch(q.op) {
      case 'libraryOpen': return {status:2};
      case 7: return {status:0,values:[q.timeout]};
      case 'guestStat':
        stats.push(q.path);
        return {status:[dir,root,album].includes(q.path) ? 0 : q.path===file ? 1 : 0x80070002};
      case 'registryOpen':
        assert.equal(q.handle,0x80000001);
        assert.equal(q.access,1);
        assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders');
        handles.set(++next,q.handle);
        return {status:0,values:[next]};
      case 'registryQuery': {
        assert.ok(handles.has(q.handle));
        assert.equal(q.name,'Desktop');
        ++reads;
        const bytes=Buffer.from(root+'\0','utf16le');
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[1,bytes.length]};
      }
      case 'registryClose':
        assert.ok(handles.delete(q.handle));
        return {status:0};
      default: assert.fail('Desktop fixture attempted unauthorized '+q.op);
      }
    },
  }),42);
  assert.equal(handles.size,0);
  assert.equal(reads,5);
  assert.deepEqual(stats,[dir,dir,dir,file,file,missing,root,root,album,root,album,root,root]);
  console.log('Shell32 Desktop has canonical process-local COM identity and binds only verified guest paths');
}
{
  const image=read('tests/shell-bind-to-object.exe');
  assert.equal(run(module,image,()=>{}, {libraries:shellPidlLibraries,commandLine:'bind-object.exe 0'}),42);
  const parent='C:\\Workspace\\Projects', child=parent+'\\資料';
  const file='C:\\Workspace\\Note.txt', denied='C:\\Workspace\\Denied', visited=[];
  assert.equal(run(module,image,()=>{}, {
    libraries:shellPidlLibraries,commandLine:'bind-object.exe 1',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      const deny=q.path===denied && visited.includes(denied);
      visited.push(q.path);
      assert.ok([parent,child,file,denied].includes(q.path));
      return {status:deny ? 0x80070005 : q.path===file ? 1 : 0};
    },
  }),42);
  assert.deepEqual(visited,[parent,file,denied,parent,child,child,file,denied]);
  console.log('Shell32 binds the canonical Desktop and genuine relative guest children with exact COM contracts');
}
{
  const image=read('tests/shell-item-with-parent.exe');
  assert.equal(run(module,image,()=>{}, {
    libraries:shellPidlLibraries,commandLine:'shell-item-with-parent.exe 0',
  }),42);
  const root='C:\\Workspace\\Projects', target=root+'\\資料.txt';
  const gone=root+'\\Gone.txt', denied=root+'\\Denied.txt', nested=root+'\\Nested\\Leaf.txt';
  const other='C:\\Workspace\\Other';
  const visits=[],counts=new Map();
  assert.equal(run(module,image,()=>{}, {
    libraries:{...shellPidlLibraries,'combase.dll':read('tests/shell-parent-array-allocator.dll')},
    commandLine:'shell-item-with-parent.exe 1',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,'guestStat');
      visits.push(q.path);
      const prior=counts.get(q.path)??0;
      counts.set(q.path,prior+1);
      if (q.path===gone && prior) return {status:0x80070002};
      if (q.path===denied && prior) return {status:0x80070005};
      assert.ok([root,target,gone,denied,nested,other].includes(q.path));
      return {status:q.path===root || q.path===other ? 0 : 1};
    },
  }),42);
  assert.deepEqual(visits,[root,root,target,gone,denied,nested,other,target,target,
    root,gone,root,denied,root,target,root,target,root,target,root]);
  console.log('Shell32 creates real child ShellItems with immutable composed ID lists and admitted parents only');
}



{
  for (const mode of [0,1,2,3,4]) {
    let providerRequests=0;
    const ordinary=mode===0 ? 'explorer.exe' : 'ordinary.exe';
    const provider=read('tests/windows-storage-role-'+(mode || 1)+'.dll');
    assert.equal(run(module,read('tests/shell-explorer-role.exe'),()=>{},{
      imagePath:'C:\\Guest\\'+ordinary, commandLine:ordinary+' '+mode,
      libraries:{...shellPidlLibraries,'windows.storage.dll':provider},
      request(q) {
        if (q.op==='libraryOpen') {
          assert.notEqual(q.name?.toLowerCase(),'neverloadguestrole.dll');
          if (q.name?.toLowerCase()==='windows.storage.dll') ++providerRequests;
          return {status:2};
        }
        if (q.op===7) return {status:0,values:[q.timeout]};
        throw Error('Unexpected Explorer mode query '+q.op);
      },
    }),42,'Explorer role fixture mode '+mode);
    assert.equal(providerRequests,mode===0 ? 0 : 1);
  }
  console.log('Shell32 ordinal #942 observes explicitly loaded guest Explorer mode without loading a role provider or following forwarders');
}
{
  const parent='C:\\Work\\Root', otherParent='C:\\Work\\Other';
  const file=parent+'\\日本.txt', other=otherParent+'\\日本.txt', missing=parent+'\\Missing.txt';
  for (const mode of [0,1]) {
    const stats=[];
    assert.equal(run(module,read('tests/shell-array-parent.exe'),()=>{},{
      libraries:{...shellPidlLibraries,...(mode?{'combase.dll':read('tests/shell-parent-array-allocator.dll')}:{})},
      commandLine:'shell-array-parent.exe '+mode,
      request(q) {
        if (q.op==='libraryOpen') return {status:2};
        if (q.op===7) return {status:0,values:[q.timeout]};
        assert.equal(q.op,'guestStat');
        stats.push(q.path);
        return {status:q.path===parent||q.path===otherParent?0:q.path===file||q.path===other?1:0x80070002};
      },
    }),42,'Shell parent array allocator mode '+mode);
    assert.deepEqual(stats,[file,other,missing,parent,otherParent,
      parent,file,file,parent,file,file,parent,file,missing,parent,file,other]);
  }
  console.log('Shell32 creates scoped ordered arrays from explicit or persisted guest parents with COM allocator ownership');
}
{
  const image=read('tests/shell-drive-type.exe');
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-drive-type.exe 0',
  }),42);
  const metadata=[2,1,3,4,5,6,0,0x80070005,16,0xffffffff];
  let queries=0;
  assert.equal(run(module,image,()=>{},{
    libraries:shellPidlLibraries,commandLine:'shell-drive-type.exe 1',
    request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      const root=String.fromCharCode(65+queries)+':\\';
      assert.deepEqual(q,{op:'guestStat',path:root,driveType:true});
      return {status:metadata[queries++]};
    },
  }),42);
  assert.equal(queries,metadata.length);
  console.log('Shell32 ordinal #64 validates drive indices and reads guest metadata without changing last error');
}
const shellCsidlProbe=read('tests/shell-csidl.exe');
assert.equal(run(module,shellCsidlProbe,()=>{}, {
  libraries:shellPidlLibraries,commandLine:'shell-csidl.exe 0',
}),42);
const csidlStats=[], csidlHandles=new Map();
let csidlHandle=0;
assert.equal(run(module,shellCsidlProbe,()=>{}, {
  libraries:shellPidlLibraries,registryProvider:true,
  commandLine:'shell-csidl.exe 1',
  request(q) {
    if (q.op==='libraryOpen') return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==='guestStat') {
      csidlStats.push(q.path);
      return {status:q.path==='E:\\Workspaces\\Missing' ? 0x80070003 : 0};
    }
    if (q.op==='registryOpen') {
      assert.equal(q.access,1);
      assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders');
      assert.ok([0x80000001,0x80000002].includes(q.handle));
      csidlHandles.set(++csidlHandle,q.handle);
      return {status:0,values:[csidlHandle]};
    }
    if (q.op==='registryClose') {
      assert.ok(csidlHandles.delete(q.handle));
      return {status:0};
    }
    assert.equal(q.op,'registryQuery');
    const hive=csidlHandles.get(q.handle);
    assert.ok(hive);
    if (q.name==='Recent') return {status:2};
    assert.equal(hive,0x80000001);
    const dir={AppData:'Roaming',Desktop:'Desktop',Personal:'Missing'}[q.name];
    assert.ok(dir);
    const bytes=Buffer.from('E:\\Workspaces\\'+dir+'\0','utf16le');
    new Uint8Array(q.buffer).set(bytes);
    return {status:0,values:[1,bytes.length]};
  },
}),42);
assert.equal(csidlHandles.size,0);
assert.deepEqual(csidlStats,[
  'E:\\Workspaces\\Roaming','E:\\Workspaces\\Missing','E:\\Workspaces\\Missing',
  'E:\\Workspaces\\Desktop','E:\\Workspaces\\Desktop',
  'E:\\Workspaces\\Roaming\\Microsoft\\Windows\\Recent',
]);
console.log('Shell32 legacy CSIDL queries share verified guest known folders and actual Desktop and filesystem PIDLs');
{
  const image=read('tests/shell-clone-special.exe');
  assert.equal(run(module,image,()=>{}, {
    libraries:shellPidlLibraries, commandLine:'shell-clone-special.exe 0',
  }),42);
  const handles=new Map(), stat=[], queries=[];
  let next=0;
  const root='E:\\Workspaces\\共有\\';
  const dirs={AppData:'Roaming','My Music':'Missing','My Video':'Denied','My Pictures':'NotDirectory'};
  assert.equal(run(module,image,()=>{}, {
    libraries:{...shellPidlLibraries,'combase.dll':read('tests/shell-allocator.dll')},
    registryProvider:true, commandLine:'shell-clone-special.exe 2',
    request(q) {
      switch (q.op) {
      case 'libraryOpen': return {status:2};
      case 7: return {status:0,values:[q.timeout]};
      case 'guestStat':
        stat.push(q.path);
        return {status:q.path===root+'Roaming' ? 0 : q.path===root+'Denied' ? 0x80070005 : 0x80070003};
      case 'registryOpen':
        assert.equal(q.path,'Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders');
        assert.equal(q.handle,0x80000001);
        assert.equal(q.access,1);
        handles.set(++next,q.handle);
        return {status:0,values:[next]};
      case 'registryQuery': {
        assert.ok(handles.has(q.handle));
        assert.ok(Object.hasOwn(dirs,q.name));
        queries.push(q.name);
        const bytes=Buffer.from(root+dirs[q.name]+'\0','utf16le');
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[1,bytes.length]};
      }
      case 'registryClose':
        assert.ok(handles.delete(q.handle));
        return {status:0};
      default: assert.fail('Unexpected or write access in Shell32 #89: '+q.op);
      }
    },
  }),42);
  assert.deepEqual(queries,['AppData','AppData','My Music','My Music','My Video','My Pictures']);
  assert.deepEqual(stat,['Roaming','Roaming','Missing','Missing','Denied','NotDirectory'].map(suffix=>root+suffix));
  assert.equal(handles.size,0);
  console.log('Shell32 #89 preserves true Desktop ancestry and does no registry or filesystem writes on CREATE');
}


assert.equal(run(module, read('tests/rtl-image.exe'), () => {}), 42);
console.log('Wine NTDLL distinguishes mapped/raw PE directories and direct/forwarded exports');
assert.equal(run(module, read('tests/rtl-module-address.exe'), () => {}, {
  libraries: {'kernelbase.dll': read('assets/kernelbase.dll')},
}), 42);
console.log('Wine NTDLL initializes the bootstrap DLLs in order and resolves addresses in loaded images');
assert.equal(run(module, read('tests/rtl-function-table.exe'), () => {}), 42);
console.log('Wine NTDLL finds the AMD64 image exception table through the guest loader index');
assert.equal(run(module, read('tests/rtl-function-entry.exe'), () => {}), 42);
console.log('Wine NTDLL finds AMD64 image, growable, fixed, and callback function metadata');
assert.equal(run(module, read('tests/rtl-heap-inspect.exe'), () => {}), 42);
console.log('Wine NTDLL enumerates, locks and walks the real guest heaps');
assert.equal(run(module, read('tests/rtl-context-data.exe'), () => {}), 42);
console.log('Wine CONTEXT_EX preserves AMD64 selective copies and explicit xstate record layouts');
assert.equal(run(module, read('tests/rtl-stack-walk.exe'), () => {}), 42);
console.log('Wine AMD64 walks live PE frames, honors skip/hash, and stops before crossing the guest stack bound');
for (const commandLine of ['extended-unwind','unwind']) {
  assert.equal(run(module,read('tests/rtl-unwind-finally.exe'),()=>{}, {commandLine,libraries:{
    'kernelbase.dll':read('assets/kernelbase.dll'), 'ucrtbase.dll':read('assets/ucrtbase.dll'),
  }}),42);
}
console.log('Wine AMD64 unwind runs the guest UCRT finally handler and resumes at the requested frame');
{
  const access=commandLine=>run(module,read('tests/rtl-access-violation.exe'),()=>{},{commandLine,libraries:{
    'kernelbase.dll':read('assets/kernelbase.dll'),'ucrtbase.dll':read('assets/ucrtbase.dll'),
  }});
  assert.equal(access('handled'),42);
  assert.equal(access('vectored'),42);
  assert.throws(()=>access('unhandled'),/Guest access violation.*access 1/);
}
console.log('AMD64 vectored and frame handlers support retry, target unwind and original fault reports');
assert.equal(run(module,read('tests/slc-policy.exe'),()=>{},{
  libraries:{'slc.dll':read('assets/slc.dll')},
}),42,'Wine policy defaults, query sizes, types and missing values');
assert.equal(run(module,read('tests/msvcrt-startup.exe'),()=>{},{
  commandLine:'"C:\\Program Files\\Graphics Test.exe" --cube dx11 --bench 3 ""',
  libraries:{'kernelbase.dll':read('assets/kernelbase.dll'),'ucrtbase.dll':read('assets/ucrtbase.dll')},
}),42,'MSVCRT narrow startup');
assert.equal(run(module,read('tests/ucrt-wide-unsigned.exe'),()=>{}, {libraries:{
  'kernelbase.dll':read('assets/kernelbase.dll'), 'ucrtbase.dll':read('assets/ucrtbase.dll'),
}}),42);
assert.equal(run(module,read('tests/ucrt-math.exe'),()=>{}, {libraries:{
  'kernelbase.dll':read('assets/kernelbase.dll'), 'ucrtbase.dll':read('assets/ucrtbase.dll'),
}}),42,'UCRT fused multiply-add, binary exponents and 64-bit rounding');
for (const [commandLine,status] of [['default',0xc0000602],['custom',0xc0000022],['terminate',0x2468ace0],['memory-exhaustion',0xc00001ad]]) {
  assert.equal(run(module,read('tests/kernelbase-failfast.exe'),()=>{},{
    commandLine,libraries:{'kernelbase.dll':read('assets/kernelbase.dll')},
  }),status);
}
console.log('KernelBase yields at the guest checkpoint and fail-fast bypasses the guest exception filter');
{
  const imagePath='C:\\Apps\\Fixture\\package-graph.exe';
  const packageFullName='Fixture.Package_1.2.3.4_x64__123456789abcd';
  const publisher='CN=Fixture Publisher';
  const {packageData}=prepareLaunch({path:imagePath,packageData:{
    executablePath:imagePath,packageFullName,packageFamilyName:'Fixture.Package_123456789abcd',
    applicationUserModelId:'Fixture.Package_123456789abcd!Main',
    packageResources:[{kind:1,bytes:'AQIDBA=='},null,null,null,null,null],
    applicationResources:[null,{kind:0,bytes:'BQYHCA=='},null,null,null,null],
    packagePublisher:publisher,globalizationFlags:2,packageDirectories:[
      {fullName:packageFullName,path:'C:\\Apps\\Fixture',flags:0x10,maxVersionTested:'000A000066720001',registrationStatus:0x400,isMsix:true,origin:3},
      {fullName:'Fixture.Framework_1.0.0.0_x64__123456789abcd',path:'D:\\Fixture Framework',publisher,flags:0x21,registrationStatus:1,isMsix:false},
      {fullName:'Fixture.Package_1.2.3.4_neutral_split.language-en_123456789abcd',
        path:'D:\\Fixture Language',publisher,flags:2},
    ],
  }});
  const program32=read('tests/wow64-package.exe');
  const path32='C:\\Apps\\Fixture\\wow64-package.exe';
  const full32=packageFullName.replace('_x64_','_x86_');
  const {packageData:registration32}=prepareLaunch({path:path32,packageData:{
    executablePath:path32,packageFullName:full32,packageFamilyName:'Fixture.Package_123456789abcd',
    applicationUserModelId:'Fixture.Package_123456789abcd!Main',packagePublisher:publisher,
    packageDirectories:[
      {fullName:full32,path:'C:\\Apps\\Fixture',flags:0x10},
      {fullName:'Fixture.Framework_1.0.0.0_x86__123456789abcd',path:'D:\\Fixture Framework',publisher,flags:0x21},
    ],
  }});
  for (const registration of [undefined,registration32]) {
    assert.equal(run(module,program32,()=>{},{imagePath:path32,libraries:wow64Libraries,packageData:registration}),
      registration ? 42 : 43,'wow64-package');
  }
  const program=read('tests/package-graph.exe');
  const libraries={'kernelbase.dll':read('assets/kernelbase.dll')};
  for (const registration of [undefined,packageData]) {
    const handles=new Set();
    assert.equal(run(module,program,()=>{},{imagePath,libraries,packageData:registration,registryProvider:true,request(q) {
      if (q.op==='libraryOpen') return {status:2};
      if (q.op==='registryOpen') {
        assert.equal(q.access,0x20019);
        const root=q.handle===0x80000001;
        if (!root && !handles.has(q.handle)) return {status:6};
        assert.equal(q.path,root ? '' : 'Control Panel\\International');
        const value=root ? 1 : 2;
        handles.add(value);
        return {status:0,values:[value]};
      }
      if (q.op==='registryClose') return {status:handles.delete(q.handle) ? 0 : 6};
      if (q.op===7) return {status:0,values:[q.timeout]};
      throw Error('Unexpected package-graph fixture operation: '+q.op);
    }}),42);
    assert.equal(handles.size,0);
  }
  console.log('Guest package identity, graph filters, and globalization properties match registered fields and scoped registry handles');
}
assert.equal(run(module, read('tests/rtl-capture-context.exe'), () => {}), 42);
console.log('Wine AMD64 RtlCaptureContext sees the live guest integer, segment, flags and FPU/SIMD state');
assert.equal(run(module, read('tests/rtl-virtual-unwind.exe'), () => {}), 42);
console.log('Wine NTDLL interprets AMD64 SEH metadata and epilogues into a guest CONTEXT');





const guiLibraries = Object.fromEntries(['user32.dll','gdi32.dll','kernelbase.dll'].map(name => [name,read('assets/' + name)]));
checkDwriteMetadata(run,module,read);
assert.equal(run(module, read('tests/gui-basics.exe'), () => {}, {libraries:guiLibraries}), 42);
console.log('Guest USER32 rectangle unions and menu item offsets passed');
assert.equal(run(module, read('tests/gdi-regions.exe'), () => {}, {libraries:guiLibraries}), 42);
console.log('Guest Wine GDI32 region geometry, RGNDATA serialization and handle recycling passed');
assert.equal(run(module, read('tests/gdi-clipping.exe'), () => {}, {libraries:guiLibraries}), 42);
console.log('Guest Wine GDI DC clipping constrains fills and scaled indexed blits; backing DPI scale is distinct from mapping');
{
  const [client,relation,visible]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([GUI_CLIENT_RECT,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_VISIBLE])');
  const frames=[];
  const surface={
    sizes:new Map([[23,16]]),
    call(hwnd,op,arg) {
      assert.equal(hwnd,23);
      if (op===client) {
        const width=frames.length===2 ? 1 : 2;
        this.sizes.set(hwnd,width*2*4);
        return {status:0,values:[width,2,0,0]};
      }
      assert.equal(op,relation);
      assert.equal(arg,visible);
      return {status:0,values:[0,1,0,0]};
    },
    present(hwnd,pixels) {
      assert.equal(hwnd,23);
      frames.push([pixels.length,...pixels.slice(0,3)]);
    },
  };
  const libraries={...guiLibraries,'opengl32.dll':read('tests/wgl-upload.dll')};
  assert.equal(run(module,read('tests/wgl-upload.exe'),()=>{},{libraries,surface}),42);
  assert.deepEqual(frames,[[16,255,64,1],[16,255,64,4],[8,255,64,5]]);
}
console.log('Software WGL swaps present new DIB uploads on persistent and borrowed window DCs');
assert.equal(run(module, read('tests/gdi-dc-state.exe'), () => {}, {libraries:guiLibraries}), 42);
console.log('Guest GDI saves and restores nested DC state and rejects invalid restore levels');
assert.equal(run(module, read('tests/gdi-logical-font.exe'), () => {}, {libraries:guiLibraries}), 42);
console.log('Guest GDI logical Unicode font requests and selected DC lifetimes passed');
{
  const font=read('tests/execute-metrics.ttf');
  const paths=[];
  let closes=0,fileBytes,position;
  const fontLibraries={...guiLibraries,'dwrite.dll':read('assets/dwrite.dll')};
  const installed=process.env.EXECUTE_TEST_WINDOWS_FONTS;
  const segoe=['segoeui.ttf','segoeuib.ttf'];
  const systemPaths=segoe.map(name=>'C:\\Windows\\Fonts\\'+name);
  const systemReads=[],linkedReads=[];
  const fixtures=['gdi-font-metrics','gdi-font-render'];
  if (installed) fixtures.push('gdi-font-installed');
  for (const fixture of fixtures)
    assert.equal(run(module,read(`tests/${fixture}.exe`),()=>{},{
    libraries:fontLibraries,hostFiles:true,
    request(q) {
      switch(q.op) {
        case 'fileOpen':
          if (q.directory) {
            assert.match(q.path,/^C:\\(?:Windows\\Fonts|Users\\[^\\]+\\AppData\\Local\\Microsoft\\Windows\\Fonts)\\?$/i);
            return {status:2,values:[]};
          }
          assert.equal(q.access,0x80100080); // Win32 CreateFile read access
          assert.equal(q.mode,3);
          position=0;
          if (q.path==='C:\\Windows\\Fonts\\malgun.ttf' && fixture==='gdi-font-render') {
            linkedReads.push(q.path);
            fileBytes=font;
            return {status:0,values:[0x40000001,fileBytes.length]};
          }
          if (systemPaths.includes(q.path)) {
            systemReads.push(q.path);
            if (fixture!=='gdi-font-installed') return {status:2,values:[]};
            fileBytes=readFileSync(join(installed,segoe[systemPaths.indexOf(q.path)]));
            return {status:0,values:[0x40000001,fileBytes.length]};
          }
          paths.push(q.path);
          if(q.path==='C:\\Fixture\\AbsentMetrics.ttf') return {status:2,values:[]};
          if(q.path==='C:\\Fixture\\BrokenMetrics.ttf') fileBytes=new Uint8Array(15);
          else {
            assert.equal(q.path,'C:\\Fixture\\ExecuteMetrics.ttf');
            fileBytes=font;
          }
          return {status:0,values:[0x40000001,fileBytes.length]};
        case 'fileGetSize':
          assert.equal(q.handle,0x40000001);
          return {status:0,values:[fileBytes.length,0]};
        case 'fileBeginRead': {
          assert.equal(q.handle,0x40000001);
          const start=position,length=Math.min(fileBytes.length-start,q.count);
          position+=length;
          return {status:0,values:[start,length]};
        }
        case 'fileRead':
          assert.equal(q.handle,0x40000001);
          assert.ok(q.offset+q.count<=position);
          new Uint8Array(q.buffer).set(fileBytes.subarray(q.offset,q.offset+q.count));
          return {status:0,values:[q.count]};
        case 'fileClose':
          assert.equal(q.handle,0x40000001);
          closes++;
          return {status:0};
        case 'libraryOpen': return {status:2};
        case 7: return {status:0,values:[q.timeout]};
        default: throw new Error('Unexpected read-only font op: '+q.op);
      }
    },
  }),42);
  assert.deepEqual(paths,['BrokenMetrics.ttf','AbsentMetrics.ttf','ExecuteMetrics.ttf',
    'ExecuteMetrics.ttf','ExecuteMetrics.ttf','ExecuteMetrics.ttf'].map(name=>'C:\\Fixture\\'+name));
  assert.deepEqual(systemReads,installed ? [...systemPaths,...systemPaths] : systemPaths);
  assert.deepEqual(linkedReads,['C:\\Windows\\Fonts\\malgun.ttf']);
  assert.equal(closes,installed ? 8 : 6);
  if (installed) console.log('GDI selected both installed Segoe UI weights through guest file reads');
}
console.log('Guest GDI metrics, clipped DIB glyph rendering, and retained DirectWrite glyph lookup passed');
assert.equal(run(module,read('tests/gdi-scaled-dib.exe'),()=>{},{
  libraries:{'gdi32.dll':read('assets/gdi32-scaled-backing-fixture.dll'),'kernelbase.dll':read('assets/kernelbase.dll')},
}),42);
console.log('Scaled DIB guest fixture verifies physical backing, overflow and signed storage order');

const guestWriteBytes = Uint8Array.of(0, 255, 28, 0);
let registryWriteCount = 0, fileWriteCount = 0, fileEofCount = 0;
const legacyWrites = [];
const providerWrites = read('tests/provider-writes.exe');
assert.ok(providerWrites.includes('api-ms-win-core-registry-l2-1-0.dll\0'));
assert.equal(run(module, providerWrites, () => {}, {
  libraries: { 'kernelbase.dll': read('assets/kernelbase.dll') },
  imagePath: 'C:\\Demo\\provider-writes.exe', cwd: 'C:\\Demo', hostFiles: true, registryProvider: true,
  request(q) {
    switch(q.op) {
      case 'registryOpen':
        if (q.handle===1 && q.path==='Nested') {
          assert.ok(q.create);
          assert.equal(q.access,2);
          return {status:0,values:[2,1]};
        }
        assert.equal(q.handle, 0x80000001);
        assert.match(q.path, /^Software/);
        if (q.create) {
          assert.ok(q.access===0x20019 || q.access===0x02000000);
          return {status:0,values:[1,2]};
        }
        assert.ok(q.access & 2);
        return { status: 0, values: [1] };
      case 'registryWrite':
        if (q.name==='') {
          legacyWrites.push([q.handle,q.type,...q.bytes]);
          return {status:q.handle===1 ? 5 : 0};
        }
        assert.equal(q.handle, 1); assert.equal(q.name, 'ExecuteProof'); assert.equal(q.type, 3);
        assert.deepEqual(q.bytes, guestWriteBytes); ++registryWriteCount;
        return { status: 0 };
      case 'registryQuery':
        assert.equal(registryWriteCount, 1);
        new Uint8Array(q.buffer).set(guestWriteBytes);
        return { status: 0, values: [3, 4] };
      case 'registryClose':
        if (q.handle===2) legacyWrites.push('closed');
        return {status:0};
      case 'fileClose': return { status: 0 };
      case 'fileOpen': assert.match(q.path, /execute-write-proof\.bin$/); return { status: 0, values: [0x40000001] };
      case 'fileAttributes':
        assert.ok(q.path==='C:\\Demo\\execute-write-proof.bin' || q.path==='C:\\Demo\\missing.bin');
        return {status:q.path.endsWith('missing.bin') ? 0x80070002 : 0x80};
      case 'fileGetPosition': assert.equal(q.handle, 0x40000001); return {status:0, values:[4,0]};
      case 'fileSetEof': assert.equal(q.handle, 0x40000001); assert.equal(q.length, 4); ++fileEofCount; return {status:0};
      case 'fileWrite': assert.deepEqual(q.bytes, guestWriteBytes); ++fileWriteCount; return { status: 0, values: [4] };
      case 'libraryOpen': return { status: 2 };
      case 7: return { status: 0, values: [q.timeout] };
      default: throw new Error('Unexpected host write fixture call: '+q.op);
    }
  },
}), 42);
assert.equal(registryWriteCount, 1);
assert.deepEqual(legacyWrites,[
  [2,1,0,0xac,0x7a,0,0,0],'closed',[1,1,0,0],
  [2,1,97,0,98,0,99,0,0,0],'closed',
]);
assert.equal(fileWriteCount, 1);
assert.equal(fileEofCount, 1);
console.log('Guest PE routes filesystem writes and registry value writes to the host adapters');
const sysinfo = read('tests/system-information.exe');
const nativeNtdll = read('tests/native-ntdll.dll');
const fixtureLocale = new Uint8Array(64);
for(const off of [0,16,20,24,28]) fixtureLocale[off] = 32;
const fixtureCodePage = id => {
  const data=new Uint8Array(1024);
  const words=new DataView(data.buffer);
  words.setUint16(0,13,true);
  words.setUint16(2,id,true);
  words.setUint16(4,1,true);
  words.setUint16(26,300,true);
  return data;
};
let activeFixture;
const nativeNtdllPath = 'C:\\Windows\\System32\\ntdll.dll';
for (const fixture of ['kernel32-pseudo-handles', 'api-set-pseudo-handles']) {
  assert.equal(run(module, read('tests/' + fixture + '.exe'), () => {}, {
    commandLine: 'N',
    filesystemFirst: ['ntdll.dll'],
    request(message) {
      if (message.op === 'libraryOpen') {
        if (message.name !== 'ntdll.dll') return {status: 2};
        new Uint16Array(message.pathBuffer).set(Uint16Array.from(nativeNtdllPath, c => c.charCodeAt(0)));
        return {status: 0, values: [1, nativeNtdll.length, nativeNtdllPath.length]};
      }
      if (message.op === 'libraryRead') {
        new Uint8Array(message.buffer).set(nativeNtdll.subarray(message.offset, message.offset+message.count));
        return {status: 0, values: [message.count]};
      }
      if (message.op === 'libraryClose') return {status: 0};
      if (message.op === 7) return {status: 0, values: [message.timeout]};
      throw Error('Unexpected pseudo-handle fixture request '+message.op);
    },
  }), 42, fixture);
}
console.log('Kernel32 direct and API-set pseudo-handles identify the actual guest process and thread');
let nativeRegistryWrites = 0;
assert.equal(run(module, read('tests/registry-native-write.exe'), () => {}, {
  filesystemFirst:['ntdll.dll'],
  registryProvider: true,
  request(message) {
    switch (message.op) {
      case 'libraryOpen':
        if (message.name !== 'ntdll.dll') return { status: 2 };
        new Uint16Array(message.pathBuffer).set(Uint16Array.from(nativeNtdllPath, c => c.charCodeAt(0)));
        return { status: 0, values: [1, nativeNtdll.length, nativeNtdllPath.length] };
      case 'libraryRead':
        new Uint8Array(message.buffer).set(nativeNtdll.subarray(message.offset, message.offset+message.count));
        return { status: 0, values: [message.count] };
      case 'libraryClose': return { status: 0 };
      case 'registryOpen':
        assert.equal(message.handle, 0x80000002);
        assert.equal(message.path, 'Software\\ExecuteRegistryNativeFixture');
        assert.equal(message.access, 2);
        return { status: 0, values: [42] };
      case 'registryWrite':
        assert.equal(message.handle, 42);
        assert.equal(message.name, 'NativeValue');
        assert.equal(message.type, 3);
        assert.deepEqual(message.bytes, guestWriteBytes);
        ++nativeRegistryWrites;
        return { status: 0 };
      case 'registryClose': return { status: 0 };
      case 7: return { status: 0, values: [message.timeout] };
      default: throw Error('Unexpected native fixture request '+message.op);
    }
  },
}), 42);
assert.equal(nativeRegistryWrites, 1);
console.log('Native NtSetValueKey writes through a tagged guest registry handle');
let zwRegistryOpen = false;
assert.equal(run(module, read('tests/registry-native-read.exe'), () => {}, {
  registryProvider: true,
  request(message) {
    switch (message.op) {
      case 'registryOpen':
        assert.equal(message.handle, 0x80000002);
        assert.equal(message.path, 'Software\\ExecuteRegistryReadFixture');
        assert.equal(message.access, 9);
        zwRegistryOpen = true;
        return {status: 0, values: [42]};
      case 'registryQuery':
        if (!zwRegistryOpen) return {status: 6};
        assert.equal(message.handle, 42);
        assert.equal(message.name, 'Value');
        if (message.buffer) {
          assert.ok(message.capacity >= 4);
          new Uint8Array(message.buffer).set([0x21, 0x43, 0x65, 0x87]);
        }
        return {status: 0, values: [4, 4]};
      case 'registryEnumKey': {
        assert.equal(message.handle, 42);
        assert.equal(message.infoClass, 0);
        if (message.index) return {status: 259};
        const data = new DataView(message.buffer);
        data.setUint32(12, 10, true);
        for (let i = 0; i < 5; i++) data.setUint16(16 + i * 2, 'Child'.charCodeAt(i), true);
        return {status: 0, values: [26]};
      }
      case 'registryClose':
        assert.equal(message.handle, 42);
        zwRegistryOpen = false;
        return {status: 0};
      case 7: return {status: 0, values: [message.timeout]};
      default: throw Error('Unexpected Zw registry fixture request ' + message.op);
    }
  }
}), 42);
assert.equal(zwRegistryOpen, false);
console.log('Zw aliases query and enumerate the same guest registry handles as Nt');
const attachProbe = read('tests/csr-attach.exe');
const attachProbeOptions = { filesystemFirst:['ntdll.dll'], libraries: {'csr-attach.dll':read('tests/csr-attach.dll')},
  request(message) {
    if (message.op === 'libraryOpen' && message.name === 'ntdll.dll') {
      new Uint16Array(message.pathBuffer).set(Uint16Array.from(nativeNtdllPath, c => c.charCodeAt(0)));
      return {status:0,values:[1,nativeNtdll.length,nativeNtdllPath.length]};
    }
    if (message.op === 'libraryRead') {
      new Uint8Array(message.buffer).set(nativeNtdll.subarray(message.offset,message.offset+message.count));
      return {status:0,values:[message.count]};
    }
    if (message.op === 'libraryClose') return {status:0};
    if (message.op === 7) return {status:0,values:[message.timeout]};
    return {status:2};
  }
};
assert.throws(() => run(module, attachProbe, () => {}, {...attachProbeOptions,commandLine:'U'}),
  /DLL_PROCESS_ATTACH failed.*Windows USER session.*CsrClientConnectToServer/);
assert.throws(() => run(module, attachProbe, () => {}, {...attachProbeOptions,commandLine:'F'}),
  error => /DLL_PROCESS_ATTACH failed/.test(error.message) && !/Windows USER session/.test(error.message));
assert.equal(run(module, attachProbe, () => {}, {...attachProbeOptions,commandLine:'T'}), 42);
console.log('Unsupported native USER attach reports its guest subsystem without changing status');
let guestRegistryKeyOpen=false;
const nativeObjectServer = new WebAssembly.Instance(
  new WebAssembly.Module(read('assets/process-server.wasm')), {transport:{keysChanged(){},wake(){}}}).exports;
const [publishSection,duplicateHandle]=runInNewContext(read('assets/process-services.js').toString()+
  '\n([RPC_SECTION_PUBLISH,RPC_DUP_HANDLE])');
const guestSections=new Map();
const nativeObjectCommands=runInNewContext(read('assets/process-services.js').toString()+
  '\n([RPC_EVENT_CREATE,RPC_EVENT_CHANGE,RPC_NATIVE_OBJECT_CLOSE,RPC_OBJECT_WAIT,RPC_DUP_PROCESS_SELF,RPC_OPEN_BASE_DIRECTORY,RPC_RELEASE_MUTANT,RPC_RELEASE_SEMAPHORE])');
const nativeObjectResult=()=>Array.from(new Uint32Array(nativeObjectServer.memory.buffer,nativeObjectServer.result(),4));
assert.equal(nativeObjectServer.create(0),0);
const [,,nativeObjectPid,nativeObjectTid]=nativeObjectResult();
{
  const [open,query,close]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_OPEN_PROCESS,RPC_QUERY_PROCESS_MACHINE,RPC_NATIVE_OBJECT_CLOSE])');
  assert.equal(nativeObjectServer.call(nativeObjectTid,query,0xffffffff,0),0);
  assert.deepEqual(nativeObjectResult().slice(0,2),[0,0x8664]);
  assert.equal(nativeObjectServer.create(0,0x014c),0);
  const [,,compatPid,compatTid]=nativeObjectResult();
  assert.equal(nativeObjectServer.call(compatTid,query,0xffffffff,0),0);
  assert.deepEqual(nativeObjectResult().slice(0,2),[0x014c,0x8664]);
  assert.equal(nativeObjectServer.call(nativeObjectTid,open,compatPid,0x1000),0);
  const [handle]=nativeObjectResult();
  assert.equal(nativeObjectServer.call(nativeObjectTid,query,handle,0),0);
  assert.deepEqual(nativeObjectResult().slice(0,2),[0x014c,0x8664]);
  assert.equal(nativeObjectServer.call(nativeObjectTid,close,handle,0),0);
  // A 32-bit process can hold a display request while a 64-bit process
  // requests system power. Only the latter survives the first process.
  const power=runInNewContext(read('assets/process-services.js').toString()+'\nRPC_EXECUTION_STATE');
  const execution=(tid,flags=0)=>{
    assert.equal(nativeObjectServer.call(tid,power,0,flags),0);
    return nativeObjectResult()[0];
  };
  assert.equal(execution(nativeObjectTid,0x80000001),0x80000000);
  assert.equal(execution(compatTid,0x80000042),0x80000000);
  assert.equal(execution(compatTid,1),0x80000042);
  assert.equal(execution(nativeObjectTid),7);
  nativeObjectServer.finishProcess(compatPid,42);
  assert.equal(execution(nativeObjectTid),5);
  assert.equal(execution(nativeObjectTid,0x80000000),0x80000001);
  assert.equal(execution(nativeObjectTid),4);
}
assert.equal(run(module, sysinfo, () => {}, { imagePath:'D:\\Apps\\Fixture.exe', registryProvider:true, filesystemFirst:['ntdll.dll'], request(message) {
  if (message.op==='nativeSyncObject') {
    const name=new Uint16Array(nativeObjectServer.memory.buffer,nativeObjectServer.mutantNameBuffer(),message.name.length);
    for(let i=0;i<name.length;i++) name[i]=message.name.charCodeAt(i);
    const status=message.kind===0 ? nativeObjectServer.createMutant(nativeObjectTid,message.root,message.access,message.flags,message.initial,name.length)
      : message.kind===1 ? nativeObjectServer.openSemaphore(nativeObjectTid,message.root,message.access,message.flags,name.length)
      : nativeObjectServer.createSemaphore(nativeObjectTid,message.root,message.access,message.flags,message.initial,message.max,name.length);
    return {status,values:nativeObjectResult()};
  }
  if (message.op===publishSection) {
    if (message.bytes) {
      assert.ok(message.bytes.buffer instanceof SharedArrayBuffer);
      // Handle zero retires backing pages after the final view closes.
      if (message.handle) guestSections.set(message.handle,message.bytes);
    } else guestSections.delete(message.handle);
    return {status:0,values:[]};
  }
  if (message.op==='nativeWaitMultiple') {
    const {objects,all,alertable,timeout}=message;
    assert.equal(objects.length,1);
    assert.equal(timeout,0n);
    new Uint32Array(nativeObjectServer.memory.buffer,nativeObjectServer.multipleWaitHandles(),objects.length).set(objects);
    return {status:nativeObjectServer.waitMultiple(nativeObjectTid,objects.length,all,alertable,timeout)};
  }
  if (message.op===duplicateHandle) {
    const status=nativeObjectServer.duplicateObject(nativeObjectTid,message.from,message.handle,
      message.to,message.access,message.attributes,message.flags);
    return {status,values:nativeObjectResult()};
  }
  if (nativeObjectCommands.includes(message.op)) {
    const status=nativeObjectServer.call(nativeObjectTid,message.op,message.handle,message.timeout);
    return { status, values:nativeObjectResult() };
  }
  switch (message.op) {
    case 'libraryOpen':
      const nls = message.name === 'C:\\Windows\\System32\\locale.nls';
      const caseMap = message.name === 'C:\\Windows\\System32\\l_intl.nls';
      const codePage = /^C:\\Windows\\System32\\c_(1252|437)\.nls$/.exec(message.name);
      if (message.name === 'systemprobe.dll') throw Error('System-only load searched a bare DLL name');
      const restricted = message.name === 'c:\\windows\\system32\\systemprobe.dll';
      if (message.name !== 'ntdll.dll' && !nls && !caseMap && !codePage && !restricted) return { status: 2 };
      activeFixture = codePage ? fixtureCodePage(Number(codePage[1]))
        : caseMap ? Uint8Array.of(1,0,1,0,0,0,0,0,0,0)
        : nls ? fixtureLocale : nativeNtdll;
      const path = message.name==='ntdll.dll' ? nativeNtdllPath : message.name;
      new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,char=>char.charCodeAt(0)));
      return { status: 0, values: [1, activeFixture.length, path.length] };
    case 'libraryRead':
      new Uint8Array(message.buffer).set(activeFixture.subarray(message.offset, message.offset + message.count));
      return { status: 0, values: [message.count] };
    case 'libraryClose': return { status: 0 };
    case 'registryOpen':
      assert.equal(message.handle,0x80000002);
      assert.equal(message.path,'Software\\ExecuteProbe');
      if(message.access!==0x20019) return {status:5};
      guestRegistryKeyOpen=true;
      return {status:0,values:[1]};
    case 'registryQuery':
      assert.equal(message.handle,1);
      assert.equal(message.name,'Sample');
      if(!guestRegistryKeyOpen) return {status:6};
      if(!message.buffer) return {status:0,values:[4,4]};
      new DataView(message.buffer).setUint32(0,0x87654321,true);
      return {status:0,values:[4,4]};
    case 'registryClose':
      assert.equal(message.handle,1);
      guestRegistryKeyOpen=false;
      return {status:0};
    case 7: return { status: 0, values: [message.timeout] }; // process termination
    default: throw Error('Unexpected fixture operation: ' + message.op);
  }
} }), 42);
assert.equal(guestSections.size,0);
nativeObjectServer.finishProcess(nativeObjectPid,42);
console.log('Native ntdll system-information and unnamed events resolve to sandboxed guest services');
const exe = read('tests/hello.exe');
const libraries = { 'support.dll': read('tests/support.dll') };
let output = '';
const write = chunk => { output += Buffer.from(chunk).toString(); };
assert.equal(run(module, exe, write, { libraries, commandLine: 'C:\\hello.exe 테스트' }), 42);
assert.equal(output, 'Hello from process.wasm!\n');
assert.throws(() => run(module, exe, write), /Missing dependency support\.dll/);
assert.throws(() => run(module, exe, write, { libraries, commandLine: '' }), /DLL_PROCESS_ATTACH failed/);
assert.throws(() => run(module, exe, write, { libraries, commandLine: '!' }), /Guest access violation.*access 2/);
assert.throws(() => run(module, exe, write, { libraries, commandLine: '?' }), /Guest access violation.*access 1/);
assert.throws(() => run(module, exe, write, { libraries, commandLine: '#' }), /Guest access violation.*access 1/);
assert.equal(run(module, exe, write, { libraries, commandLine: '@' }), 17);
assert.throws(() => run(module, exe, write, { libraries, commandLine: '>' }),
  standalone
    ? /Guest callback support\.dll\+0x[0-9a-f]+ .*Pulmu event 4 at support\.dll\+0x[0-9a-f]+/
    : /Guest callback support\.dll\+0x[0-9a-f]+ .*kwemu event [0-9]+ at support\.dll\+0x[0-9a-f]+/);

const invalidSection = Buffer.from(exe);
const nt = invalidSection.readUInt32LE(60);
assert.ok(exe.readUInt32LE(nt+24+56) > 2*1024*1024, 'Exercise a PE image larger than 2 MiB');
const sections = nt + 24 + invalidSection.readUInt16LE(nt + 20);
invalidSection.writeUInt32LE(0, sections + 12); // Overlaps the mapped header.
assert.throws(() => run(module, invalidSection, write, { libraries }), /Invalid or unsupported image sections/);
// Only modify initialized metadata in the test images.
function directoryOffset(image, index, length) {
  const nt = image.readUInt32LE(60);
  const address = image.readUInt32LE(nt+24+112+index*8);
  const first = nt+24+image.readUInt16LE(nt+20);
  for (let n=0; n<image.readUInt16LE(nt+6); n++) {
    const section = first + n*40;
    const rva = image.readUInt32LE(section+12), rawSize = image.readUInt32LE(section+16);
    if (address>=rva && address+length<=rva+rawSize)
      return image.readUInt32LE(section+20) + address-rva;
  }
  assert.fail("Expected an initialized directory at index " + index);
}
const emptyExports = Buffer.from(libraries['support.dll']);
const directory = directoryOffset(emptyExports, 0, 40);
emptyExports.fill(0, directory+20, directory+40); // Counts and pointers.
const emptyProvider = {libraries:{'support.dll':emptyExports}};
assert.throws(() => run(module, exe, write, emptyProvider), /Missing export .* in support\.dll/i);
emptyExports.writeUInt32LE(1,directory+20); // A nonempty table requires a valid RVA.
assert.throws(() => run(module, exe, write, emptyProvider), /Invalid image RVA/);
const badExport = Buffer.from(libraries['support.dll']);
const name = badExport.indexOf('runtime_ready\0');
assert.ok(name >= 0);
badExport[name] = 0x58;
const packageLaunch = {
  imagePath: 'C:\\Apps\\hello.exe',
  packageData: {executablePath:'C:\\Apps\\hello.exe'},
  libraries: {'support.dll':badExport},
};
// DllMain exits before the missing import is called. On the normal entry
// path the first call must identify both the provider and the importer.
assert.equal(run(module,exe,write,{...packageLaunch,commandLine:'@'}),17);
assert.throws(() => run(module,exe,write,packageLaunch), error =>
  error.ntstatus === 0xc0000139 &&
  /Missing export runtime_ready in support\.dll.*imported by .*hello\.exe/i.test(error.message));
assert.throws(() => run(module, exe, write, { libraries: {'support.dll': badExport} }), /Missing export runtime_ready in support\.dll.*loaded from .*support\.dll.*imported by .*\.exe/i);
assert.equal(output, 'Hello from process.wasm!\n');
let order = '';
const chain = {'support.dll': read('tests/parent.dll'), 'leaf.dll': read('tests/leaf.dll')};
assert.equal(run(module, exe, c => { order += Buffer.from(c).toString(); }, {libraries: chain}), 42);
assert.equal(order, 'leaf attach\nparent attach\nHello from process.wasm!\nparent detach\nleaf detach\n');
// Exercise the production memory declaration, then emulate an engine under a smaller budget.
assert.equal(run(module, exe, () => {}, {libraries, commandLine:'+'}), 42);
const limitedWasm = Object.create(WebAssembly);
limitedWasm.Memory = class extends WebAssembly.Memory {
  constructor(descriptor) { super({...descriptor, maximum:1024n}); }
};
const limitedRun = runInNewContext(runtime,
  {WebAssembly:limitedWasm, Uint8Array, crypto, performance});
assert.equal(limitedRun(module, exe, () => {}, {libraries, commandLine:'-'}), 42);
const apiSetLibraries = {
  "combase.dll": read("tests/combase-fixture.dll"),
  "api-set-forward.dll": read("tests/api-set-forward.dll"),
};
for (const name of ["api-set-eager", "api-set-delay"]) {
  assert.equal(run(module, read(`tests/${name}.exe`), () => {}, { libraries: apiSetLibraries }), 42);
}
assert.throws(() => run(module, read("tests/api-set-eager.exe"), () => {}, {
  libraries: { "api-set-forward.dll": apiSetLibraries["api-set-forward.dll"] },
}), /Missing dependency combase\.dll/);
console.log("Wine API Set: eager and delayed imports, forwarder, and LoadLibrary/PEB lookup passed");
const schema = read("tests/api-set-override.bin");
assert.ok(schema.length > 128 * 1024);
const overrideLibraries = {
  "api-set-forward.dll": read("tests/schema-forwarder-fixture.dll"),
  "schema-default.dll": apiSetLibraries["combase.dll"],
  "schema-importer.dll": read("tests/schema-importer.dll"),
  "schema-forward.dll": read("tests/schema-forward.dll"),
  "ext-ms-onecore-appchromeapi-l1-1-0.dll": apiSetLibraries["combase.dll"],
  "ext-ms-execute-empty-l1-1-0.dll": apiSetLibraries["combase.dll"],
};
for (const mode of ["eager", "delay"]) {
  const name = "api-set-override-" + mode + ".exe";
  assert.equal(run(module, read("tests/" + name), () => {}, {
    libraries: overrideLibraries, apiSetSchema: schema, imagePath: "C:\\apps\\" + name,
  }), 42);
}
const valid = { libraries: apiSetLibraries };
for (const corrupt of [
  s => s.writeUInt32LE(4, 0), // Wrong format.
  s => s.writeUInt32LE(s.length + 1, 4), // Out-of-bounds section.
  s => s.writeUInt32LE(0xffffffff, 12), // Bogus entry count.
  s => s.writeUInt32LE(1, 16), // Unaligned entry table.
  s => s.writeUInt32LE(0xffffffff, s.readUInt32LE(20) + 4), // Out-of-bounds hash index.
  s => s.writeUInt32LE(0xffffffff, s.readUInt32LE(16) + 16), // Bad value table.
  s => s.writeUInt32LE(0xffffffff, s.readUInt32LE(s.readUInt32LE(16) + 16) + 12), // Bad target.
  s => s.writeUInt16LE(0, s.readUInt32LE(s.readUInt32LE(16) + 4)), // Embedded NUL.
]) {
  const invalid = Buffer.from(schema);
  corrupt(invalid);
  assert.throws(() => run(module, exe, () => {}, { ...valid, apiSetSchema: invalid }), /Invalid API set schema/);
}
assert.throws(() => run(module, exe, () => {}, { ...valid, apiSetSchema: new Uint8Array(1024*1024+1) }),
  /Invalid API set schema/);
console.log("Host API-set replacement, startup/delayed importer targets, forwarders and malformed input passed");
const flsExe = read('tests/kernel32-fls.exe');
assert.equal(run(module, flsExe, () => {}, {commandLine:"!"}),42);
if (process.env.EXECUTE_PINNED_NTDLL_PE) {
  const ntdll=readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
  const path="C:\\ExecuteWineGui\\ntdll.dll";
  let opened=false;
  assert.equal(run(module,flsExe,()=>{}, {commandLine:"!",request(message) {
    switch (message.op) {
      case "libraryOpen":
        if (message.name!=="ntdll.dll") return {status:2};
        opened=true;
        new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
        return {status:0,values:[1,ntdll.length,path.length]};
      case "libraryRead":
        new Uint8Array(message.buffer).set(ntdll.subarray(message.offset,message.offset+message.count));
        return {status:0,values:[message.count]};
      case "libraryClose": return {status:0};
      case 7: return {status:0,values:[message.timeout]};
      default: throw Error("Unexpected kernel32 FLS fixture request "+message.op);
    }
  }}),42);
  assert.ok(opened, "kernel32 FLS should be tested against loaded pinned Wine NTDLL");
}
console.log("Kernel32 FLS wrappers preserve Wine storage, callbacks and Win32 LastError semantics");
const charNextLibraries=Object.fromEntries(["user32.dll","gdi32.dll","kernelbase.dll"].map(
  name=>[name,read("assets/"+name)]));
const charNext=read("tests/user32-char-next.exe");
assert.equal(run(module,charNext,()=>{},{libraries:charNextLibraries}),42);
assert.throws(()=>run(module,charNext,()=>{},{libraries:charNextLibraries,commandLine:"!"}),
  /Guest access violation at 0x0/);
console.log("Wine USER32 CharNextW advances a single UTF-16 code unit, preserves NUL and faults on an invalid pointer");
assert.equal(run(module,read("tests/user32-char-upper.exe"),()=>{},{libraries:charNextLibraries}),42);
console.log("Wine USER32 Unicode casing and OEM conversions handle DBCS, aliasing, counted buffers and errors");
const tlsExe = read('tests/static-tls.exe');
const tlsDll = read('tests/static-tls.dll');
let tlsOutput = '';
const tlsOptions = {libraries: {'static-tls.dll': tlsDll}, commandLine: '!'};
assert.equal(run(module, tlsExe, c => { tlsOutput += Buffer.from(c); }, tlsOptions), 42);
assert.equal(tlsOutput, 'DLL TLS callback\nDllMain after TLS\nEXE TLS callback\nTLS verified\n');
const invalidTls = Buffer.from(tlsExe);
const tlsDirectory = invalidTls.readUInt32LE(60)+24+112+9*8;
invalidTls.writeUInt32LE(8,tlsDirectory+4);
assert.throws(() => run(module, invalidTls, () => {}, tlsOptions), /Incomplete AMD64 TLS directory/);
const tlsRaw = directoryOffset(tlsExe, 9, 40);
const invalidTlsIndex = Buffer.from(tlsExe);
invalidTlsIndex.writeBigUInt64LE(1n,tlsRaw+16);
assert.throws(() => run(module, invalidTlsIndex, () => {}, tlsOptions), /TLS address outside image/);
const invalidTlsTemplate = Buffer.from(tlsExe);
invalidTlsTemplate.writeUInt32LE(0xffffffff,tlsRaw+32);
assert.throws(() => run(module, invalidTlsTemplate, () => {}, tlsOptions), /Invalid TLS template size/);

console.log('AMD64 process startup and loader checks passed');
checkDelayImports(run, module, read);
checkWin32uDispatch(run, module, read);
checkWin32uInput(run, module, read);
checkThreadInput(read);
checkWindowStyle(run, module, read);
checkWindowIdentity(run, module, read);
checkWindowProperties(run, module, read);
checkWindowMonitor(run, module, read);
checkDialogControlText(run, module, read);
checkClipboardFormats(run, module, read);

// Exercise Wine queue ordering and the transition from a blocked thread to
// hardware input. Nothing here uses the display worker or its canvas.
const wakeups=[];
let keyGeneration=0;
const gui=new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
  {transport:{keysChanged(){ ++keyGeneration; },wake:(tid,status)=>wakeups.push([tid,status])}}).exports;
const commands=runInNewContext(read('assets/process-services.js').toString()+
  '\n({GUI_INVALIDATE,GUI_BEGIN_PAINT,GUI_CLOSE,GUI_ACTIVATE,GUI_POST_QUIT,GUI_RELEASE_WINDOW,GUI_RESIZE,GUI_CLIENT_RECT,GUI_CREATE_CHILD,GUI_SET_OWNER,GUI_GET_OWNER,GUI_DWM_FRAME_BOUNDS,GUI_DWM_CAPTION_COLOR,GUI_DWM_TEXT_COLOR,GUI_DWM_BORDER_COLOR,GUI_DWM_CORNER_PREFERENCE,GUI_GET_WINDOW_BAND,GUI_IS_WINDOW,GUI_BEGIN_WINDOW_DESTROY,GUI_IS_WINDOW_IN_DESTROY,GUI_DCOMP_TARGET,GUI_DCOMP_SOURCE,GUI_DWM_EXTEND_FRAME,GUI_DWM_DARK_MODE,GUI_DWM_GET_SETTING,GUI_DWM_GET_CHROME,GUI_DWM_DISABLE_TRANSITIONS,GUI_DWM_NONCLIENT_RTL,GUI_DWM_DISALLOW_PEEK,GUI_DWM_EXCLUDED_FROM_PEEK,GUI_DWM_COMPOSITION_TIMING,GUI_DWM_CLOAK,GUI_WINDOW_STYLE,DWM_CHROME_CAPTION_BUTTONS,DWM_CHROME_VISIBLE_BORDER})');
const result=()=>Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
// The object server, not the host OS, owns handles and wakes waiting threads.
{
  const [createEvent,changeEvent,closeEvent,waitOne,newThread]=runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([RPC_EVENT_CREATE,RPC_EVENT_CHANGE,RPC_NATIVE_OBJECT_CLOSE,RPC_OBJECT_WAIT,RPC_THREAD_CREATE])');
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(gui.call(tid,createEvent,0x00100002,1),0);
  const [event]=result();
  assert.equal(gui.call(tid,newThread,0,0),0);
  const [,signaler]=result();
  assert.equal(gui.create(0),0);
  const [,,otherPid,otherTid]=result();
  assert.equal(gui.call(otherTid,changeEvent,event,1)>>>0,0xc0000008);
  assert.equal(gui.call(tid,waitOne,event,0xffffffff),0x103);
  assert.equal(gui.call(signaler,changeEvent,event,1),0);
  assert.deepEqual(wakeups.pop(),[tid,0]);
  assert.equal(gui.call(tid,closeEvent,event,0),0);
  gui.finishProcess(otherPid,0);
  gui.finishProcess(pid,0);
}
{
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  function registerClass(name,proc) {
    new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
      .set(Array.from(name,c=>c.charCodeAt(0)));
    return gui.registerClass(tid,name.length,proc);
  }
  const atomByClass = new Map();
  let released;
  assert.equal(run(module,read('tests/window-destroy.exe'),()=>{},{
    libraries:guiLibraries,
    surface:{
      registerClass(name,proc) {
        const atom=registerClass(name,proc);
        atomByClass.set(name,atom);
        return atom;
      },
      open(title,width,height,cls,menu,style,exStyle,owner,x,y) {
        const hwnd=gui.openWindow(tid,width,height,0,atomByClass.get(cls),style,exStyle,owner,x,y);
        if (released) assert.equal(hwnd&0xffff,released&0xffff,'test reuses the same USER slot');
        return hwnd;
      },
      call(hwnd,op,arg) {
        const ok=gui.windowCommand(tid,hwnd,op,arg);
        if (op===commands.GUI_BEGIN_WINDOW_DESTROY || (op===commands.GUI_IS_WINDOW_IN_DESTROY && ok))
          assert.equal(gui.windowCommand(tid,hwnd,commands.GUI_IS_WINDOW,0),1);
        if (op===commands.GUI_RELEASE_WINDOW) {
          assert.ok(ok);
          released=hwnd;
        }
        return {status:ok?0:1,values:result()};
      },
    }
  }),42);
  assert.ok(released);
  gui.finishProcess(pid,0);
}
console.log('IsWindowInDestroy API-set query tracks both destruction callbacks and rejects unrelated and stale HWNDs');
// Shared visuals use a process-owned, typed NT object, not HWNDs or events.
{
  const [createShare,queryShare,duplicateShare,closeShare,makeEvent,makeSurface,surfaceKey]=runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([GUI_DCOMP_CREATE_SHARED,RPC_DCOMP_QUERY_SHARED,RPC_DUP_LOCAL_OBJECT,RPC_NATIVE_OBJECT_CLOSE,RPC_EVENT_CREATE,RPC_COMPOSITION_SURFACE_CREATE,GUI_DCOMP_SURFACE_KEY])');
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(gui.windowCommand(tid,0,createShare,0),1);
  const [status,handle]=result();
  assert.equal(status,0);
  assert.ok(handle);
  assert.equal(gui.call(tid,makeEvent,0x00100002,1),0);
  const [event]=result();
  assert.equal(gui.call(tid,queryShare,event,0)>>>0,0xc00000bb);
  assert.equal(gui.call(tid,makeSurface,3,0),0);
  const [surface]=result();
  assert.equal(gui.call(tid,duplicateShare,surface,0),0);
  const [alias]=result();
  assert.equal(gui.call(tid,queryShare,alias,0),0);
  assert.deepEqual(result().slice(0,2),[3,2]);
  assert.equal(gui.windowCommand(tid,surface,surfaceKey,2),1);
  const [keyStatus,key]=result();
  assert.equal(keyStatus,0);
  assert.ok(key);
  assert.equal(gui.call(tid,closeShare,surface,0),0);
  assert.equal(gui.windowCommand(tid,alias,surfaceKey,1),1);
  assert.deepEqual(result().slice(0,2),[0,key]);
  assert.equal(gui.call(tid,closeShare,alias,0),0);
  assert.equal(gui.call(tid,makeSurface,1,0),0);
  const [readOnly]=result();
  assert.equal(gui.windowCommand(tid,readOnly,surfaceKey,1),1);
  assert.equal(result()[0],0);
  assert.notEqual(result()[1],key);
  assert.equal(gui.windowCommand(tid,readOnly,surfaceKey,2),1);
  assert.equal(result()[0]>>>0,0xc0000022);
  assert.equal(gui.call(tid,closeShare,readOnly,0),0);
  assert.equal(gui.call(tid,queryShare,handle,0),0);
  assert.deepEqual(result().slice(0,2),[1,1]);
  assert.equal(gui.call(tid,duplicateShare,handle,0),0);
  const [copy]=result();
  assert.ok(copy && copy!==handle);
  assert.equal(gui.create(0),0);
  const [,,foreignPid,foreignTid]=result();
  assert.equal(gui.call(foreignTid,queryShare,handle,0)>>>0,0xc0000008);
  assert.equal(gui.call(tid,closeShare,handle,0),0);
  assert.equal(gui.call(tid,queryShare,handle,0)>>>0,0xc0000008);
  assert.equal(gui.call(tid,queryShare,copy,0),0);
  assert.deepEqual(result().slice(0,2),[1,1]);
  assert.equal(gui.call(tid,closeShare,copy,0),0);
  assert.equal(gui.call(tid,closeShare,copy,0)>>>0,0xc0000008);
  gui.finishProcess(foreignPid,0);
  gui.finishProcess(pid,0);
}
// Shared target retention also works for an Event, preserving its original
// access and identity without exporting a general handle duplication service.
{
  const [retain,makeEvent,eventState,close,makeProcessHandle]=runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([GUI_DCOMP_RETAIN_SHARED_TARGET,RPC_EVENT_CREATE,RPC_EVENT_CHANGE,RPC_NATIVE_OBJECT_CLOSE,RPC_DUP_PROCESS_SELF])');
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(gui.call(tid,makeEvent,2,1),0); // EVENT_MODIFY_STATE, manual reset
  const [event]=result();
  assert.equal(gui.windowCommand(tid,event,retain,0),1);
  const [status,duplicate]=result();
  assert.equal(status,0);
  assert.ok(duplicate && duplicate!==event);
  assert.deepEqual(result().slice(2),[0,0]);
  assert.equal(gui.call(tid,eventState,event,1),0);
  assert.equal(gui.call(tid,eventState,duplicate,0),0);
  assert.equal(result()[0],1,'the duplicate sees the same event signal state');
  assert.equal(gui.create(0),0);
  const [,,foreignPid,foreignTid]=result();
  assert.equal(gui.windowCommand(foreignTid,event,retain,0),1);
  assert.deepEqual(result().slice(0,2),[0xc0000008,0]);
  assert.equal(gui.call(tid,close,event,0),0);
  assert.equal(gui.call(tid,eventState,duplicate,1),0);
  assert.equal(gui.call(tid,close,duplicate,0),0);
  assert.equal(gui.windowCommand(tid,event,retain,0),1);
  assert.deepEqual(result().slice(0,2),[0xc0000008,0]);
  assert.equal(gui.call(tid,makeProcessHandle,0,0),0);
  const [process]=result();
  assert.equal(gui.windowCommand(tid,process,retain,0),1);
  assert.deepEqual(result().slice(0,2),[0xc00000bb,0]);
  assert.equal(gui.call(tid,close,process,0),0);
  gui.finishProcess(foreignPid,0);
  gui.finishProcess(pid,0);
}
// Resolve a graph ID only from a currently live Composition handle owned
// by the calling process, not from an untrusted number sent by the guest.
{
  const [createShare,openGraph,getKey,close,createEvent]=runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([GUI_DCOMP_CREATE_SHARED,GUI_DCOMP_OPEN_SHARE_GRAPH,GUI_DCOMP_GET_SHARE_KEY,RPC_NATIVE_OBJECT_CLOSE,RPC_EVENT_CREATE])');
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(gui.windowCommand(tid,0,createShare,0),1);
  const [status,original]=result();
  assert.equal(status,0);
  assert.equal(gui.windowCommand(tid,original,openGraph,0),1);
  const [openStatus,held,key,padding]=result();
  assert.equal(openStatus,0);
  assert.ok(held && held!==original && key);
  assert.equal(padding,0);
  assert.equal(gui.windowCommand(tid,held,getKey,0),1);
  assert.deepEqual(result(),[0,key,0,0]);
  assert.equal(gui.create(0),0);
  const [,,foreignPid,foreignTid]=result();
  assert.equal(gui.windowCommand(foreignTid,held,getKey,0),1);
  assert.deepEqual(result(),[0xc0000008,0,0,0]);
  assert.equal(gui.call(tid,createEvent,2,1),0);
  const [event]=result();
  assert.equal(gui.windowCommand(tid,event,openGraph,0),1);
  assert.deepEqual(result(),[0xc0000024,0,0,0]);
  assert.equal(gui.call(tid,close,original,0),0);
  assert.equal(gui.windowCommand(tid,held,getKey,0),1);
  assert.deepEqual(result(),[0,key,0,0]);
  assert.equal(gui.call(tid,close,held,0),0);
  assert.equal(gui.windowCommand(tid,held,getKey,0),1);
  assert.deepEqual(result(),[0xc0000008,0,0,0]);
  assert.equal(gui.call(tid,close,event,0),0);
  gui.finishProcess(foreignPid,0);
  gui.finishProcess(pid,0);
}
let previousHwnd=0;
for (let iteration=0;iteration<2;iteration++) {
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  const name='Paint';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length).set(
    Array.from(name,ch=>ch.charCodeAt(0)));
  const initial=gui.registerClass(tid,name.length,0x140001000n);
  assert.ok(initial);
  assert.equal(gui.unregisterClass(tid,initial),0);
  assert.equal(gui.unregisterClass(tid,initial),1411); // ERROR_CLASS_DOES_NOT_EXIST
  const atom=gui.registerClass(tid,name.length,0x140001000n);
  assert.ok(atom);
  assert.equal(gui.registerClass(tid,name.length,0x140001000n),0);
  const hwnd=gui.openWindow(tid,240,160,0,atom,0x90000000,0,0,-17,26);
  assert.ok(hwnd && hwnd!==previousHwnd);
  assert.equal(gui.unregisterClass(tid,atom),1412); // ERROR_CLASS_HAS_WINDOWS
  if (previousHwnd) assert.equal(gui.windowCommand(tid,previousHwnd,commands.GUI_INVALIDATE,0),0);
  const send=(command,arg=0)=>assert.equal(gui.windowCommand(tid,hwnd,command,arg),1);
  send(commands.GUI_DWM_FRAME_BOUNDS);
  assert.deepEqual(result().map(v => v|0),[-17,26,223,186]);
  const changes=[];
  assert.equal(run(module, read('tests/dwm-api.exe'), () => {}, {
    libraries: {'dwmapi.dll': read('assets/dwmapi.dll'),'kernelbase.dll':read('assets/kernelbase.dll')},
    surface: {call(handle, op, arg, margins) {
      if (op===commands.GUI_DWM_EXTEND_FRAME) changes.push([handle,op,margins]);
      else if (op!==commands.GUI_DWM_FRAME_BOUNDS && op!==commands.GUI_DWM_GET_SETTING &&
        op!==commands.GUI_DWM_GET_CHROME && op!==commands.GUI_IS_WINDOW &&
        op!==commands.GUI_DWM_COMPOSITION_TIMING) changes.push([handle,op,arg>>>0]);
      const ok = gui.windowCommand(tid, handle === 1 ? hwnd : 0, op, arg);
      const values = ok && op===commands.GUI_DWM_GET_CHROME
        ? (arg===commands.DWM_CHROME_CAPTION_BUTTONS ? [159,1,241,35] : [3,0,0,0]) : result();
      return {status: ok ? 0 : 1, values};
    }}
  }), 42);
  assert.deepEqual(changes,[
    [1,commands.GUI_DWM_CAPTION_COLOR,0x563412],
    [1,commands.GUI_DWM_TEXT_COLOR,0xffffffff],
    [1,commands.GUI_DWM_BORDER_COLOR,0xfffffffe],
    [1,commands.GUI_DWM_CORNER_PREFERENCE,1],
    [2,commands.GUI_DWM_CAPTION_COLOR,0],
    [1,commands.GUI_DWM_EXTEND_FRAME,[100000,2,3,4]],
    [1,commands.GUI_DWM_EXTEND_FRAME,[0,-1,0,0]],
    [1,commands.GUI_DWM_EXTEND_FRAME,[0,0,0,0]],
    [2,commands.GUI_DWM_EXTEND_FRAME,[1,1,1,1]],
    [1,commands.GUI_DWM_DARK_MODE,1],
    [1,commands.GUI_DWM_DARK_MODE,0],
    [2,commands.GUI_DWM_DARK_MODE,1],
    [1,commands.GUI_DWM_DARK_MODE,1],
    [1,commands.GUI_DWM_DARK_MODE,0],
    [2,commands.GUI_DWM_DISABLE_TRANSITIONS,1],
    [1,commands.GUI_DWM_DISABLE_TRANSITIONS,1],
    [1,commands.GUI_DWM_DISABLE_TRANSITIONS,0],
    [2,commands.GUI_DWM_NONCLIENT_RTL,1],
    [1,commands.GUI_DWM_NONCLIENT_RTL,1],
    [1,commands.GUI_DWM_NONCLIENT_RTL,0],
    [2,commands.GUI_DWM_DISALLOW_PEEK,1],
    [1,commands.GUI_DWM_DISALLOW_PEEK,1],
    [1,commands.GUI_DWM_DISALLOW_PEEK,0],
    [2,commands.GUI_DWM_EXCLUDED_FROM_PEEK,1],
    [1,commands.GUI_DWM_EXCLUDED_FROM_PEEK,1],
    [1,commands.GUI_DWM_EXCLUDED_FROM_PEEK,0],
    [2,commands.GUI_DWM_CLOAK,1],
    [1,commands.GUI_DWM_CLOAK,1],
    [1,commands.GUI_DWM_CLOAK,0],
  ]);
  const next=()=>{
    assert.equal(gui.nextMessage(tid),1);
    return result();
  };
  assert.equal(gui.nextMessage(tid),0);
  assert.equal(gui.waitMessage(tid),0x103);
  assert.equal(gui.pointerInput(tid,hwnd,52,18,1),1);
  assert.deepEqual(wakeups.pop(),[tid,0]);
  send(commands.GUI_INVALIDATE);
  send(commands.GUI_INVALIDATE);
  assert.deepEqual(next(),[0x200,hwnd,0,0x120034]);
  assert.deepEqual(next(),[0x201,hwnd,1,0x120034]);
  send(commands.GUI_ACTIVATE);
  assert.equal(gui.pointerInput(tid,hwnd,52,18,0),1);
  assert.deepEqual(next(),[0x202,hwnd,0,0x120034]);
  assert.equal(next()[0],0x0f);
  send(commands.GUI_BEGIN_PAINT);
  assert.deepEqual(result().slice(0,2),[240,160]);
  assert.equal(gui.nextMessage(tid),0);
  assert.equal(gui.pointerWheel(tid,hwnd,52,18,0,-120),1);
  assert.deepEqual(next(),[0x20a,hwnd,(-120<<16)>>>0,(44<<16)|35]);
  assert.equal(gui.pointerWheel(tid,hwnd,52,18,1,60),1);
  assert.deepEqual(next(),[0x20e,hwnd,60<<16,(44<<16)|35]);
  assert.equal(gui.pointerWheel(tid,hwnd,-1,18,0,120),0);
  assert.equal(gui.pointerWheel(tid,hwnd,52,18,0,32768),0);
  for (const [button,down,mask,data] of [[1,0x207,16,0],[2,0x204,2,0],[3,0x20b,32,1],[4,0x20b,64,2]]) {
    assert.equal(gui.pointerInput(tid,hwnd,52,18,1,button),1);
    assert.deepEqual(next(),[down,hwnd,(data<<16)|mask,0x120034]);
    assert.equal(gui.pointerInput(tid,hwnd,52,18,0,button),1);
    assert.deepEqual(next(),[down+1,hwnd,data<<16,0x120034]);
  }
  assert.equal(gui.pointerInput(tid,hwnd,52,18,1,5),0);
  {
    const actions=runInNewContext(read('assets/process-services.js').toString()+
      '\n({GUEST_CLIPBOARD_OPEN,GUEST_CLIPBOARD_CLOSE,GUEST_CLIPBOARD_EMPTY,GUEST_CLIPBOARD_SET,'+
      'GUEST_CLIPBOARD_ENUM,GUEST_CLIPBOARD_LISTEN,GUEST_CLIPBOARD_UNLISTEN})');
    const clip=(action,format=0,size=0)=>gui.clipboardCommand(tid,actions['GUEST_CLIPBOARD_'+action],hwnd,format,size);
    assert.equal(clip('ENUM'),1418);
    assert.equal(clip('LISTEN'),0);
    assert.equal(clip('LISTEN'),87);
    assert.equal(clip('OPEN'),0);
    assert.equal(clip('EMPTY'),0);
    assert.equal(clip('ENUM'),0);
    assert.equal(result()[0],0);
    const buffer=gui.clipboardBuffer(4);
    new Uint16Array(gui.memory.buffer,buffer,2).set([0xd55c,0]);
    assert.equal(clip('SET',13,4),0);
    assert.equal(clip('ENUM'),0);
    assert.equal(result()[0],13);
    assert.equal(clip('ENUM',13),0);
    assert.equal(result()[0],0);
    assert.equal(gui.nextMessage(tid),0);
    assert.equal(clip('CLOSE'),0);
    assert.deepEqual(next(),[0x31d,hwnd,0,0]);
    assert.equal(clip('OPEN'),0);
    assert.equal(clip('CLOSE'),0);
    assert.equal(gui.nextMessage(tid),0);
    assert.equal(clip('UNLISTEN'),0);
    assert.equal(clip('UNLISTEN'),87);
    assert.equal(clip('OPEN'),0);
    assert.equal(clip('EMPTY'),0);
    assert.equal(clip('CLOSE'),0);
    assert.equal(gui.nextMessage(tid),0);
  }
  const sibling=gui.openWindow(tid,180,120,0,atom,0x90000000,0,hwnd);
  assert.ok(sibling && sibling!==hwnd);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_SET_OWNER,hwnd),1);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_GET_OWNER,0),1);
  assert.equal(result()[0],hwnd);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_CREATE_CHILD,(17<<16)|atom),1);
  const child=result()[0];
  assert.ok(child && child!==sibling);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_DCOMP_TARGET,0),1);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DCOMP_TARGET,0),0);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_DCOMP_SOURCE,0),0);
  const layered=gui.openWindow(tid,48,36,0,atom,0x90000000,0x80000,0);
  assert.ok(layered);
  assert.equal(gui.windowCommand(tid,layered,commands.GUI_DCOMP_SOURCE,0),1);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_FRAME_BOUNDS,0),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_CAPTION_COLOR,0),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_EXTEND_FRAME,0),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_DARK_MODE),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_DISABLE_TRANSITIONS,1),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_NONCLIENT_RTL,1),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_DISALLOW_PEEK,1),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_EXCLUDED_FROM_PEEK,1),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_CLOAK,1),0);
  send(commands.GUI_DWM_CLOAK,1);
  assert.equal(result()[0],1);
  send(commands.GUI_DWM_CLOAK,1);
  assert.equal(result()[0],0);
  for (const [target, flags] of [[hwnd,1],[sibling,1],[child,5],[layered,0]]) {
    assert.equal(gui.windowCommand(tid,target,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_CLOAK),1);
    assert.equal(result()[0],flags);
  }
  send(commands.GUI_WINDOW_STYLE);
  assert.ok(result()[0]&0x10000000);
  send(commands.GUI_DWM_CLOAK,0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_CLOAK),1);
  assert.equal(result()[0],0);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_DISABLE_TRANSITIONS),1);
  assert.equal(result()[0],0);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_DWM_DISABLE_TRANSITIONS,1),1);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_DISABLE_TRANSITIONS),1);
  assert.equal(result()[0],1);
  send(commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_DISABLE_TRANSITIONS);
  assert.equal(result()[0],0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_GET_CHROME,commands.DWM_CHROME_CAPTION_BUTTONS),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_DWM_GET_CHROME,commands.DWM_CHROME_VISIBLE_BORDER),1);
  assert.equal(result()[0],sibling);
  assert.equal(gui.windowCommand(tid,hwnd,commands.GUI_DWM_GET_CHROME,2),0);
  assert.equal(gui.create(0),0);
  const [,,foreignPid,foreignTid]=result();
  assert.equal(gui.windowCommand(foreignTid,layered,commands.GUI_DCOMP_SOURCE,0),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DCOMP_TARGET,0),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_CLIENT_RECT,1),0);
  // Only a direct child may request a private painting DC. Normal client
  // access, child windows, layered windows and unrelated processes stay isolated.
  assert.equal(gui.create(tid),0);
  const [,,painterPid,painterTid]=result();
  assert.equal(gui.windowCommand(painterTid,hwnd,commands.GUI_CLIENT_RECT,0),0);
  assert.equal(gui.windowCommand(painterTid,hwnd,commands.GUI_CLIENT_RECT,1),1);
  assert.deepEqual(result(),[240,160,0,0x80000000]);
  assert.equal(gui.windowCommand(painterTid,layered,commands.GUI_CLIENT_RECT,1),0);
  assert.equal(gui.windowCommand(painterTid,child,commands.GUI_CLIENT_RECT,1),0);
  assert.equal(gui.windowCommand(painterTid,hwnd,commands.GUI_RELEASE_WINDOW,0),0);
  // A delayed clipboard request cannot send arbitrary messages or supply
  // another window's data while a different process holds the clipboard.
  {
    const names=['OPEN','CLOSE','EMPTY','DELAY','SIZE','RENDERED','SET','SEQUENCE'];
    const op=runInNewContext(read('assets/process-services.js').toString()+
      '\n({'+names.map(k=>k+':GUEST_CLIPBOARD_'+k).join(',')+'})');
    const clip=(thread,action,win=0,size=0)=>gui.clipboardCommand(thread,op[action],win,13,size);
    const send=(h=hwnd,msg=0x305,wp=13n,lp=0n,timeout=5000)=>
      gui.sendGuestWindow(foreignTid,h,msg,wp,lp,timeout);
    assert.equal(clip(tid,'OPEN',hwnd),0);
    assert.equal(clip(tid,'EMPTY'),0);
    assert.equal(clip(tid,'DELAY'),0);
    assert.equal(clip(tid,'CLOSE'),0);
    assert.equal(send(),5);
    assert.equal(clip(foreignTid,'OPEN'),0);
    assert.equal(clip(foreignTid,'SEQUENCE'),0);
    const sequence=result()[0];
    assert.equal(clip(foreignTid,'SIZE'),0);
    assert.equal(result()[0],0);
    assert.equal(send(sibling),5);
    assert.equal(send(hwnd,0x10),5);
    assert.equal(send(hwnd,0x305,1n),5);
    assert.equal(send(hwnd,0x305,13n,1n),5);
    assert.equal(send(hwnd,0x305,13n,0n,5001),5);
    assert.equal(clip(foreignTid,'SIZE'),1168);
    const buffer=gui.clipboardBuffer(4);
    new Uint16Array(gui.memory.buffer,buffer,2).set([0xd55c,0]);
    assert.equal(clip(painterTid,'SET',0,4),1418);
    assert.equal(clip(foreignTid,'SET',0,4),5);
    assert.equal(clip(tid,'SET',0,4),0);
    assert.equal(send(),5);
    assert.equal(clip(foreignTid,'RENDERED'),0);
    assert.deepEqual(result().slice(0,2),[4,sequence]);
    assert.equal(clip(foreignTid,'CLOSE'),0);
    assert.equal(clip(tid,'OPEN',hwnd),0);
    assert.equal(clip(tid,'EMPTY'),0);
    assert.equal(clip(tid,'CLOSE'),0);
  }
  gui.finishProcess(painterPid,0);
  assert.equal(gui.windowCommand(tid,layered,commands.GUI_RELEASE_WINDOW,0),1);
  assert.equal(gui.windowCommand(tid,layered,commands.GUI_DCOMP_SOURCE,0),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_CAPTION_COLOR,0),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_EXTEND_FRAME,0),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_DARK_MODE,1),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_DISABLE_TRANSITIONS,1),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_NONCLIENT_RTL,1),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_DISALLOW_PEEK,1),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_EXCLUDED_FROM_PEEK,1),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_DWM_CLOAK,1),0);
  assert.equal(gui.windowCommand(tid,layered,commands.GUI_DWM_CLOAK,1),0);
  assert.equal(gui.windowCommand(tid,layered,commands.GUI_DWM_GET_SETTING,commands.GUI_DWM_CLOAK),0);
  assert.equal(gui.windowCommand(foreignTid,hwnd,commands.GUI_GET_WINDOW_BAND,0),1);
  gui.finishProcess(foreignPid,0);
  const topmost=gui.openWindow(tid,16,16,0,atom,0x80000000,8);
  assert.ok(topmost);
  assert.equal(run(module, read('tests/window-band.exe'), () => {}, {
    libraries: guiLibraries,
    surface: {call(handle,op,arg) {
      const target=({1:hwnd,2:topmost,3:child})[handle] ?? 0;
      const ok=gui.windowCommand(tid,target,op,arg);
      return {status: ok?0:1,values:result()};
    }}
  }), 42);
  assert.equal(gui.windowCommand(tid,topmost,commands.GUI_RELEASE_WINDOW,0),1);
  assert.equal(gui.windowCommand(tid,topmost,commands.GUI_GET_WINDOW_BAND,0),0);
  send(commands.GUI_RESIZE,(372<<16)|528);
  send(commands.GUI_CLIENT_RECT);
  assert.deepEqual(result().slice(0,2),[528,372]);
  send(commands.GUI_DWM_FRAME_BOUNDS);
  assert.deepEqual(result().map(v => v|0),[-17,26,511,398]);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_INVALIDATE,0),1);
  assert.deepEqual(next(),[0x0f,sibling,0,0]);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_BEGIN_PAINT,0),1);
  assert.deepEqual(result().slice(0,2),[180,120]);
  assert.equal(gui.nextMessage(tid),0);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_ACTIVATE,0),1);
  assert.equal(result()[0],hwnd);
  assert.equal(gui.hotKey(tid,sibling,42,0x4000,66,1),0);
  assert.equal(gui.hotKey(tid,hwnd,99,0,66,1),1409);
  assert.equal(gui.keyboardInput(66,48,0),1);
  assert.deepEqual(next(),[0x312,sibling,42,66<<16]);
  assert.equal(gui.keyboardInput(66,48,0),1);
  assert.equal(gui.nextMessage(tid),0);
  assert.equal(gui.keyboardInput(66,48,2),1);
  assert.equal(next()[0],0x101);
  assert.equal(gui.hotKey(tid,sibling,42,0,0,0),0);
  assert.equal(gui.hotKey(tid,sibling,42,0,0,0),1419);
  const keyboardBytes=new Uint8Array(gui.memory.buffer,gui.keyboardRequest(),256);
  keyboardBytes.fill(0);
  keyboardBytes[65]=0x81;
  assert.equal(gui.setKeyboardSnapshot(tid),0);
  assert.equal(gui.queryQueueKey(tid,65),0x81);
  assert.equal(gui.queryAsyncKey(tid,65)&0x80,0);
  keyboardBytes[65]=0;
  assert.equal(gui.setKeyboardSnapshot(tid),0);
  const beforeKey=keyGeneration;
  assert.equal(gui.keyboardInput(65,30,0),1);
  const queuedKey=keyGeneration;
  assert.ok(queuedKey>beforeKey);
  assert.equal(gui.queryQueueKey(tid,65)&0x80,0);
  assert.deepEqual(next(),[0x100,sibling,65,0x1e0001]);
  const pressedKey=keyGeneration;
  assert.ok(pressedKey>queuedKey);
  assert.equal(gui.queryQueueKey(tid,65)&0x80,0x80);
  assert.equal(keyGeneration,pressedKey);
  assert.equal(gui.keyboardInput(65,30,2),1);
  const queuedRelease=keyGeneration;
  assert.ok(queuedRelease>pressedKey);
  assert.deepEqual(next(),[0x101,sibling,65,0xc01e0001]);
  assert.ok(keyGeneration>queuedRelease);
  assert.equal(gui.queryQueueKey(tid,65)&0x80,0);
  assert.equal(gui.pointerInput(tid,sibling,7,0,1),1);
  assert.equal(gui.pointerInput(tid,sibling,7,0,0),1);
  assert.equal(gui.windowCommand(tid,sibling,commands.GUI_RELEASE_WINDOW,0),1);
  assert.equal(gui.nextMessage(tid),0);
  assert.equal(gui.windowCommand(tid,child,commands.GUI_CLIENT_RECT,0),0);
  send(commands.GUI_CLOSE);
  send(commands.GUI_POST_QUIT,42);
  assert.equal(next()[0],0x10);
  assert.deepEqual(next(),[0x12,0,42,0]);
  gui.finishProcess(pid,42);
  previousHwnd=hwnd;
}
console.log('Wine window handles, hardware input, wait, repaint and quit checks passed');
