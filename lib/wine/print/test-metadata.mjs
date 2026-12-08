// Run with ZIG=zig node lib/wine/print/test-metadata.mjs <built Execute runtime>.
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { runInThisContext } from 'node:vm';
import { runCommand } from '../../build-tools.js';

const output = process.argv[2];
if (!output) throw Error('Pass a built Execute runtime directory');
const work = mkdtempSync(join(tmpdir(), 'execute-print-metadata-'));
const zig = process.env.ZIG ?? 'zig';
const run = (...args) => runCommand([zig, ...args], work);

try {
  writeFileSync(join(work, 'kernel32.def'), 'LIBRARY kernel32.dll\nEXPORTS\nExitProcess\n');
  run('dlltool', '-m', 'i386:x86-64', '-d', 'kernel32.def', '-l', 'kernel32.lib');
  for (const name of ['metadata', 'metadata-test', 'printer-profile', 'printer-profile-test']) {
    run('cc', '-target', 'x86_64-windows-gnu', '-O2', '-ffreestanding', '-fno-builtin',
        '-Wall', '-Wextra', '-Werror', '-c', join(import.meta.dirname, name + '.c'), '-o', name + '.obj');
  }
  function link(name, ...objects) {
    run('lld-link', '/machine:x64', '/subsystem:console', '/entry:start', '/fixed', '/nodefaultlib',
        '/out:' + name + '.exe', ...objects.map(object => object + '.obj'), 'kernel32.lib');
  }
  link('metadata-test', 'metadata', 'metadata-test');
  link('printer-profile-test', 'metadata', 'printer-profile', 'printer-profile-test');
  const readAsset = name => readFileSync(join(output, 'assets', name));
  const script = ['process-services.js', 'pe.js', 'api-set-schema.js', 'run.js'].map(readAsset);
  const execute = runInThisContext([...script, 'runExecutable'].join('\n'));
  const module = new WebAssembly.Module(readAsset('process.wasm'));
  assert.equal(execute(module, readFileSync(join(work, 'metadata-test.exe')), () => {}), 42);
  console.log('AMD64 guest print metadata: DEVNAMES bounds, DEVMODE fields and PageSetup unit conversion verified');
  assert.equal(execute(module, readFileSync(join(work, 'printer-profile-test.exe')), () => {}), 42);
  console.log('AMD64 guest printer profile: typed handle lifetime, metadata sizing/pointers, DEVMODE, and physical DPI verified');
} finally {
  rmSync(work, { recursive: true, force: true });
}
