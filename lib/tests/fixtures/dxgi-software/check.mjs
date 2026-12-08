import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { tmpdir } from 'node:os';
import { runInThisContext } from 'node:vm';
import { runCommand } from '../../../build-tools.js';

assert(process.argv[2], 'Usage: node lib/tests/fixtures/dxgi-software/check.mjs BUILD');
const assets=join(resolve(process.argv[2]),'assets');
const zig=process.env.ZIG ?? 'zig';
const work=mkdtempSync(join(tmpdir(),'execute-dxgi-probe-'));
try {
  const run=(...args)=>runCommand([zig,...args],work);
  for (const source of ['texture','probe'])
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
        '-c',join(import.meta.dirname,source+'.c'),'-o',source+'.obj');
  writeFileSync(join(work,'kernel32.def'),
    'LIBRARY kernel32.dll\nEXPORTS\nHeapAlloc\nHeapFree\nGetProcessHeap\nExitProcess\n');
  run('dlltool','-m','i386:x86-64','-d','kernel32.def','-l','kernel32.lib');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
      '/out:probe.exe','texture.obj','probe.obj','kernel32.lib');
  const read=name=>readFileSync(join(assets,name));
  const execute=runInThisContext([
    'process-services.js','pe.js','api-set-schema.js','run.js',
  ].map(name=>read(name).toString('utf8')).join('\n')+'\nrunExecutable');
  const module=new WebAssembly.Module(read('process.wasm'));
  const result=execute(module,readFileSync(join(work,'probe.exe')),console.log,{
    libraries:{'kernelbase.dll':read('kernelbase.dll')},
  });
  assert.equal(result,42,'Guest software DXGI texture regression; see the numbered checks in probe.c');
  console.log('Guest DXGI texture: device/resource identity, pitched BGRA upload, dirty rectangle, owned snapshot, typed resource, clear, copy, and staging readback passed');
} finally {
  rmSync(work,{recursive:true,force:true});
}
