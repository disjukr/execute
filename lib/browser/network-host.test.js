import {test} from 'node:test';
import assert from 'node:assert/strict';
import {setImmediate as next} from 'node:timers/promises';
import {createGuestNetwork} from './network-host.js';

function fixture(adapter) {
  const state=new Int32Array(new SharedArrayBuffer(4*(1+256*5)));
  const address=new Uint8Array(28);
  address.set([2,0,0,80,192,0,2,3]);
  const network=createGuestNetwork(adapter);
  const buffer=new SharedArrayBuffer(28+65536);
  const request=(action,options={})=>network.request(1,state,{
    action,serial:42,slot:0,family:2,address,buffer,...options,
  });
  return {network,state,request,buffer};
}

test('DNS filters families, bounds output, preserves scopes and cancels on exit',async()=>{
  const pending=Promise.withResolvers();
  const {request,network,buffer}=fixture({async resolve(host,{signal}){
    if (host==='late.test') {
      signal.addEventListener('abort',()=>pending.resolve(['192.0.2.1']));
      return pending.promise;
    }
    return ['invalid','host.test','192.0.2.9','fe80::abcd%3','::ffff:192.0.2.9',...Array(80).fill('::1')];
  }});
  assert.deepEqual(await request('resolve',{host:'a.test',family:23}),{status:0,values:[64]});
  const bytes=new Uint8Array(buffer);
  assert.deepEqual([...bytes.subarray(22,28)],[171,205,3,0,0,0]);
  assert.deepEqual([...bytes.subarray(46,52)],[255,255,192,0,2,9]);
  const lookup=request('resolve',{host:'late.test'});
  network.release(1);
  assert.deepEqual(await lookup,{status:10050});
  assert.equal(bytes[0],23);
});

test('a late connect cannot publish over a socket that reused its slot',async()=>{
  const dial=Promise.withResolvers();
  let closed=false;
  const {request,state,network}=fixture({
    connectTcp(){return dial.promise;},
    async openUdp(){
      return {readable:new ReadableStream(),close(){}};
    }
  });
  await request('connect');
  assert.equal(state[3],1);
  await request('close');
  await request('udp',{serial:43});
  dial.resolve({close(){closed=true;}});
  await next();
  assert.equal(closed,true);
  assert.equal(state[2],43);
  assert.equal(state[3],2);
  assert.equal((await request('close')).status,10038);
  network.release();
  assert.equal((await request('connect')).status,10050);
});

test('TCP joins chunks, peeks without consuming, preserves writes after peer EOF',async()=>{
  const events=[];
  const {network,request,state,buffer}=fixture({
    async connectTcp({ip,port}){
      assert.equal(ip,'192.0.2.3');
      assert.equal(port,80);
      return {
        readable:new ReadableStream({start(c){
          c.enqueue(Uint8Array.of(1,2));
          c.enqueue(Uint8Array.of(3,4));
          c.close();
        }}),
        writable:new WritableStream({write(bytes){events.push(...bytes);},close(){events.push('fin');}}),
        close(){events.push('closed');}
      };
    }
  });
  await request('connect');
  await next();
  assert.equal(state[4],4);
  assert.equal(state[3],2|4|8);
  for (const peek of [true,false]) {
    assert.deepEqual(await request('receive',{length:3,peek}),{status:0,values:[3]});
    assert.deepEqual([...new Uint8Array(buffer,28,3)],[1,2,3]);
  }
  assert.equal(state[4],1);
  assert.deepEqual(await request('receive',{length:8}),{status:0,values:[1]});
  assert.equal(state[3],2|8);
  await request('send',{bytes:Uint8Array.of(4)});
  await request('shutdown');
  await next();
  assert.deepEqual(events,[4,'fin']);
  await request('close');
  await next();
  assert.deepEqual(events,[4,'fin','closed']);
  network.release();
});

test('TCP writes apply backpressure and drain in order across closesocket',async()=>{
  const gate=Promise.withResolvers(),events=[];
  const {request,state,network}=fixture({async connectTcp(){
    return {
      readable:new ReadableStream(),
      writable:new WritableStream({
        async write(bytes){await gate.promise;events.push(bytes[0]);},
        close(){events.push('fin');}
      }),
      close(){events.push('closed');}
    };
  }});
  await request('connect');
  for (let i=0;i<16;i++) {
    const bytes=new Uint8Array(65536);
    bytes[0]=i;
    assert.equal((await request('send',{bytes})).status,0);
  }
  assert.equal(state[3]&2,0);
  assert.equal((await request('send',{bytes:Uint8Array.of(1)})).status,10035);
  await request('close');
  gate.resolve();
  await next();
  assert.deepEqual(events,[...Array.from({length:16},(_,i)=>i),'fin','closed']);
  network.release();
});

test('connected UDP filters foreign packets and preserves zero-length datagrams',async()=>{
  let controller;
  const {network,request,state}=fixture({async openUdp(){
    return {readable:new ReadableStream({start(c){controller=c;}}),close(){controller.close();}};
  }});
  await request('udp');
  await request('peer');
  for (const port of [99,80]) controller.enqueue({from:{ip:'192.0.2.3',port},bytes:new Uint8Array()});
  await next();
  assert.equal(state[4],0);
  assert.equal(state[3],2|4);
  assert.deepEqual(await request('receive',{length:1}),{status:0,values:[0]});
  assert.equal(state[3],2);
  assert.equal((await request('receive',{length:1})).status,10035);
  network.release();
});
