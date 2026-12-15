// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { test } from "node:test";
import { queryDirectory } from "../browser/directory-query.ts";

async function enumerate(mask, names) {
  const buffer=new SharedArrayBuffer(1024);
  const scan={index:0};
  const fs={async listDirectory(){ return names; }};
  const found=[];
  for (;;) {
    const result=await queryDirectory(fs,"C:\\tools",scan,
      {op:"fileQueryDirectory",handle:1,mask,type:12,restart:false,single:true,buffer});
    if (result.status===2 || result.status===259) break;
    assert.equal(result.status,0);
    const bytes=new DataView(buffer).getUint32(8,true);
    found.push(String.fromCharCode(...new Uint16Array(buffer,12,bytes/2)));
    mask="*"; // Continued enumeration retains the original search mask.
  }
  return found;
}

test("DOS_DOT matches a dot or the end of the file name", async () => {
  const names=["CMD.EXE","cmd.exe.config","cmd.exe2","cmd","cmdxexe"];
  assert.deepEqual(await enumerate('cmd.exe"*',names),names.slice(0,2));
  assert.deepEqual(await enumerate("cmd.exe.*",names),[names[1]]);
  assert.deepEqual(await enumerate('*"*',names),names);
});

test("DOS_QM stops at an extension and DOS_STAR stops at the last dot", async () => {
  const names=["a.txt","ab.txt","abc.txt","abcd.txt","a.b.txt","a"];
  assert.deepEqual(await enumerate("a>>.txt",names),names.slice(0,3));
  assert.deepEqual(await enumerate("<.txt",names),names.slice(0,5));
  assert.deepEqual(await enumerate("<",names),["a"]);
  assert.deepEqual(await enumerate("a?.txt",names),["ab.txt"]);
});

const metadataRequest=(bytes, fields={})=>({
  op:"fileQueryDirectory", handle:1, mask:"*", type:1, restart:false, single:false,
  buffer:new SharedArrayBuffer(bytes), ...fields,
});

function records(buffer) {
  const result=[], data=new DataView(buffer);
  for (let offset=0;;) {
    const size=data.getBigUint64(offset+40,true), length=data.getUint32(offset+60,true);
    result.push([String.fromCharCode(...new Uint16Array(buffer,offset+64,length/2)),size]);
    const next=data.getUint32(offset,true);
    if (!next) return result;
    offset+=next;
  }
}

test("directory metadata is requested in bounded batches and packed in enumeration order",async () => {
  const names=Array.from({length:19},(_,i)=>String.fromCharCode(65+i));
  let peak=0,active=0;
  const fs={
    listDirectory:()=>names,
    async stat(path) {
      const index=names.indexOf(path.at(-1));
      peak=Math.max(peak,++active);
      if (!(index%2)) await new Promise(resolve=>setImmediate(resolve));
      else await Promise.resolve();
      --active;
      if (index===2) return undefined; // Removed after listing.
      return {kind:"file",size:index};
    },
  };
  const q=metadataRequest(4096), scan={index:0};
  assert.equal((await queryDirectory(fs,"C:\\",scan,q)).status,0);
  assert.ok(peak>1 && peak<=8);
  assert.deepEqual(records(q.buffer),names.map((name,i)=>[name,BigInt(i)]).filter(([name])=>name!=="C"));
  assert.equal((await queryDirectory(fs,"C:\\",scan,q)).status,259);
});

test("stat calls respect aligned output capacity, single-entry reads and partial name retries",async () => {
  const calls=[],scan={index:0};
  const fs={listDirectory:()=>["a","b","c","long"],stat(path) {
    calls.push(path);
    return {kind:"file",size:1};
  }};
  const q=metadataRequest(138);
  assert.deepEqual(await queryDirectory(fs,"C:\\",scan,q),{status:0,values:[138]});
  assert.deepEqual(calls,["C:\\a","C:\\b"]);
  assert.deepEqual(records(q.buffer),[["a",1n],["b",1n]]);
  assert.equal((await queryDirectory(fs,"C:\\",scan,metadataRequest(256,{single:true}))).status,0);
  assert.deepEqual(calls.slice(2),["C:\\c"]);
  assert.deepEqual(await queryDirectory(fs,"C:\\",scan,metadataRequest(66)),{status:234,values:[66]});
  assert.equal(scan.index,3);
  assert.equal((await queryDirectory(fs,"C:\\",scan,q)).status,0);
  assert.deepEqual(records(q.buffer),[["long",1n]]);
});

test("a metadata error does not consume earlier batches, and exact searches stat only once",async () => {
  const scan={index:0}, q=metadataRequest(4096);
  const names=Array.from({length:12},(_,i)=>String(i));
  let denied=true, calls=0;
  const fs={listDirectory:()=>names,async stat(path) {
    ++calls;
    if (denied && path.endsWith("\\10")) throw Error("denied");
    return {kind:"file",size:42};
  }};
  await assert.rejects(queryDirectory(fs,"C:\\",scan,q),/denied/);
  assert.equal(scan.index,0);
  denied=false;
  assert.equal((await queryDirectory(fs,"C:\\",scan,q)).status,0);
  assert.equal(records(q.buffer).length,12);
  calls=0;
  const exact=metadataRequest(256,{mask:"readme.txt"});
  assert.equal((await queryDirectory({stat:fs.stat},"C:\\",{index:0},exact)).status,0);
  assert.deepEqual(records(exact.buffer),[["readme.txt",42n]]);
  assert.equal(calls,1);
});
