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
