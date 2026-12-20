import assert from 'node:assert/strict';
import {shellWatchBroker, attachDirectoryWatchHost, createDirectoryWatchClient, directoryChangeBroker} from '../browser/shell-watch-broker.ts';

const deferred=()=>{
  let resolve;
  const promise=new Promise(done=>resolve=done);
  return {promise,resolve};
};
const queue=[], watchers=[];
const owner={pid:7,tid:11,hwnd:28};
const expected={path:'C:\\Watch',recursive:false};
const live=new Set([owner.hwnd]);
const channel=new MessageChannel();
const host=attachDirectoryWatchHost(channel.port1,{
  readFile(){},
  async watchDirectory(path,{signal,recursive}) {
    assert.deepEqual({path,recursive:!!recursive},expected);
    const gate=deferred();
    let next;
    const stream={gate, signal, returns:0,
      publish(value) { assert.ok(next);next.resolve({done:false,value});next=undefined; },
      [Symbol.asyncIterator](){return this;},
      next(){ next=deferred();return next.promise; },
      async return(){ ++stream.returns;next?.resolve({done:true});return {done:true}; },
    };
    watchers.push(stream);
    await gate.promise;
    return stream;
  },
});
const client=createDirectoryWatchClient(channel.port2);
const broker=shellWatchBroker(channel.port2,{
  alive({pid,tid,hwnd}) { return pid===7 && tid===11 && live.has(hwnd); },
  post(owner,message,cookie) { queue.push({owner,message,cookie});return true; },
},client);
const eventStates=[];
const directory=directoryChangeBroker(client,(pid,handle,signaled)=>{
  if (pid!==owner.pid || handle!==36) return false;
  eventStates.push(signaled);
  return true;
});
async function until(check) {
  for(let i=0;i<80;++i) {
    const value=check();
    if (value) return value;
    await new Promise(resolve=>setTimeout(resolve,5));
  }
  throw Error('watch fixture timed out');
}
try {
  const options={...expected,message:0x52f,mask:0x2807};
  assert.equal(broker.open({...owner,tid:12},options).status,6);
  const denied=broker.open(owner,options).id;
  const first=await until(()=>watchers[0]);
  const opening=broker.ready(owner.pid,denied);
  assert.equal(await broker.ready(owner.pid+1,denied),6);
  assert.equal(broker.unsubscribe(owner.pid,owner.tid+1,denied),6);
  assert.equal(broker.unsubscribe(owner.pid,owner.tid,denied),0);
  assert.equal(await opening,995);
  assert.ok(first.signal.aborted);
  first.gate.resolve();

  let ready=false;
  const masked=broker.open(owner,options).id;
  const scoped=broker.open(owner,{...options,message:0x52d,mask:0x7ffffff8}).id;
  const a=broker.ready(owner.pid,masked), b=broker.ready(owner.pid,scoped).then(status=>{ready=true;return status;});
  const [item,view]=await until(()=>watchers.length===3 && watchers.slice(1));
  assert.equal(ready,false);
  assert.equal(queue.length,0);
  item.gate.resolve();view.gate.resolve();
  assert.equal(await a,0);assert.equal(await b,0);
  await new Promise(resolve=>setTimeout(resolve,10));
  item.publish({kind:'rescan'});
  view.publish({kind:'rescan'});
  const packet=await until(()=>queue[0]);
  assert.equal(packet.message,0x52d);
  assert.equal(queue.length,1);
  assert.ok(packet.cookie>=0x80000000);
  assert.equal(broker.read(owner.pid,owner.tid,packet.cookie),undefined); // not dequeued
  broker.dequeue({...owner,hwnd:29},packet.message,packet.cookie);
  assert.equal(broker.read(owner.pid,owner.tid,packet.cookie),undefined); // wrong HWND
  broker.dequeue(owner,packet.message,packet.cookie);
  assert.equal(broker.read(owner.pid,owner.tid+1,packet.cookie),undefined);
  assert.deepEqual(broker.read(owner.pid,owner.tid,packet.cookie),{
    event:0x1000,paths:[expected.path],folder:true,watch:scoped,
  });
  assert.equal(broker.read(owner.pid,owner.tid,packet.cookie),undefined);
  assert.equal(broker.unsubscribe(owner.pid,owner.tid,scoped),0);
  await until(()=>view.signal.aborted);
  // A live HWND closure cancels the still-online second subscription.
  live.delete(owner.hwnd);
  broker.release(owner.pid,owner.tid,owner.hwnd);
  await until(()=>item.signal.aborted);
  assert.equal(broker.unsubscribe(owner.pid,owner.tid,masked),6);
  assert.equal(queue.length,1);
  assert.equal(await until(()=>first.returns),1);

  assert.equal(await directory.open(owner.pid+1,36,expected.path,1,false),6);
  assert.equal(await directory.open(owner.pid,36,expected.path,0,false),87);
  assert.equal(await directory.open(owner.pid,36,expected.path,0x100,false),50);
  let directoryReady=false;
  const opened=directory.open(owner.pid,36,expected.path,1,false).then(status=>{directoryReady=true;return status;});
  const fileWatch=await until(()=>watchers[3]);
  assert.equal(directoryReady,false);
  fileWatch.gate.resolve();
  assert.equal(await opened,0);
  await new Promise(resolve=>setTimeout(resolve,10));
  fileWatch.publish({kind:'added',entryKind:'directory',path:expected.path+'\\Folder'});
  await new Promise(resolve=>setTimeout(resolve,10));
  assert.deepEqual(eventStates,[false]);
  fileWatch.publish({kind:'added',entryKind:'file',path:expected.path+'\\first.txt'});
  await until(()=>eventStates[1]);
  fileWatch.publish({kind:'removed',entryKind:'file',path:expected.path+'\\first.txt'});
  assert.equal(directory.next(owner.pid+1,36),6);
  assert.equal(directory.next(owner.pid,36),0);
  await until(()=>eventStates[3]);
  assert.deepEqual(eventStates,[false,true,false,true]);
  directory.close(owner.pid,36);
  await until(()=>fileWatch.signal.aborted);
  assert.equal(directory.next(owner.pid,36),6);
  // Each registration may have a posted message. Dequeued packets belong to
  // the receiver until it reads them or cancels the registration.
  queue.length=0;
  live.add(owner.hwnd);
  const start=watchers.length;
  const many=Array.from({length:65},()=>broker.open(owner,{...options,mask:0x1000}));
  assert.ok(many.every(w=>w.status===0));
  await until(()=>watchers.length===start+many.length);
  const feeds=watchers.slice(start);
  for (const feed of feeds) feed.gate.resolve();
  for (const w of many) assert.equal(await broker.ready(owner.pid,w.id),0);
  for (const feed of feeds) feed.publish({kind:"rescan"});
  await until(()=>queue.length===many.length);
  const packets=queue.splice(0);
  for (const packet of packets) broker.dequeue(owner,packet.message,packet.cookie);
  for (let i=0;i<9;i++) {
    feeds[0].publish({kind:"rescan"});
    const packet=await until(()=>queue.shift());
    broker.dequeue(owner,packet.message,packet.cookie);
    packets.push(packet);
  }
  for (const {cookie} of packets) assert.equal(broker.read(owner.pid,owner.tid,cookie).event,0x1000);
  for (const {id} of many) assert.equal(broker.unsubscribe(owner.pid,owner.tid,id),0);
  await until(()=>feeds.every(feed=>feed.signal.aborted));
} finally {
  host.dispose();
  channel.port1.close();channel.port2.close();
}
console.log('Scoped Shell watch readiness, mask filtering, guest cookie ownership and cancellation passed');
