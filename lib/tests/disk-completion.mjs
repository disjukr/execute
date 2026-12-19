import assert from "node:assert/strict";
import test from "node:test";
import {createDiskCompletions} from "../browser/disk-completion.js";

function setup() {
  const posted=[],released=[];
  const ports=createDiskCompletions({
    retainPort(tid,port) { return tid===16 && port===40 ? 301 : 0; },
    releasePort(port) { released.push(port); },
    post(...packet) { posted.push(packet); },
  });
  return {ports,posted,released};
}

test("disk completion association checks the owner, opening mode and port",()=>{
  const {ports,posted,released}=setup();
  ports.open(8,1,true);
  ports.open(12,1,false);
  assert.equal(ports.bind(12,16,1,40,2n),87);
  assert.equal(ports.bind(16,16,1,40,2n),6);
  assert.equal(ports.bind(8,16,1,99,2n),6);
  assert.equal(ports.bind(8,16,1,40,2n),0);
  assert.equal(ports.bind(8,16,1,40,3n),87);
  ports.success(12,1,0x80000000n,4);
  ports.success(8,1,0x100000000n,0);
  assert.deepEqual(posted,[[301,2n,0x100000000n,0,0]]);
  ports.release(8);
  ports.close(8,1);
  assert.deepEqual(released,[301]);
});

test("duplicated disk handles share completion modes and keep the port alive",()=>{
  const {ports,posted,released}=setup();
  ports.open(8,1,true);
  ports.duplicate(8,1,12,5,false);
  assert.equal(ports.bind(8,16,1,40,0x1ffffffffn),0);
  ports.duplicate(8,1,20,9,true);
  ports.success(8,1,99n,7);
  assert.equal(ports.modes(20,9,4),87);
  assert.equal(ports.modes(20,9,2),0);
  ports.success(12,5,123n,3);
  assert.deepEqual(posted,[[301,0x1ffffffffn,123n,0,3]]);
  assert.equal(ports.modes(12,5,1),0);
  ports.release(12);
  assert.deepEqual(released,[]);
  assert.equal(ports.modes(20,9,0),0);
  ports.success(20,9,456n,3);
  assert.equal(posted.length,1);
  ports.close(20,9);
  assert.deepEqual(released,[301]);
});
