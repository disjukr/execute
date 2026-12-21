#!/usr/bin/env node
import { cp, mkdir, readFile, rm } from 'node:fs/promises';
import { resolve, join } from 'node:path';

const [destination, ...extra] = process.argv.slice(2);
if (!destination || extra.length) {
  console.error('Usage: execute-runtime-assets <static-directory>');
  process.exit(2);
}
const source = resolve(import.meta.dirname, '../dist/assets');
await mkdir(destination, { recursive: true });
await cp(source, destination, { recursive: true });
// The destination may contain other assets. Only retire the old translator
// when the previous Execute notice identifies it as part of this install.
const licenses = join(destination, 'licenses');
const previous = await readFile(join(licenses, 'Vulkan.txt'), 'utf8').catch(error => {
  if (error.code !== 'ENOENT') throw error;
  return '';
});
if (previous.startsWith('vulkan-1.dll and kwvk-naga.wasm use ')) {
  await rm(join(destination, 'kwvk-naga.wasm'), { force: true });
}
await cp(resolve(import.meta.dirname, '../dist/licenses'), licenses, { recursive: true });
