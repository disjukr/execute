// Keeps opt-in Winspool entirely out of regular runtime assets and tests.
import assert from 'node:assert/strict';
import {mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {tmpdir} from 'node:os';
import {runInThisContext} from 'node:vm';
import {execFileSync} from 'node:child_process';
import {pathToFileURL} from 'node:url';
import {runCommand} from '../../build-tools.js';

const output = process.argv[2];
if (!output) throw Error('Pass a built Execute runtime directory');
const work = mkdtempSync(join(tmpdir(), 'execute-winspool-'));
const zig = process.env.ZIG ?? 'zig';
const run = (...args) => runCommand([zig, ...args], work);

try {
  function imports(name, symbols) {
    writeFileSync(join(work, name + '.def'), `LIBRARY ${name}.dll\nEXPORTS\n${symbols.join('\n')}\n`);
    run('dlltool', '-m', 'i386:x86-64', '-d', name + '.def', '-l', name + '.lib');
  }
  imports('kernel32', ['ExitProcess', 'SetLastError', 'GetLastError']);
  imports('ntdll', ['RtlEnterCriticalSection', 'RtlLeaveCriticalSection']);
  for (const name of ['printer-profile', 'winspool-opt-in', 'winspool-opt-in-test']) {
    run('cc', '-target', 'x86_64-windows-gnu', '-O2', '-ffreestanding', '-fno-builtin',
        '-Wall', '-Wextra', '-Werror', '-c', join(import.meta.dirname, name + '.c'), '-o', name + '.obj');
  }
  run('lld-link', '/dll', '/noentry', '/machine:x64', '/nodefaultlib', '/out:winspool.drv',
      '/implib:winspool.lib', '/def:' + join(import.meta.dirname, 'winspool-fixture.def'),
      'winspool-opt-in.obj', 'printer-profile.obj', 'ntdll.lib', 'kernel32.lib');
  run('lld-link', '/machine:x64', '/subsystem:console', '/entry:start', '/fixed', '/nodefaultlib',
      '/out:winspool-opt-in-test.exe', 'winspool-opt-in-test.obj', 'winspool.lib', 'kernel32.lib');

  const readAsset = name => readFileSync(join(output, 'assets', name));
  const script = ['process-services.js', 'pe.js', 'api-set-schema.js', 'run.js'].map(readAsset);
  const execute = runInThisContext([...script, 'runExecutable'].join('\n'));
  const wasm = readAsset('process.wasm');
  const module = new WebAssembly.Module(wasm);
  const image = readFileSync(join(work, 'winspool-opt-in-test.exe'));
  const winspool = readFileSync(join(work, 'winspool.drv'));
  const options = {libraries: {'winspool.drv': winspool}};
  assert.throws(() => execute(module, image, () => {}), /dependency winspool\.drv/i);
  assert.equal(execute(module, image, () => {}, options), 42);
  assert.equal(execute(module, image, () => {}, options), 42, 'fresh guest must not inherit a profile');
  if (process.env.CHROME) {
    const page = join(work, 'fixture.html');
    const browserBytes = data => `Uint8Array.from(atob('${data.toString('base64')}'), c => c.charCodeAt(0))`;
    writeFileSync(page, ['<!doctype html><meta charset="utf-8"><pre id="result">pending</pre><script>',
      ...script, `try {
        const module = new WebAssembly.Module(${browserBytes(wasm)});
        const run = runExecutable(module, ${browserBytes(image)}, () => {}, {
          libraries: {'winspool.drv': ${browserBytes(winspool)}},
        });
        document.getElementById('result').textContent = String(run);
      } catch (error) { document.getElementById('result').textContent = String(error); }
      </script>`].join('\n'));
    const chrome = execFileSync(process.env.CHROME, ['--headless', '--disable-gpu', '--virtual-time-budget=5000',
      '--dump-dom', pathToFileURL(page).href], {encoding: 'utf8', maxBuffer: 5 * 1024 * 1024, timeout: 30000});
    assert.equal(/<pre id="result">([^<]*)<\/pre>/.exec(chrome)?.[1], '42');
    console.log('Chromium AMD64 guest Winspool ABI fixture passed');
  }
  console.log('AMD64 guest opt-in Winspool: actual .DRV import, Level 1 buffer probe, read-only metadata, access and handle lifecycle verified');
} finally {
  rmSync(work, {recursive: true, force: true});
}
