import assert from "node:assert/strict";
import test from "node:test";
import {frame} from "../../../vendor/unkernel/js/core/vk-host.ts";
import {createVulkanTransport} from "./vulkan-runtime.js";

function setup() {
  const links=[],painted=[];
  const transport=createVulkanTransport({
    connect(send,lose) {
      const link={send,lose,frames:[],feed(bytes){ this.frames.push(bytes); },close(){ this.closed=true; }};
      links.push(link);
      return link;
    }
  },(data,info)=>{painted.push([data.hwnd,info.image]);return true;});
  const request=data=>transport.request({pid:1,...data});
  const submit=(handle,msg,hwnd=0)=>request({command:2,handle,sequence:msg.r??0,hwnd,bytes:frame(msg)});
  return {links,painted,request,submit,transport};
}

test("Vulkan links enforce process ownership, frame length and matching replies",async()=>{
  const {links,request,submit,transport}=setup();
  const handle=await request({command:1});
  const packet={command:2,handle,sequence:1,bytes:frame({op:"hello",r:1})};
  assert.equal(await request({...packet,pid:2}),0);
  assert.equal(await request({...packet,bytes:packet.bytes.subarray(0,10)}),0);
  assert.equal(await request({...packet,hwnd:33}),0);
  assert.equal(await request({...packet,sequence:0}),0);
  assert.equal(links[0].frames.length,0);
  const pending=request(packet);
  assert.equal(await request(packet),0);
  const response=frame({r:1},Uint8Array.of(1,2,3));
  links[0].send(response);
  assert.deepEqual(await pending,response);
  assert.equal(await submit(handle,{op:"destroy",ids:[9]}),1);
  const second=request(packet);
  links[0].send(frame({r:2}));
  assert.equal(await second,0);
  assert.equal(links[0].closed,true);
  transport.dispose();
});

test("Vulkan resource batches preserve binary frame boundaries and validate before delivery",async()=>{
  const {links,request}=setup();
  const handle=await request({command:1});
  const a=frame({op:"writeBuffer",id:5},Uint8Array.of(4,3,2));
  const b=frame({op:"destroy",ids:[5]});
  const packet=(...frames)=>frame({op:"batch"},new Uint8Array(frames.flatMap(f=>[...f])));
  const send=(bytes,sequence=0)=>request({command:2,handle,sequence,hwnd:0,bytes});
  assert.equal(await send(packet(a,b)),1);
  assert.deepEqual(links[0].frames,[new Uint8Array([...a,...b])]);
  const excess=b.slice();
  new DataView(excess.buffer).setUint32(0,0xffffffff,true);
  for (const invalid of [
    packet(), packet(a,packet(b)), packet(a,b.subarray(0,5)), packet(a,b.subarray(0,-1)),
    packet(a,excess), packet(a,frame({op:"sync",r:9})), packet(a,frame({op:"present",image:5})),
  ]) assert.equal(await send(invalid),0);
  assert.equal(await send(frame({op:"batch",r:3},a),3),0);
  assert.equal(links[0].frames.length,1);
  assert.equal(await send(b),1);
});

test("Vulkan accepts complete large frames on independent guest links",async()=>{
  const {links,request,transport}=setup();
  const handles=await Promise.all(Array.from({length:20},()=>request({command:1})));
  assert.ok(handles.every(h=>h>0));
  assert.equal(new Set(handles).size,handles.length);
  const handle=handles.at(-1);
  const send=frame({op:"writeBuffer",r:7});
  // Allocate just one large packet. The binary payload follows the padded JSON.
  const bytes=new Uint8Array(send.length+64*1024*1024);
  bytes.set(send);
  const view=new DataView(bytes.buffer);
  view.setUint32(0,bytes.length-8,true);
  bytes[bytes.length-1]=42;
  const pending=request({command:2,handle,sequence:7,bytes});
  assert.equal(links.at(-1).frames.at(-1)?.at(-1),42);
  links.at(-1).send(bytes);
  assert.equal(await pending,bytes);
  view.setUint32(4,0xffffffff,true);
  assert.equal(await request({command:2,handle,sequence:7,bytes}),0);
  assert.equal(links.at(-1).frames.length,1);
  transport.dispose();
  assert.ok(links.every(link=>link.closed));
});

test("Win32 presentation consumes only the image from the current present",async()=>{
  const {links,painted,request,submit,transport}=setup();
  const h=await request({command:1}),msg={op:"present",r:4,image:25,readback:0};
  assert.equal(await submit(h,msg),0);
  assert.equal(await submit(h,{...msg,readback:1},55),0);
  const first=submit(h,msg,55);
  links[0].lastPresented={image:25};
  links[0].send(frame({r:4}));
  assert.deepEqual(await first,frame({r:4}));
  const stale=submit(h,msg,55);
  links[0].send(frame({r:4}));
  assert.equal(await stale,0);
  assert.deepEqual(painted,[[55,25]]);
  transport.dispose();
});

test("Guest exit, device loss and shutdown settle outstanding Vulkan waits",async()=>{
  const {links,request,submit,transport}=setup();
  const wait=async()=>submit(await request({command:1}),{op:"hello",r:1});
  const a=wait(),b=wait();
  await Promise.resolve();
  links[0].lose();
  assert.equal(await a,0);
  transport.release(1);
  assert.equal(await b,0);
  const c=wait();
  await Promise.resolve();
  transport.dispose();
  assert.equal(await c,0);
  assert.ok(links.every(l=>l.closed));
  assert.equal(await request({command:1}),0);
});
