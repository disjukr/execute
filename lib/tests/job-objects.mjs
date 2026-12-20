import assert from 'node:assert/strict';
import {runInNewContext} from 'node:vm';

export function checkJobObjects(read) {
  const server=new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const [create,change,wait,close,resume]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_EVENT_CREATE,RPC_EVENT_CHANGE,RPC_OBJECT_WAIT,RPC_NATIVE_OBJECT_CLOSE,RPC_THREAD_RESUME])');
  const result=()=>Array.from(new Uint32Array(server.memory.buffer,server.result(),5));
  const action=(tid,...args)=>server.jobAction(tid,...args)>>>0;
  const info=()=>new Uint32Array(server.memory.buffer,server.jobBuffer(),36);
  assert.equal(server.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(server.jobObject(tid,0,0,0x1f003f,0,0),0);
  const job=result()[0];
  assert.equal(action(tid,1,job,0xffffffff,0),0x123);
  info().fill(0);
  info()[4]=0x2008; // kill on last close and two active processes
  info()[10]=2;
  assert.equal(action(tid,5,job,9,144),0);
  assert.equal(action(tid,4,job,9,143),0xc0000004);
  assert.equal(action(tid,4,job,9,144),0);
  assert.equal(info()[4],0x2008);
  assert.equal(info()[10],2);

  // Only a listed, inheritable handle is shared with the child. Its
  // EVENT_MODIFY_STATE grant doesn't allow a wait or a rights upgrade.
  assert.equal(server.call(tid,create,0x1f0003,5),0);
  const original=result()[0];
  const [queryObject,queryDebugPort]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_OBJECT_INFO,RPC_PROCESS_DEBUG_PORT])');
  function typeName(handle) {
    assert.equal(server.call(tid,queryObject,handle,2),0);
    const offset=server.objectType();
    const fields=new Uint32Array(server.memory.buffer,offset,6);
    assert.ok(fields[3] && fields[4] && fields[5]<96);
    return String.fromCharCode(...new Uint16Array(server.memory.buffer,offset+24,fields[5]/2));
  }
  assert.equal(typeName(original),'Event');
  assert.equal(typeName(-1),'Process');
  assert.equal(typeName(-2),'Thread');
  assert.equal(server.call(tid,queryObject,original,0),0);
  assert.deepEqual(result().slice(0,2),[0x1f0003,1]);
  assert.equal(server.call(tid,queryDebugPort,original,0)>>>0,0xc0000024);
  assert.equal(server.duplicateObject(tid,-1,original,-1,2,2,0),0);
  const event=result()[0];
  assert.equal(server.duplicateObject(tid,-1,event,-1,0x100000,0,0)>>>0,0xc0000022);
  const inherited=[event];
  for (let i=0;i<1024;i++) {
    assert.equal(server.duplicateObject(tid,-1,original,-1,2,2,0),0);
    inherited.push(result()[0]);
  }
  assert.ok(server.inheritBuffer(1));
  const buffer=server.inheritBuffer(inherited.length)>>>0;
  assert.ok(buffer);
  new Uint32Array(server.memory.buffer,buffer,inherited.length).set(inherited);
  assert.equal(server.create(tid,0,0,true,inherited.length+1)>>>0,0xc000000d);
  assert.equal(server.create(tid,0,0,true,inherited.length),0);
  const [child,childThread,childPid,childTid]=result();
  assert.equal(typeName(child),'Process');
  assert.equal(typeName(childThread),'Thread');
  assert.equal(server.call(tid,queryDebugPort,child,0),0);
  assert.equal(result()[0],0);
  assert.equal(server.call(childTid,change,original,1)>>>0,0xc0000008);
  assert.equal(server.call(childTid,change,inherited.at(-1),1),0);
  for (const handle of inherited.slice(1)) {
    assert.equal(server.call(childTid,close,handle,0),0);
    assert.equal(server.call(tid,close,handle,0),0);
  }
  assert.equal(server.call(childTid,change,event,1),0);
  assert.equal(server.call(childTid,wait,event,0)>>>0,0xc0000022);
  assert.equal(server.call(tid,wait,original,0),0);
  assert.equal(server.call(childTid,close,event,0),0);
  assert.equal(server.call(tid,change,event,0),0);
  // A mutex has no EVENT_MODIFY_STATE. A mixed request keeps SYNCHRONIZE.
  assert.equal(server.createMutant(tid,0,0x1f0001,0,0,0),0);
  const mutex=result()[0];
  assert.equal(server.duplicateObject(tid,-1,mutex,child,0x100002,0,0),0);
  const waiter=result()[0];
  assert.equal(server.call(tid,resume,childThread,0),0);
  assert.equal(server.call(childTid,wait,waiter,0),0);
  assert.equal(server.duplicateObject(childTid,-1,waiter,-1,1,0,0)>>>0,0xc0000022);
  assert.equal(server.call(childTid,close,waiter,0),0);
  assert.equal(server.call(tid,close,mutex,0),0);
  assert.equal(action(tid,2,job,child,0),0);
  assert.equal(action(childTid,1,0,-1,0),0x124);
  assert.equal(action(tid,1,job,child,0),0x124);
  assert.equal(server.create(childTid,0,0,0,0,1)>>>0,0xc0000022);
  assert.equal(server.create(childTid),0);
  const [,,grandchildPid,grandchildTid]=result();
  assert.equal(action(grandchildTid,1,0,-1,0),0x124);
  assert.equal(server.create(childTid)>>>0,0xc0000044);
  assert.equal(action(tid,4,job,3,24),0);
  assert.deepEqual(Array.from(info().slice(0,6)),[2,2,childPid,0,grandchildPid,0]);
  assert.equal(server.call(tid,wait,job,0),0x102);
  assert.equal(server.call(tid,close,job,0),0);
  const exits=[Number(server.takeJobExit()),Number(server.takeJobExit())];
  assert.deepEqual(exits.sort((a,b)=>a-b),[childPid,grandchildPid]);
  assert.equal(server.takeJobExit(),0n);
  assert.equal(server.call(tid,wait,child,0),0);

  // The job list must take effect before returning the suspended thread.
  assert.equal(server.jobObject(tid,0,0,0x1f003f,0,0),0);
  const startupJob=result()[0];
  assert.equal(server.duplicateObject(tid,-1,startupJob,-1,4,0,0),0);
  const queryOnly=result()[0];
  assert.equal(server.create(tid,0,0,0,0,0,queryOnly)>>>0,0xc0000022);
  assert.equal(server.create(tid,0,0,0,0,0,startupJob),0);
  const [worker,thread,workerPid,workerTid]=result();
  assert.equal(action(tid,1,startupJob,worker,0),0x124);
  info().fill(0);
  info()[4]=8;
  assert.equal(action(tid,5,startupJob,9,144),0);
  assert.equal(server.create(workerTid)>>>0,0xc0000044);
  assert.equal(server.create(tid,0,0,0,0,0,startupJob)>>>0,0xc0000044);
  assert.equal(action(tid,1,startupJob,worker,0),0x124);
  const [setToken,getToken]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_SET_THREAD_TOKEN,RPC_GET_THREAD_TOKEN])');
  assert.equal(server.call(tid,setToken,thread,0),0);
  assert.deepEqual(result().slice(0,2),[workerPid,workerTid]);
  assert.equal(server.duplicateObject(tid,-1,thread,-1,0x800,0,0),0);
  const inspect=result()[0];
  assert.equal(server.call(tid,setToken,inspect,0)>>>0,0xc0000022);
  assert.equal(server.call(tid,getToken,inspect,0),0);
  assert.deepEqual(result().slice(0,2),[workerPid,workerTid]);
  const [memory,readOp,writeOp,queryOp]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_CHILD_MEMORY,CHILD_READ,CHILD_WRITE,CHILD_QUERY])');
  assert.equal(server.call(tid,memory,worker,writeOp),0);
  assert.equal(result()[0],workerPid);
  assert.equal(server.duplicateObject(tid,-1,worker,-1,0x10,0,0),0);
  const reader=result()[0];
  assert.equal(server.call(tid,memory,reader,readOp),0);
  assert.equal(server.call(tid,memory,reader,writeOp)>>>0,0xc0000022);
  assert.equal(server.call(tid,memory,reader,queryOp)>>>0,0xc0000022);
  const [stop,run,terminate,exitCode]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_PROCESS_SUSPEND,RPC_PROCESS_RESUME,RPC_TERMINATE_TARGET,RPC_PROCESS_EXIT_CODE])');
  for (const op of [stop,run,terminate])
    assert.equal(server.call(tid,op,reader,0)>>>0,0xc0000022);
  assert.equal(server.call(tid,stop,worker,0),0);
  assert.equal(result()[0],workerPid);
  assert.equal(server.threadSuspended(workerPid,workerTid),1);
  assert.equal(server.call(tid,run,worker,0),0);
  assert.equal(server.threadSuspended(workerPid,workerTid),1);
  assert.equal(server.call(tid,resume,thread,0),0);
  assert.equal(result()[0],1);
  assert.equal(server.threadSuspended(workerPid,workerTid),0);
  assert.equal(server.call(tid,terminate,worker,37),0);
  assert.equal(result()[0],0);
  assert.equal(server.takeJobExit(),(37n<<32n)|BigInt(workerPid));
  assert.equal(server.call(tid,wait,worker,0),0);
  assert.equal(server.call(tid,exitCode,worker,0),0);
  assert.equal(result()[0],37);
  assert.ok(server.liveThread(pid,tid));
  server.finishProcess(pid,0);
}
