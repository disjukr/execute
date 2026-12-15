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
