import assert from "node:assert/strict";
import {test} from "node:test";
import {createConsoleDriver} from "../browser/guest-console.js";
import {createGuestPipes} from "../browser/guest-pipes.js";

function session() {
  const respond=(caller,status,values=[])=>{
    assert.equal(caller.status,undefined,"complete each operation once");
    Object.assign(caller,{status,values});
  };
  const driver=createConsoleDriver(respond);
  const pipes=createGuestPipes(respond);
  function open(name,root) {
    const caller={};
    pipes.request(32,caller,{op:"pipeOpen",access:0xc0000000,inherit:1,name,root});
    assert.equal(caller.status,0);
    return caller.values[0];
  }
  const handle=open("\\Device\\ConDrv\\Server");
  const ref=open("\\Reference",handle);
  pipes.inherit(32,100,{inherit:true,handles:[handle]},driver);
  const pty=pipes.inherit(32,108,{inherit:false,handles:[],console:ref},driver);
  assert.equal(driver.connect(pty,108,112,"C:\\Windows\\System32\\cmd.exe","C:\\Home"),true);
  function device(code,args={},pid=100) {
    const caller={};
    driver.device(pid,caller,{handle,code,...args});
    return caller;
  }
  const receive=args=>{
    const output=new SharedArrayBuffer(144);
    const reply=device(0x500006,{output,...args});
    const words=new Uint32Array(output);
    const ids=new BigUint64Array(output);
    return {reply,ids,words,output};
  };
  const connectReply={id:1n,offset:0,status:0,information:24,
    bytes:new Uint8Array(new BigUint64Array([0x4000n,0x4010n,0x4020n]).buffer)};
  return {driver,device,receive,connectReply,pipes,ref,handle,open};
}

test("ConDrv hands off a real pipe reference, defers I/O until connection, and isolates object cookies",()=>{
  const {driver,device,receive,connectReply}=session();
  const request={},output=new SharedArrayBuffer(12);
  driver.issue(108,request,2,{fn:7,input:Uint8Array.of(42,43,44),output});
  assert.equal(request.status,undefined);
  const connect=receive();
  assert.equal(connect.reply.status,0);
  assert.deepEqual([...connect.ids.slice(0,3)],[1n,108n,112n]);
  assert.deepEqual([...connect.words.slice(6,9)],[1,1340,24]);
  const body=new SharedArrayBuffer(1340);
  assert.equal(device(0x50000f,{id:1n,offset:0,output:body},108).status,6);
  assert.equal(device(0x50000f,{id:1n,offset:1,output:body}).status,87);
  assert.equal(device(0x50000f,{id:1n,offset:0,output:body}).status,0);
  const text=offset=>new TextDecoder("utf-16le").decode(
    new Uint8Array(body,offset+2,new DataView(body).getUint16(offset,true)));
  assert.equal(text(558),"cmd.exe");
  assert.equal(text(816),"C:\\Home");
  const next=receive(connectReply);
  assert.deepEqual([...next.ids.slice(0,3)],[2n,0x4000n,0x4020n]);
  assert.deepEqual([...next.words.slice(6,9)],[7,3,12]);
  assert.deepEqual([...new Uint8Array(next.output,40,3)],[42,43,44]);
  assert.equal(device(0x500013,{id:2n,offset:11,bytes:Uint8Array.of(1,2)}).status,87);
  assert.equal(device(0x500013,{id:2n,offset:8,bytes:Uint8Array.of(1,2)}).status,0);
  assert.equal(device(0x50000b,{id:2n,status:0,information:2,offset:0,bytes:Uint8Array.of(3)}).status,0);
  assert.deepEqual(request,{status:0,values:[0,2]});
  assert.equal(new Uint8Array(output)[0],3);
  assert.deepEqual([...new Uint8Array(output,8,2)],[1,2]);
  assert.equal(device(0x50000b,{id:2n}).status,1168);
  driver.release(108);
  assert.equal(receive().words[6],2);
  assert.equal(receive().reply.status,undefined,"a server read must not spin after disconnect");
});

test("server exit releases pending and in-flight console calls",()=>{
  for (const connected of [false,true]) {
    const {driver,receive,connectReply}=session();
    receive();
    const request={};
    driver.issue(108,request,1,{fn:6,input:new Uint8Array(),output:new SharedArrayBuffer(4)});
    if (connected) assert.equal(receive(connectReply).ids[2],0x4010n);
    driver.release(100);
    assert.equal(request.status,109);
    driver.release(108);
    assert.equal(driver.attached(108),false);
  }
});

test("the final ConDrv read ends only after disconnect completes and all references close",()=>{
  const {driver,pipes,receive,connectReply}=session();
  receive();
  const disconnect=receive(connectReply);
  pipes.release(32);
  assert.equal(disconnect.reply.status,undefined,"the child still holds the reference");
  driver.release(108);
  pipes.release(108);
  assert.equal(disconnect.words[6],2);
  const other=receive();
  assert.equal(other.reply.status,undefined,"another reader cannot exit before the disconnect reply");
  const next=receive({id:disconnect.ids[0],status:0,information:0});
  assert.equal(other.reply.status,233);
  assert.equal(next.reply.status,233);
});

test("FreeConsole respects independent and duplicated handles to the same console",()=>{
  const {driver,pipes,ref,handle,open,receive,connectReply}=session();
  const second=open("\\Reference",handle);
  const duplicate={};
  pipes.request(32,duplicate,{op:"pipeDuplicate",handle:second,same:true});
  assert.equal(duplicate.status,0);
  const close=handle=>{
    const reply={};
    pipes.request(32,reply,{op:"fileClose",handle});
    assert.equal(reply.status,0);
  };
  close(ref);
  receive();
  const disconnect=receive(connectReply);
  pipes.freeConsole(108,ref);
  driver.detach(108);
  assert.equal(disconnect.words[6],2);
  const waiting=receive({id:disconnect.ids[0],status:0,information:0});
  assert.equal(waiting.reply.status,undefined);
  close(second);
  assert.equal(waiting.reply.status,undefined);
  close(duplicate.values[0]);
  assert.equal(waiting.reply.status,233);
});

test("a client exiting during connection releases the server's new object",()=>{
  const {driver,receive,connectReply}=session();
  receive();
  driver.release(108);
  const next=receive(connectReply);
  assert.equal(next.words[6],2);
  assert.equal(next.ids[1],0x4000n);
});

test("a refused connection can be the last attachment to a server",()=>{
  const {driver,pipes,receive}=session();
  const connect=receive();
  const waiting=receive({id:connect.ids[0],status:0xc0000022,information:0});
  pipes.release(32);
  pipes.release(108);
  assert.equal(waiting.reply.status,undefined);
  driver.release(108);
  assert.equal(waiting.reply.status,233);
});

test("AttachConsole shares a standalone stream until the final detach",()=>{
  const {driver}=session();
  assert.equal(driver.attach(216,212,220,"",""),6);
  assert.equal(driver.allocate(212),true);
  assert.equal(driver.attach(216,212,220,"",""),0);
  assert.equal(driver.attach(216,212,220,"",""),5);
  driver.release(212);
  assert.equal(driver.attached(216),true);
  const reply={};
  driver.issue(216,reply,1,{fn:6,input:new Uint8Array(),output:new SharedArrayBuffer(4)});
  assert.deepEqual(reply,{status:0,values:[0,0]});
  driver.detach(216);
  assert.equal(driver.attached(216),false);
});

test("GetConsoleDisplayMode queries the console server or a windowed stream",()=>{
  const {driver,receive,connectReply,device}=session();
  const input=new Uint8Array(new Uint32Array([0x03000011,4,99]).buffer);
  const output=new SharedArrayBuffer(4),flags=new Uint32Array(output);
  const call={fn:7,input,output};
  const server={},stream={},invalid={};
  receive();
  driver.issue(108,server,0,call);
  const request=receive(connectReply);
  assert.deepEqual([...request.words.slice(10,13)],[0x03000011,4,99]);
  device(0x50000b,{id:request.ids[0],status:0,information:0,offset:0,bytes:Uint8Array.of(1,0,0,0)});
  assert.equal(server.status,0);
  assert.equal(flags[0],1);
  assert.equal(driver.allocate(212),true);
  driver.issue(212,stream,0,call);
  assert.equal(stream.status,0);
  assert.equal(flags[0],0);
  input[4]=2;
  driver.issue(212,invalid,0,call);
  assert.equal(invalid.status,87);
});

test("FreeConsole cancels a pending read and allows a fresh stream",()=>{
  const {driver,receive,connectReply}=session();
  assert.equal(driver.allocate(108),false);
  receive();
  const request={};
  driver.issue(108,request,1,{fn:6,input:new Uint8Array(),output:new SharedArrayBuffer(4)});
  const read=receive(connectReply);
  assert.equal(read.ids[2],0x4010n);
  driver.detach(108);
  assert.equal(request.status,995);
  assert.equal(driver.attached(108),false);
  assert.equal(driver.allocate(108),true);
  assert.equal(driver.interactive(108),false);
  assert.equal(driver.allocate(108),false);
  const empty={};
  driver.issue(108,empty,1,{fn:6,input:new Uint8Array(),output:new SharedArrayBuffer(4)});
  assert.deepEqual(empty,{status:0,values:[0,0]});
  driver.release(108);
  driver.release(100);
});
