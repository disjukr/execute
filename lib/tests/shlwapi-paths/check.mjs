import assert from 'node:assert/strict';
import {mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {runInThisContext} from 'node:vm';
import {runCommand} from '../../build-tools.js';
import {buildApiSetSchema} from '../../wine/ntdll/api-set-build.js';

const [runtime,overlays=runtime]=process.argv.slice(2);
assert(runtime,'Usage: node lib/tests/shlwapi-paths/check.mjs RUNTIME [DLL_BUILD]');
const asset=name=>readFileSync(join(runtime,'assets',name));
const wasm=new WebAssembly.Module(asset('process.wasm'));
const run=runInThisContext(['process-services.js','pe.js','api-set-schema.js','run.js']
  .map(asset).join('\n')+'\nrunExecutable');
const contract='api-ms-win-core-shlwapi-legacy-l1-1-0';
const apiSetSchema=buildApiSetSchema('apiset '+contract+' = kernelbase.dll');
const libraries={
  'kernelbase.dll':readFileSync(join(overlays,'assets','kernelbase.dll')),
  'shlwapi.dll':readFileSync(join(overlays,'assets','shlwapi.dll')),
  'version.dll':asset('version.dll'),
};
const work=mkdtempSync(join(tmpdir(),'execute-shlwapi-paths-'));
try {
  const zig=(...args)=>runCommand([process.env.ZIG ?? 'zig',...args],work);
  function imports(dll,names) {
    writeFileSync(join(work,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+names.join('\n')+'\n');
    zig('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  imports('kernel32',['ExitProcess']);
  zig('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-c',
    resolve(import.meta.dirname,'probe.c'),'-o','probe.obj');
  for (const dll of [contract,'shlwapi']) {
    imports(dll,['PathStripPathW','PathAppendW','PathIsPrefixW','PathCombineW']);
    zig('lld-link','/machine:x64','/entry:start','/subsystem:console','/nodefaultlib','/out:probe.exe',
      'probe.obj','kernel32.lib',dll+'.lib');
    assert.equal(run(wasm,readFileSync(join(work,'probe.exe')),()=>{},{libraries,apiSetSchema}),42,dll);
  }
  console.log('PASS Wine SHLWAPI paths through KernelBase API set and SHLWAPI forwards');
} finally {
  rmSync(work,{recursive:true,force:true});
}
