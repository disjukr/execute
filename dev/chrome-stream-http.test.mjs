// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {streamRanges} from "./chrome-stream.mjs";
import {streamResponse} from "../lib/tests/chrome-stream.ts";

const player=new TextEncoder().encode("test player"),video=Uint8Array.of(1,2,3,4,5),audio=Uint8Array.of(9,8);
function get(path,headers="",tracks=[video],verb="GET") {
  const {path:record,header,body}=streamResponse(verb+" "+path+" HTTP/1.1\r\nHost: execute.test:8080\r\n"+
    headers+"\r\n\r\n",{player,tracks});
  const response=new TextDecoder().decode(header);
  assert.ok(response.endsWith("\r\n\r\n"));
  assert.ok(response.includes("Content-Length: "+body.length+"\r\n"));
  return {record,response,body};
}

test("the guest receives the selected player and ranges from its own media tracks",()=>{
  const page=get("/player");
  assert.match(page.response,/^HTTP\/1.1 200 OK\r\nContent-Type: text\/html/);
  assert.deepEqual(page.body,player);
  const mp4=get("/track/0","Range: bytes=1-3");
  assert.deepEqual(mp4.body,Uint8Array.of(2,3,4));
  assert.equal(mp4.record,"/track/0 bytes 1-3/5");
  assert.match(mp4.response,/^HTTP\/1.1 206 Partial Content\r\nContent-Type: video\/mp4/);
  assert.match(mp4.response,/Content-Range: bytes 1-3\/5\r\n/);
  const tracks=[video,audio];
  const picture=get("/track/0","range:bytes=4-4",tracks);
  assert.match(picture.response,/Content-Type: video\/webm/);
  assert.deepEqual(picture.body,Uint8Array.of(5));
  const sound=get("/track/1","RANGE: bytes=0-1",tracks);
  assert.match(sound.response,/Content-Type: audio\/webm/);
  assert.equal(sound.record,"/track/1 bytes 0-1/2");
  assert.deepEqual(sound.body,audio);
});

test("fail a whole download, duplicate header, malformed range or unrelated resource",()=>{
  for (const field of ["","Range: bytes=-2","Range: bytes=1-","Range: bytes=4-5","Range: bytes=3-2",
      "Range: bytes=1-2,3-4","Range: bytes=0-2\r\nrAnGe: bytes=2-3","Range: bytes=0-9007199254740993"]) {
    const part=get("/track/0",field);
    assert.equal(part.body.length,0);
    assert.match(part.response,/^HTTP\/1.1 416 /);
    assert.match(part.response,/Content-Range: bytes \*\/5\r\n/);
  }
  for (const path of ["/","/track/1","/track/00","/player?test","/track/../player","/chrome-inputs"])
    assert.match(get(path,"Range: bytes=0-1").response,/^HTTP\/1.1 404 /);
  assert.match(get("/player","",[video],"POST").response,/^HTTP\/1.1 404 /);
  const big=[new Uint8Array(262145)];
  assert.equal(get("/track/0","Range: bytes=0-262143",big).body.length,262144);
  assert.equal(get("/track/0","Range: bytes=0-262144",big).body.length,0);
});

test("each track needs independent, complete ranges on both sides of one minute",()=>{
  const first=["/player","/track/0 bytes 0-262143/262150","/track/1 bytes 0-49151/49155"];
  const all=[...first,"/track/1 bytes 49152-49154/49155","/track/0 bytes 262144-262149/262150"];
  const sizes=[262150,49155];
  assert.deepEqual(streamRanges(sizes,all,first),[
    {id:0,bytes:262150,parts:2,firstMinute:1},{id:1,bytes:49155,parts:2,firstMinute:1},
  ]);
  assert.throws(()=>streamRanges(sizes,all,all.slice(0,4)),/minute/);
  assert.throws(()=>streamRanges(sizes,all,first.slice(0,2)),/minute/);
  assert.throws(()=>streamRanges(sizes,all,first.slice(1)),/history/);
  assert.throws(()=>streamRanges(sizes,all.slice(0,4),first),/minute/);
  assert.throws(()=>streamRanges(sizes,[...all,all.at(-1)],first),/minute/);
  assert.throws(()=>streamRanges(sizes,[...all.slice(0,4),all[1]],first),/range on track 0/);
  assert.throws(()=>streamRanges(sizes,all.with(3,all[3].replace("49152","49153")),first),/range on track 1/);
});
