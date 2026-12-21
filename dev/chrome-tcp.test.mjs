// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {once} from "node:events";
import {Duplex, PassThrough, Readable} from "node:stream";
import {resolveSites, siteTransport} from "./chrome-tcp.mjs";
import {pinnedSites, siteReaders} from "../lib/tests/chrome-tcp.ts";

test("a new stream can read through an outstanding idle poll without spending credit twice",async()=>{
  const first=Promise.withResolvers(),idle=Promise.withResolvers();
  const batches=[];
  const readers=siteReaders(async(path,{headers})=>{
    const ids=headers["X-Connections"].split(",");
    batches.push(ids);
    if (batches.length===1) { first.resolve(); return idle.promise; }
    assert.deepEqual(ids,["media"]);
    return new Response(Uint8Array.of(11),{headers:{"X-Connection":"media"}});
  });
  const received=[];
  const pull=id=>readers.pull(id,{
    enqueue(bytes){ received.push([id,bytes[0]]); },
    error(error){ throw error; },
  });
  const old=pull("idle");
  await first.promise;
  await pull("media");
  assert.deepEqual(received,[["media",11]]);
  idle.resolve(new Response(Uint8Array.of(22),{headers:{"X-Connection":"idle"}}));
  await old;
  assert.deepEqual(received,[["media",11],["idle",22]]);
  assert.deepEqual(batches,[["idle"],["media"]]);
});

test("a failed read cannot deliver a chunk to another batch or cancel it",async()=>{
  const first=Promise.withResolvers(),idle=Promise.withResolvers();
  const readers=siteReaders(async(path,{headers})=>{
    if (headers["X-Connections"]==="first") { first.resolve(); return idle.promise; }
    return new Response(Uint8Array.of(42),{headers:{"X-Connection":"first"}});
  });
  const errors=[];
  const old=readers.pull("first",{error:e=>errors.push(e)});
  await first.promise;
  await readers.pull("second",{error:e=>errors.push(e)});
  assert.equal(errors.length,1);
  assert.match(errors[0].message,/Unexpected TCP socket/);
  readers.cancel("first",true);
  idle.resolve(new Response(Uint8Array.of(23),{headers:{"X-Connection":"first"}}));
  await old;
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(errors.length,1);
});

test("continuous reads do not wait for an idle peer on every chunk",async () => {
  const batches=[];
  const readers=siteReaders(async (path,{headers})=>{
    assert.equal(path,"peer/read");
    const ids=headers["X-Connections"].split(",");
    batches.push(ids);
    if (!ids.includes("video")) return new Response(null,{status:204});
    return new Response(Uint8Array.of(batches.length),{headers:{"X-Connection":"video"}});
  });
  function stream(id) {
    return new ReadableStream({
      pull(controller){ return readers.pull(id,controller); },
      cancel(){ readers.cancel(id,true); },
    }).getReader();
  }
  const video=stream("video"),idle=stream("idle");
  try {
    for(let i=1;i<=16;i++) {
      const {value}=await video.read();
      assert.equal(value[0],i);
    }
    // Replenishing video credit must still put other peers first.
    assert.deepEqual(batches[1],["idle","video"]);
  } finally {
    await video.cancel();
    await idle.cancel();
  }
});

test("an idle read batch cannot starve later browser connections", async () => {
  const batches=[];
  const readers=siteReaders(async (path,{headers})=>{
    const ids=headers["X-Connections"].split(",");
    batches.push(ids);
    assert.ok(ids.length<=16);
    if (batches.length>4) throw Error("No progress");
    if (!ids.includes("20")) return new Response(null,{status:204});
    return new Response(Uint8Array.of(42),{headers:{"X-Connection":"20"}});
  });
  const pulls=Array.from({length:21},(_,i)=>readers.pull(String(i),{
    enqueue(bytes) { assert.equal(i,20); assert.equal(bytes[0],42); },
    error(e) { throw e; },
  }));
  await pulls[20];
  for (let i=0;i<20;i++) readers.cancel(String(i),true);
  await Promise.all(pulls);
  assert.ok(batches.some(ids=>ids.includes("20")));
});

test("site mode is opt-in and resolves each allowed hostname once",async () => {
  const lookedUp=[];
  async function resolve(name,options) {
    assert.deepEqual(options,{family:4});
    lookedUp.push(name);
    return {address:"93.184.216.34"};
  }
  assert.deepEqual(await resolveSites(undefined,[],resolve),[]);
  await assert.rejects(resolveSites(undefined,["www.example.org"],resolve));
  for (const bad of ["http://example.org","https://example.org:8443","https://a:b@example.org/",
    "https://localhost","https://foo.internal","https://foo.local","https://127.0.0.1",
    "https://[::1]","https://0x7f000001","https://a..org","https://example.test/"])
    await assert.rejects(resolveSites(bad,[],resolve),/public hostname/);
  for (const bad of ["*.example.org","assets.example.org:443","user@assets.example.org","assets.example.org/"])
    await assert.rejects(resolveSites("https://example.org",[bad],resolve),/DNS names/);
  const sites=await resolveSites("https://example.org:443/a",["example.org","IMGS.example.org"],resolve);
  assert.deepEqual(lookedUp,["example.org","imgs.example.org"]);
  assert.deepEqual(sites.map(s => s.hostname),lookedUp);
});

test("pinned names resolve concurrently and keep their original indices",async()=>{
  const main=Promise.withResolvers(),resolved=[];
  const sites=resolveSites("https://example.org",["static.example.org","example.org"],async name=>{
    resolved.push(name);
    if (name==="example.org") return main.promise;
    return {address:"93.184.216.35"};
  });
  assert.deepEqual(resolved,["example.org","static.example.org"]);
  main.resolve({address:"93.184.216.34"});
  assert.deepEqual((await sites).map(s=>s.address),["93.184.216.34","93.184.216.35"]);
});

test("reject private and special-use DNS answers",async () => {
  for (const address of ["127.0.0.2","0.0.0.0","10.0.1.2","100.64.0.1","192.168.1.5","169.254.169.254",
    "172.31.255.255","203.0.113.7","192.0.2.16","198.19.0.1","224.0.0.1","255.255.255.255","::1","x"])
    await assert.rejects(resolveSites("https://example.org",[],() => ({address})),/non-public/);
});

function fixture(options) {
  const attempts=[];
  const sites=[{hostname:options?.youtubeMedia ? "www.youtube.com" : "example.org",address:"93.184.216.34"},
    {hostname:"cdn.example.org",address:"93.184.216.35"}];
  const transport=siteTransport(options?.publicWeb ? [] : sites,options => {
    const sent=[];
    const socket=new Duplex({
      read(){},
      write(chunk,_,callback){ sent.push(chunk); callback(); },
    });
    socket.setTimeout=(ms,callback) => {
      assert.equal(ms,60000);
      if (callback) socket.once("timeout",callback);
      else socket.refreshes=(socket.refreshes ?? 0)+1;
    };
    attempts.push({options,socket,sent});
    return socket;
  },options);
  function request(method,path,body,headers={}) {
    const req=Readable.from(body ? [body] : []);
    req.method=method;
    req.headers={"content-length":String(body?.length || 0),...headers};
    const res=new PassThrough();
    res.writeHead=function(code,headers) {
      Object.assign(res,{code,headers,headersSent:true});
      return res;
    };
    transport.handle(req,res,"tests/peer/"+path);
    return res;
  }
  const read=(...ids)=>request("POST","read",undefined,{"x-connections":ids.join(",")});
  return {transport,attempts,request,read};
}

test("web browsing pins public DNS answers and binds sockets to HTTP or HTTPS",async () => {
  assert.equal(fixture().request("POST","resolve/example.org").code,404);
  assert.equal(fixture().request("POST","0/http/").code,404);
  assert.throws(()=>siteTransport([{}],undefined,{publicWeb:true}),/pinned/);
  const resolved=[];
  const {transport,attempts,request}=fixture({publicWeb:true,resolve:async name=>{
    resolved.push(name);
    return {address:name==="private.example.org" ? "192.168.0.1" : "93.184.216.37"};
  }});
  const lookup=async name=>{
    const r=request("POST","resolve/"+name);
    const parts=[];
    for await (const chunk of r) parts.push(chunk);
    return r.code===200 ? JSON.parse(Buffer.concat(parts)) : r.code;
  };
  assert.equal(request("POST","0/").code,404);
  assert.equal(request("GET","resolve/example.org").code,404);
  for (const invalid of ["localhost","a.local","127.0.0.1","0x7f000001","name@example.org",
    "example.org:443","example.org/","example.org%2F","example.org?x","example.org#x"])
    assert.equal(await lookup(invalid),404);
  assert.deepEqual(resolved,[]);
  assert.equal(await lookup("private.example.org"),404);
  const site={index:0,address:"93.184.216.37"};
  assert.deepEqual(await Promise.all([lookup("example.org"),lookup("example.org")]),[site,site]);
  assert.deepEqual(await lookup("example.org"),site);
  assert.deepEqual(resolved,["private.example.org","example.org"]);
  assert.equal(request("POST","0/8080/").code,404);
  assert.equal(attempts.length,0);
  for (const [path,port,other] of [["0/",443,"0/http/"],["0/http/",80,"0/"]]) {
    const r=request("POST",path);
    const {socket,options}=attempts.at(-1);
    assert.deepEqual(options,{host:site.address,port,family:4,allowHalfOpen:true,noDelay:true});
    socket.emit("connect");
    const id=r.headers["X-Connection"];
    assert.equal(request("DELETE",other+id).code,404);
    assert.equal(request("DELETE",path+id).code,204);
  }
  transport.close();
});

test("guest DNS keeps distinct pinned peers across subnets and out-of-order replies",async()=>{
  const names=Array.from({length:300},(_,i)=>"s"+i+".example.org");
  const sites=await resolveSites("https://www.example.org",names,async()=>({address:"93.184.216.37"}));
  const pins=pinnedSites(sites.map(s=>s.hostname));
  assert.equal(pins.resolve("www.example.org"),"192.0.2.16");
  assert.equal(pins.resolve(names[237]),"192.0.2.254");
  assert.equal(pins.resolve(names[238]),"10.0.0.1");
  for (const [index,{hostname:name}] of sites.entries())
    assert.deepEqual(pins.peer(pins.resolve(name)),{index,name});
  assert.equal(pins.peer("192.0.2.255"),undefined);
  assert.equal(pins.peer("10.0.1.1"),undefined);
  const a=pins.add("a.example.org",302),b=pins.add("b.example.org",301);
  assert.deepEqual(pins.peer(a),{index:302,name:"a.example.org"});
  assert.deepEqual(pins.peer(b),{index:301,name:"b.example.org"});
  assert.equal(pins.add("b.example.org",301),b);
  assert.equal(pins.add("b.example.org",304),undefined);
  assert.equal(pins.add("other.example.org",302),undefined);
  assert.equal(pins.add("other.example.org",NaN),undefined);
});

test("video edge discovery is opt-in, public and pinned before opening TCP", async () => {
  const name="rr4---sn-oguelnsr.googlevideo.com";
  assert.equal(fixture().request("POST","media/"+name).code,404);
  assert.throws(()=>siteTransport([{hostname:"example.org"}],undefined,{youtubeMedia:true}),/requires/);
  const resolved=[];
  const flaky="r1---sn-extra.googlevideo.com";
  let retries=0;
  const {attempts,request,transport}=fixture({youtubeMedia:true,resolve:async host=>{
    resolved.push(host);
    if (host===flaky && ++retries===1) throw Error("Temporary DNS failure");
    return {address:host.startsWith("rr2-") ? "10.0.0.1" : "93.184.216.37"};
  }});
  for (const invalid of ["googlevideo.com","other.googlevideo.com",name+".example.org",name+":443",
    name+"/",name+"?a",name+"@localhost","rr1---sn-test.youtube.com","0.0.0.0"])
    assert.equal(request("POST","media/"+invalid).code,404);
  assert.equal(request("GET","media/"+name).code,404);
  assert.equal(resolved.length,0);
  async function lookup(host) {
    const r=request("POST","media/"+host);
    const parts=[];
    for await (const chunk of r) parts.push(chunk);
    return r.code===200 ? Number(Buffer.concat(parts)) : -1;
  }
  assert.deepEqual(await Promise.all([lookup(name),lookup(name)]),[2,2]);
  assert.deepEqual(resolved,[name]);
  assert.equal(await lookup("rr2---sn-oguelnsr.c.youtube.com"),-1);
  assert.equal(await lookup("rr3---sn-ijo3g-bh2e.c.youtube.com"),3);
  for (let i=0;i<40;i++) assert.equal(await lookup("r1---sn-test"+i+".googlevideo.com"),4+i);
  assert.deepEqual(await Promise.all([lookup(flaky),lookup(flaky)]),[-1,-1]);
  assert.equal(await lookup(flaky),44);
  assert.equal(await lookup(flaky),44);
  assert.equal(retries,2);
  assert.equal(resolved.length,45);
  assert.equal(await lookup(name),2);
  assert.equal(attempts.length,0);
  request("POST","24/");
  assert.equal(attempts[0].options.host,"93.184.216.37");
  assert.equal(transport.stats[24].hostname,"r1---sn-test20.googlevideo.com");
  assert.equal(request("POST","45/").code,404);
  assert.equal(request("POST","02/").code,404);
  transport.close();
});

test("TCP connections stay bound to the selected port and site through writes and shutdown",async () => {
  const {attempts,request,transport,read}=fixture();
  for (const name of ["","0/other","0/1/","9/","www.example.org/","1/?x","1/.."])
    assert.equal(request("POST",name).code,404);
  assert.equal(attempts.length,0);
  const reply=request("POST","1/");
  const {options,socket,sent}=attempts[0];
  assert.deepEqual(options,{host:"93.184.216.35",port:443,family:4,allowHalfOpen:true,noDelay:true});
  socket.emit("connect");
  assert.equal(reply.code,200);
  const token=reply.headers["X-Connection"];
  const path="1/"+token;
  assert.equal(request("POST","0/"+token,Buffer.from("test")).code,404);
  assert.equal(request("GET",path).code,405);
  assert.equal(request("POST",path,Buffer.alloc(65537)).code,413);
  const bytes=Buffer.from([0,255,0,7]);
  const write=request("POST",path,bytes);
  await once(write,"finish");
  assert.equal(write.code,204);
  assert.deepEqual(Buffer.concat(sent),bytes);
  const incoming=read(token);
  const data=once(incoming,"data");
  socket.push(bytes);
  assert.deepEqual((await data)[0],bytes);
  assert.equal(incoming.headers["X-Connection"],token);
  const fin=request("POST",path);
  await once(fin,"finish");
  assert.equal(socket.writableEnded,true);
  assert.equal(request("POST",path,bytes).code,405);
  assert.equal(request("DELETE",path).code,204);
  assert.equal(socket.destroyed,true);
  assert.equal(request("DELETE",path).code,404);
  assert.equal(transport.stats[1].received,bytes.length);
  assert.equal(transport.stats[1].sent,bytes.length);
});

test("media checkpoints separate idle closures, transport errors and client shutdown",async ()=>{
  const host="rr3---sn-example.googlevideo.com";
  const {attempts,request,transport}=fixture({youtubeMedia:true,resolve:async()=>({address:"93.184.216.37"})});
  const reply=request("POST","media/"+host);
  const [index]=await once(reply,"data");
  assert.equal(index.toString(),"2");
  const before=transport.mediaSnapshot();
  for (const event of ["timeout","error",null]) {
    const req=request("POST","2/");
    const {socket}=attempts.at(-1);
    socket.emit("connect");
    if (event==="error") socket.emit("error",Object.assign(Error("refused"),{code:"ECONNREFUSED"}));
    else if (event) socket.emit(event);
    else request("DELETE","2/"+req.headers["X-Connection"]);
    assert.ok(socket.destroyed);
  }
  assert.deepEqual(before.map(s=>s.hostname),[host]);
  assert.equal(before[0].connections,0);
  assert.equal(before[0].idleTimeouts,0);
  const [after]=transport.mediaSnapshot();
  assert.equal(after.connections,3);
  assert.equal(after.idleTimeouts,1);
  assert.equal(after.errors,1);
  assert.equal(after.refused,1);
  assert.equal(transport.stats[0].errors,0);
  transport.close();
});

test("read batch size does not restrict live sockets and aborts release their own connections",async () => {
  const {attempts,request,transport}=fixture();
  const replies=Array.from({length:16},() => request("POST","0/"));
  const extra=request("POST","1/");
  assert.equal(attempts.length,17);
  attempts[16].socket.emit("connect");
  assert.equal(extra.code,200);
  const {socket}=attempts[0];
  const closed=once(socket,"close");
  socket.destroy();
  await closed;
  assert.equal(replies[0].code,502);
  const stream=request("POST","1/");
  assert.equal(attempts.length,18);
  const last=attempts[17].socket;
  const aborted=once(last,"close");
  stream.destroy();
  await aborted;
  transport.close();
  assert.ok(attempts.every(a => a.socket.destroyed));
});

test("multiplexed reads honor backpressure, cancellation, EOF and idle peers",async () => {
  const {attempts,request,transport,read}=fixture();
  const ids=Array.from({length:9},(_,i)=>{
    const response=request("POST","0/");
    attempts[i].socket.emit("connect");
    return response.headers["X-Connection"];
  });
  const sockets=attempts.map(a=>a.socket);
  assert.equal(read().code,400);
  assert.equal(read("other").code,400);
  assert.equal(read(ids[0],ids[0]).code,400);
  const aborted=read(...ids);
  const closed=once(aborted,"close");
  aborted.destroy();
  await closed;
  assert.ok(sockets.every(tcp=>!tcp.listenerCount("readable") && !tcp.destroyed));
  const idle=read(...ids);
  await once(idle,"finish");
  assert.equal(idle.code,204);
  assert.ok(sockets.every(tcp=>tcp.refreshes===2));
  assert.ok(sockets.every(tcp=>!tcp.listenerCount("readable")));
  const first=read(...ids);
  sockets[8].push(Buffer.alloc(65537,1));
  const data=await once(first,"data");
  assert.equal(data[0].length,65536);
  assert.equal(first.headers["X-Connection"],ids[8]);
  assert.equal(sockets[8].readableLength,1);
  sockets[0].push(Buffer.from([7]));
  const second=read(...ids);
  assert.equal(second.headers["X-Connection"],ids[0]);
  assert.equal(second.read()[0],7);
  const tail=read(ids[8]);
  assert.deepEqual(tail.read(),Buffer.from([1]));
  const end=read(...ids);
  sockets[1].push(null);
  await once(end,"finish");
  assert.equal(end.code,410);
  assert.equal(end.headers["X-Connection"],ids[1]);
  assert.ok(sockets.every(tcp=>!tcp.listenerCount("readable")));
  assert.equal(transport.stats[0].received,65538);
  transport.close();
});
