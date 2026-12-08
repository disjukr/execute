import assert from 'node:assert/strict';
import {mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {join,resolve} from 'node:path';
import {tmpdir} from 'node:os';
import {runInThisContext} from 'node:vm';
import {runCommand} from '../../build-tools.js';
import {builtinExports} from '../../process/builtins-pe.js';

assert(process.argv[2], 'Usage: node lib/wine/comctl32-image-list/check.mjs BUILD');
const assets=join(resolve(process.argv[2]),'assets');
const here=import.meta.dirname;
const work=mkdtempSync(join(tmpdir(),'execute-imagelist-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
try {
  for (const [dll,symbols] of Object.entries({
    kernel32:builtinExports('kernel32'),ntdll:builtinExports('ntdll'),
  })) {
    writeFileSync(join(work,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+symbols.join('\n')+'\n');
    run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  for (const name of ['imagelist','probe'])
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
        '-c',join(here,name+'.c'),'-o',name+'.obj');
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/dynamicbase',
      '/out:comctl32.dll','/implib:comctl32.lib','/def:'+join(here,'imagelist.def'),
      'imagelist.obj','kernel32.lib','ntdll.lib');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
      '/out:probe.exe','probe.obj','kernel32.lib','comctl32.lib');
  const read=name=>readFileSync(join(assets,name));
  const execute=runInThisContext([
    'process-services.js','pe.js','api-set-schema.js','run.js',
  ].map(name=>read(name).toString('utf8')).join('\n')+'\nrunExecutable');
  const module=new WebAssembly.Module(read('process.wasm'));
  const result=execute(module,readFileSync(join(work,'probe.exe')),console.log,{
    libraries:{'comctl32.dll':readFileSync(join(work,'comctl32.dll'))},
  });
  assert.equal(result,42,'AMD64 image-list lifetime/metadata probe; see numbered checks in probe.c');
  console.log('AMD64 diagnostic Common Controls: typed empty lists, exact COM identity, dimensions, count, release and invalid rejects passed');
} finally {
  rmSync(work,{recursive:true,force:true});
}
