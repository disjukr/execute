#!/usr/bin/env node
import { realpathSync } from 'node:fs';
import { cp, mkdir, readFile, rm } from 'node:fs/promises';
import { resolve, join } from 'node:path';
import { pathToFileURL } from 'node:url';

async function notice(licenses, name) {
  return readFile(join(licenses, name), 'utf8').catch(error => {
    if (error.code !== 'ENOENT') throw error;
    return '';
  });
}

// Both a build directory and a site's public directory can contain
// unrelated files. Recognize the previous Execute distribution before
// removing only the artifacts it owned. Keep the marker until copying
// the new notices so that an interrupted upgrade can be repeated.
export async function retireStandaloneCpu(assets, licenses) {
  const previous = await notice(licenses, 'LICENSE');
  if (!previous.startsWith('Execute licensing') || !previous.includes('pulmu.wasm combines ')) return;
  const names = ['pulmu.wasm', 'pulmu-worker.js'];
  for (const i of [0, 1, 2, 3]) names.push(`pulmu-icu-${i}.bin`, `pulmu-icu-${i}-extra.bin`);
  for (const name of names) await rm(join(assets, name), { force: true });
  await rm(join(licenses, 'kwemu'), { force: true });
}

async function copyAssets(destination) {
  const source = resolve(import.meta.dirname, '../dist/assets');
  await mkdir(destination, { recursive: true });
  await cp(source, destination, { recursive: true });
  const licenses = join(destination, 'licenses');
  await retireStandaloneCpu(destination, licenses);
  if ((await notice(licenses, 'Vulkan.txt')).startsWith('vulkan-1.dll and kwvk-naga.wasm use ')) {
    await rm(join(destination, 'kwvk-naga.wasm'), { force: true });
  }
  await cp(resolve(import.meta.dirname, '../dist/licenses'), licenses, { recursive: true });
}

if (import.meta.main ?? (process.argv[1] && pathToFileURL(realpathSync(process.argv[1])).href === import.meta.url)) {
  const [destination, ...extra] = process.argv.slice(2);
  if (!destination || extra.length) {
    console.error('Usage: execute-runtime-assets <static-directory>');
    process.exit(2);
  }
  await copyAssets(destination);
}
