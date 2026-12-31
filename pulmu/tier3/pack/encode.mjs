// SPDX-License-Identifier: MIT
import { createHash } from "node:crypto";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { gzipSync } from "node:zlib";

export function pulmuGroup(name) {
  if (name === "icu.dll") return "icu";
  if (/^kernelbase/.test(name)) return "kernelbase";
  if (/^(ucrtbase|msvcrt|ntdll|kernel32|advapi32)\./.test(name)) return "runtime";
  if (/^directwrite/.test(name)) return "fonts";
  if (/^(d3d|dcomp|dxgi|ddraw|dwrite|opengl|vulkan)/.test(name)) return "graphics";
  if (/^(user32|gdi|comctl|comdlg|imm32|msctf|uxtheme|shell|shlwapi|dwmapi)/.test(name)) return "desktop";
  if (/^(combase|ole|shcore|propsys|rpcrt4|wintypes|uiautomation)/.test(name)) return "com";
  return "services";
}

function payload(parts) {
  const bytes = Buffer.concat(parts);
  const data = gzipSync(bytes,{level:9});
  const digest = [...createHash("sha256").update(data).digest()];
  return {data,digest,size:bytes.length};
}

// Supplemental files are concatenated gzip members. Index each one in
// the authenticated primary file. A body can always exceed the target
// size and never has to be reassembled across two reads.
function extraChunks(groups) {
  const index = Buffer.alloc(48*groups.length+4), parts = [];
  let offset = 0, size = 0;
  for (const [i,group] of groups.entries()) {
    const bytes = payload(group);
    const row = i*48;
    index.writeUInt32LE(size,row);
    index.writeUInt32LE(offset,row+4);
    index.writeUInt32LE(bytes.data.length,row+8);
    index.writeUInt32LE(bytes.size,row+12);
    index.set(bytes.digest,row+16);
    parts.push(bytes.data);
    size += bytes.size;
    offset += bytes.data.length;
  }
  index.writeUInt32LE(groups.length,index.length-4);
  const data = Buffer.concat(parts);
  const digest = [...createHash("sha256").update(data).digest()];
  return {index,extra:{data,digest,size}};
}

// The first file contains the complete address table and bodies from the
// training workload. Keep a single copy of bodies shared by multiple RVAs
// or locales in either file.
export function encodePulmuPack(images, targetBytes = 128*1024) {
  const count = images.reduce((n, {entries}) => n + entries.length,0);
  const rows = Buffer.alloc(4+24*count);
  rows.writeUInt32LE(0x044d4c50);
  const preferred = new Set();
  for (const {entries} of images)
    for (const {fn,body} of entries) if (fn.preferred) preferred.add(body);
  const header = Buffer.from("PLX\x03");
  const primary = [rows], groups = [[header]], sizes = [rows.length,header.length];
  const positions = new Map(), ranges = [];
  let i = 4, startOffset = 0;
  for (const {key,entries,functions = []} of images) {
    let next = 0, range;
    for (const {fn,source,body,foldedLoops,unrolledLoops} of entries) {
      // Both lists are sorted by RVA. Split only where a known entry
      // falls outside every preceding packed span. This skips service
      // gates without storing a separate range for every alignment gap.
      if (range) {
        while (next < functions.length && functions[next].rva < range.end) ++next;
        if (functions[next]?.rva < fn.rva) range = undefined;
      }
      if (!range) {
        range = {key,start:fn.rva,end:0,first:i,count:0};
        ranges.push(range);
      }
      range.end = Math.max(range.end,fn.rva+fn.span);
      ++range.count;
      let pos = positions.get(body);
      if (pos === undefined) {
        const file = preferred.has(body) ? 0 : 1;
        if (file && sizes[1]-startOffset >= targetBytes) {
          groups.push([header]);
          startOffset = sizes[1];
          sizes[1] += header.length;
        }
        if (sizes[file] >= 0x80000000) throw Error("Pulmu pack offset overflow");
        pos = sizes[file] + file*0x80000000;
        positions.set(body,pos);
        (file ? groups.at(-1) : primary).push(source,body.wasm);
        sizes[file] += source.length + body.wasm.length;
      }
      // A page probe can also protect a split instruction. Record actual
      // call links explicitly in the high bit of the loop count.
      const flags = (foldedLoops | (fn.linked ? 0x80000000 : 0)) >>> 0;
      for (const word of [fn.rva,source.length,pos,body.wasm.length,flags,unrolledLoops]) {
        rows.writeUInt32LE(word,i);
        i += 4;
      }
    }
  }
  const {index,extra} = extraChunks(groups);
  primary.push(index);
  return {...payload(primary),extra,ranges};
}

export function writePulmuPacks(assets, bundles, totals) {
  const manifest = {files:[], images:{}};
  function write(family,{data,digest,size}) {
    const name = "pulmu-"+family+".bin";
    writeFileSync(join(assets,name),data);
    totals.compressed += data.length;
    return manifest.files.push({name,digest,size,compressed:data.length})-1;
  }
  for (const [family,images] of bundles) {
    const pack = encodePulmuPack(images);
    const index = write(family,pack);
    manifest.files[index].extra = write(family+"-extra",pack.extra);
    for (const {key,start,end,first,count} of pack.ranges)
      (manifest.images[key] ??= []).push([start,end,index,first,count]);
  }
  return manifest;
}
