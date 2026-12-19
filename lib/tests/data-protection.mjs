import assert from "node:assert/strict";
import { test } from "node:test";
import { GuestMemoryProtection, protectGuestData } from "../browser/data-protection.js";

const newKey=()=>crypto.subtle.generateKey({name:"AES-GCM",length:256},false,["encrypt","decrypt"]);

test("memory protection is length preserving, authenticated and scoped to one process", async ()=>{
  const process=new GuestMemoryProtection(),other=new GuestMemoryProtection();
  const input=crypto.getRandomValues(new Uint8Array(32)),output=new SharedArrayBuffer(32);
  assert.equal(await process.protect({input,output}),0);
  const sealed=new Uint8Array(output).slice();
  assert.notDeepEqual(sealed,input);
  assert.equal(await process.protect({input,output}),0);
  assert.notDeepEqual(new Uint8Array(output),sealed);
  const open={input:sealed,output,decrypt:true};
  const before=new Uint8Array(output).slice();
  assert.equal(await other.protect(open),13);
  const changed=sealed.slice();
  changed[23]^=1;
  assert.equal(await process.protect({...open,input:changed}),13);
  assert.deepEqual(new Uint8Array(output),before);
  assert.equal(await process.protect(open),0);
  assert.deepEqual(new Uint8Array(output),input);
  assert.equal(await process.protect({...open,input:sealed.slice()}),0);
  assert.deepEqual(new Uint8Array(output),input);
  assert.equal(await process.protect({input:input.slice(0,17),output:new SharedArrayBuffer(17)}),87);
  assert.equal(await process.protect({input,output:new SharedArrayBuffer(16)}),87);
});

test("a guest profile can reopen authenticated data with its own key",async ()=>{
  const key=await newKey();
  const input=Uint8Array.of(4,0,0,0,65,0,66,0,0,255,0,12);
  const entropy=Uint8Array.of(3,1,4,1,5);
  const output=new SharedArrayBuffer(input.length+32);
  const protect={input,entropy,output};
  assert.equal(await protectGuestData(undefined,protect),50);
  assert.equal(await protectGuestData(key,protect),0);
  const sealed=new Uint8Array(output).slice();
  assert.equal(await protectGuestData(key,protect),0);
  assert.notDeepEqual(new Uint8Array(output),sealed);
  const open={input:sealed,entropy,output:new SharedArrayBuffer(input.length),decrypt:true};
  assert.equal(await protectGuestData(structuredClone(key),open),0);
  assert.deepEqual(new Uint8Array(open.output),input);
  const unchanged=new Uint8Array(open.output).fill(0xaa).slice();
  assert.equal(await protectGuestData(await newKey(),open),13);
  assert.equal(await protectGuestData(key,{...open,entropy:new Uint8Array()}),13);
  for (const index of [0,4,16,sealed.length-1]) {
    const changed=sealed.slice();
    changed[index]^=1;
    assert.equal(await protectGuestData(key,{...open,input:changed}),13);
  }
  assert.deepEqual(new Uint8Array(open.output),unchanged);
  assert.equal(await protectGuestData(key,{...open,output:new SharedArrayBuffer(1)}),87);
});
