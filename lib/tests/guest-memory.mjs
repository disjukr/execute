import assert from 'node:assert/strict';
import { once } from 'node:events';
import { Worker } from 'node:worker_threads';
import { PagedCpu } from '../../pulmu/runtime/js/paged.mjs';
import { FAULT, LOCK, LOCK_MASK, PC, STOP } from '../../pulmu/runtime/js/flat.mjs';

export function guestCore(module,maximum=262144n,hooks) {
  const browser = {
    memory: new WebAssembly.Memory({ address: 'i64', initial: 256n, maximum, shared: true }),
  };
  for (const { name, kind } of WebAssembly.Module.imports(module)) {
    if (kind === 'function') browser[name] = () => { throw Error(name); };
  }
  // No other worker can map memory in this test.
  browser.beginMapping=browser.endMapping=()=>{};
  Object.assign(browser,hooks);
  const core = new WebAssembly.Instance(module, { browser }).exports;
  core.initializeProcessMemory();
  assert.equal(core.init(0x140000000n, 0x140001000n, 32, 36, 0n, 0n),0);
  core.commandBuffer();
  return core;
}

// Four real process instances reach different pages in the same group.
// The winner deliberately holds the fill open until its peers have arrived.
async function raceImagePage(module,memory,base) {
  const state=new Int32Array(new SharedArrayBuffer(16));
  async function reader() {
    const {parentPort,workerData}=await import('node:worker_threads');
    const {module,memory,base,state,stack,index}=workerData;
    const browser={memory};
    for(const {kind,name} of WebAssembly.Module.imports(module))
      if(kind==='function') browser[name]=()=>{throw Error(name)};
    browser.fillImage=(id,offset,dest,size)=>{
      if (id!==41 || size!==65536 || offset!==0x4f600) throw Error('wrong PE transfer');
      Atomics.add(state,1,1);
      while (Atomics.load(state,0)<4) {
        const n=Atomics.load(state,0);
        if (n<4) Atomics.wait(state,0,n);
      }
      new Uint8Array(memory.buffer,Number(dest),size).fill(0x38);
    };
    const cpu=new WebAssembly.Instance(module,{browser}).exports;
    cpu.__stack_pointer.value=stack;
    Atomics.add(state,0,1);
    Atomics.notify(state,0);
    const address=base+BigInt(index*4096);
    if (cpu.gather(address,0n,1)!==0x38n) throw Error('uninitialized page');
    cpu.scatter(address,0n,1,BigInt(0x40+index));
    parentPort.postMessage(1);
  }
  const workers=[];
  try {
    for(let index=0;index<4;++index) {
      const stack=(memory.grow(1n)+1n)*65536n;
      workers.push(new Worker('('+reader.toString()+')()',{
        eval:true,workerData:{module,memory,base,state,stack,index},
      }));
    }
    await Promise.all(workers.map(worker=>once(worker,'message')));
    assert.equal(Atomics.load(state,1),1);
  } finally {
    await Promise.all(workers.map(worker=>worker.terminate()));
  }
}

// One private image containing an unaligned start, full demand groups
// and a short tail. The PE table points to file bytes, not guest RVAs.
async function checkImagePages(module) {
  const va=0x27000000n, raw=0x600, length=0x82000, size=0x83000, handle=41;
  const file=Buffer.alloc(raw+length);
  const nt=0x80, opt=nt+24, sec=opt+240;
  file.writeUInt16LE(0x5a4d,0);
  file.writeUInt32LE(nt,60);
  file.writeUInt32LE(0x4550,nt);
  file.writeUInt16LE(1,nt+6);
  file.writeUInt16LE(240,nt+20);
  file.writeUInt16LE(0x20b,opt);
  file.writeUInt32LE(length,sec+8);
  file.writeUInt32LE(4096,sec+12);
  file.writeUInt32LE(length,sec+16);
  file.writeUInt32LE(raw,sec+20);
  file.writeUInt32LE(0xe0000020,sec+36);
  for (let i=0;i<length;++i) file[raw+i]=(i*43+(i>>16))&255;
  let refs=0, forgotten=0;
  const loaded=new Set(), snapshot=Buffer.from(file);
  function copy(off,dest,n) {
    const target=new Uint8Array(core.memory.buffer,Number(dest),n);
    target.set(snapshot.subarray(off,off+n));
  }
  const core=guestCore(module,undefined,{
    readImage:copy,
    pinImage(id,add) {
      assert.equal(id,handle);
      refs+=add?1:-1;
      assert(refs===0 || refs===1);
    },
    fillImage(id,off,dest,n) {
      assert.equal(id,handle);
      assert.equal(refs,1);
      assert.equal(n,65536);
      assert(!loaded.has(off));
      loaded.add(off);
      copy(off,dest,n);
    },
    forgetMappedImage(base) { assert.equal(base,va); ++forgotten; },
  });
  core.pulmuPrepareLowPages();
  const frame=()=>lowFrame(core,va+0x13000n);
  const expect=rva=>BigInt(snapshot[raw+rva-4096]);
  const read=rva=>core.gather(va,BigInt(rva),1);
  function map() {
    loaded.clear();
    assert.equal(core.mapImage(va,size,512,file.length,handle),va);
    assert.equal(refs,1);
    assert.equal(loaded.size,0);
  }
  map();
  assert.equal(read(4096),expect(4096));
  assert.equal(read(size-1),expect(size-1));
  assert.equal(loaded.size,0);
  const packet=core.imageNameVA();
  function protect(rights) {
    core.scatter(packet,0n,8,va+0x13000n);
    core.scatter(packet,8n,8,4096n);
    assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,rights,packet+16n),0);
  }
  protect(4);
  assert.equal(frame(),0n,"a deferred image group needs a fill even after reprotection");
  protect(1);
  assert.equal(core.pulmuPage(va+0x13000n,4),-1n);
  assert.equal(loaded.size,0);
  protect(0x20);
  const code=core.pulmuPage(va+0x13000n,4);
  assert.notEqual(code,-1n);
  assert.equal(new Uint8Array(core.memory.buffer,Number(code),1)[0],Number(expect(0x13000)));
  assert.equal(loaded.size,1);
  assert.equal(read(0x1ffff),expect(0x1ffff));
  assert.equal(frame(),0n);
  protect(4);
  assert.equal(frame(),code);
  protect(0x20);
  assert.equal(frame(),0n);
  core.scatter(va,0x2e103n,1,0x55n);
  assert.equal(read(0x2e103),0x55n);
  assert.equal(read(0x2e104),expect(0x2e104));
  assert.equal(loaded.size,2);
  const contiguous=core.linearRead(va+0x3ffffn,2n);
  assert.notEqual(contiguous,0n);
  assert.equal(loaded.size,4);
  for(const rva of [0x3ffff,0x40000]) assert.equal(read(rva),expect(rva));
  await raceImagePage(module,core.memory,va+0x50000n);
  for(let i=0;i<4;++i) assert.equal(read(0x50000+4096*i),BigInt(0x40+i));
  core.release_mapped_image(va);
  assert.equal(refs,0);
  assert.equal(forgotten,1);
  assert.equal(loaded.size,4);
  assert.equal(core.pulmuPage(va+0x10000n,4),-1n);
  // Reuse the same VA. The previous private dirty byte must be gone.
  snapshot.fill(0xa5,raw);
  map();
  assert.equal(read(0x2e103),0xa5n);
  core.release_mapped_image(va);
  assert.equal(refs,0);
  assert.equal(forgotten,2);
  // Recycle a dirty mapping for a partial last sector and a BSS tail.
  // Only the file-backed prefix may skip zeroing in the frame allocator.
  const short=0x23019;
  snapshot.writeUInt32LE(short,sec+16);
  loaded.clear();
  assert.equal(core.mapImage(va,size,512,raw+short,handle),va);
  assert.equal(read(4096+short-1),0xa5n);
  for (const rva of [4096+short,0x24200,0x25fff,0x50000,size-1])
    assert.equal(read(rva),0n);
  core.scatter(va,0x1fff9n,1,0x7bn);
  core.release_mapped_image(va);
  assert.equal(refs,0);
  snapshot.writeUInt32LE(0,sec+20);
  assert.equal(core.mapImage(va,size,512,file.length,handle),va);
  for (const rva of [4096,0x1fff9,0x2e103,size-1]) assert.equal(read(rva),0n);
  assert.equal(refs,0);
  core.release_mapped_image(va);
  snapshot.writeUInt32LE(raw,sec+20);
  snapshot.writeUInt32LE(length,sec+16);
  // An invalid section after a valid one must roll back its pins too.
  snapshot.writeUInt16LE(2,nt+6);
  snapshot.writeUInt32LE(size+4096,sec+40+8);
  assert.equal(core.mapImage(va,size,512,file.length,handle),0n);
  assert.equal(refs,0);
}

// Step through the native process boundary without a JIT. The PC
// accessor must see an in-flight write to the execution frame, and the
// Windows service must preserve the complete register file on re-entry.
function checkThreadFrame(module) {
  const initialPC = 0x140001000n;
  const slots = [0, 9, 15, 26, 27, 56, 57, 72, 73, 86, 87, 88, 89, 118, 119];
  const flags = [1n, 0n, 1n, 1n, 0n, 1n, 0x202n];
  const value = i => 0x123456789abcdef0n + 37n * BigInt(i);
  let calls = 0;
  const core = guestCore(module, undefined, {
    yieldCpu() {},
    pulmuRun(frame, budget) {
      const cpu = new BigUint64Array(core.memory.buffer, Number(frame), 128);
      assert.equal(cpu[16], initialPC + BigInt(calls));
      assert.equal(cpu[58], 0x1f80n);
      assert.equal(cpu[59], 0x37fn);
      assert.equal(cpu[124], 0n);
      assert.equal(cpu[125], 0n);
      if (!calls) {
        for (const i of slots) cpu[i] = value(i);
        cpu.set(flags, 17);
      } else {
        for (const i of slots) assert.equal(cpu[i], value(i), "frame slot " + i);
        assert.deepEqual(Array.from(cpu.subarray(17, 24)), flags);
      }
      cpu[16] += 1n;
      assert.equal(core.pc(), cpu[16], "the host and CPU share one live instruction pointer");
      calls++;
      return budget;
    },
  });
  for (let i = 1; i <= 3; i++) {
    assert.equal(core.step(), 0);
    assert.equal(calls, i);
    assert.equal(core.pc(), initialPC + BigInt(i));
  }
}

function lowFrame(core,va) {
  const index=new Uint32Array(core.memory.buffer,Number(core.pulmuLowPages()),1<<20);
  return BigInt(index[Number(va>>12n)])<<12n;
}

// Enter the process at real slice boundaries, with a test dispatcher in
// place of the compiler. Only the running CPU may cache a translation.
function checkPrivateTranslations(module) {
  let inspect;
  const core=guestCore(module,undefined,{
    yieldCpu() {},
    pulmuRun(frame,budget) {
      const tags=new BigUint64Array(core.memory.buffer,Number(frame)+core.pulmuTagOffset(),64);
      inspect(tags);
      inspect=undefined;
      return budget;
    },
  });
  function slice(fn) {
    inspect=fn;
    assert.equal(core.step(),0);
    assert.equal(inspect,undefined);
  }
  const va=0x31400000n,packet=core.imageNameVA();
  function prepare(size=4096n,base=va) {
    core.scatter(packet,0n,8,base);
    core.scatter(packet,8n,8,size);
  }
  prepare();
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
  let host;
  const frame=()=>lowFrame(core,va);
  assert.equal(core.pulmuLowPages(),0n);
  core.pulmuPrepareLowPages();
  const index=core.pulmuLowPages();
  assert.notEqual(index,0n);
  core.pulmuPrepareLowPages();
  assert.equal(core.pulmuLowPages(),index);
  slice(tags=>{
    host=core.pulmuPage(va,1);
    assert.notEqual(host,-1n);
    assert.equal(frame(),host,"the first scan includes existing private pages");
    assert(tags.includes(va|3n),"one dirty private PTE certifies both rights");
    assert.equal(core.pulmuPage(va,2),host);
  });
  slice(tags=>{
    assert(tags.includes(va|3n),"unchanged mapping retained both permissions");
    assert.equal(core.pulmuPage(va,2),host);
  });
  prepare();
  assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,2,packet+16n),0);
  assert.equal(frame(),0n);
  slice(tags=>{
    assert(!tags.includes(va|3n));
    assert.equal(core.pulmuPage(va,2),-1n);
    assert.equal(core.pulmuPage(va,1),host);
    assert(tags.includes(va|1n));
  });
  prepare();
  assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,0x20,packet+16n),0);
  slice(tags=>{
    assert.equal(frame(),0n);
    assert.equal(core.pulmuPage(va,4),host);
    assert(!tags.includes(va|1n),"an instruction fetch grants no data translation");
    const epoch=core.pulmuEpoch();
    assert.equal(core.pulmuPage(va+60n,1),host);
    assert(tags.includes(va|1n),"a private RX page supplies a read-only data tag");
    assert.equal(core.pulmuPage(va+60n,2),-1n);
    assert.equal(core.pulmuEpoch(),epoch);
  });
  slice(tags=>{
    assert(tags.includes(va|1n));
    assert.equal(core.pulmuPage(va+4n,1),host);
    assert.equal(core.pulmuPage(va,2),-1n);
  });
  prepare();
  assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,1,packet+16n),0);
  slice(tags=>{
    assert(!tags.some(tag=>(tag&~3n)===va),"revoking RX clears the data tag");
    assert.equal(core.pulmuPage(va,1),-1n);
    assert.equal(core.pulmuPage(va,4),-1n);
  });
  prepare();
  assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,0x40,packet+16n),0);
  slice(tags=>{
    assert.equal(core.pulmuPage(va,1),host);
    const epoch=core.pulmuEpoch();
    assert.equal(frame(),0n);
    assert.equal(core.pulmuPage(va,2),host|1n);
    assert.equal(core.pulmuPage(va,2),host|1n);
    assert.equal(core.pulmuEpoch(),epoch+2n,"each write to executable code must notify");
    assert(!tags.some(tag=>(tag&~3n)===va),"never cache writable executable aliases");
  });
  prepare();
  assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,4,packet+16n),0);
  assert.equal(frame(),host);
  const high=va+(1n<<32n);
  prepare(4096n,high);
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
  assert.equal(frame(),host);
  prepare(0n,high);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
  assert.equal(frame(),host);
  prepare(0n);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
  assert.equal(frame(),0n);
  prepare();
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x203000,4),0);
  slice(tags=>{
    assert.notEqual(core.pulmuPage(va,1),-1n);
    assert.equal(frame(),0n);
    assert.equal(core.pulmuPage(va,2),-1n,"first write requires write-watch handling");
    assert(tags.includes(va|1n));
  });
  core.scatter(va,0n,1,1n);
  slice(tags=>{
    const host=core.pulmuPage(va,2);
    assert.equal(frame(),0n,"a dirty write-watch page can be armed again");
    assert.notEqual(host,-1n);
    assert(tags.includes(va|3n));
    assert.equal(core.pulmuPage(va,1),host);
  });
  prepare(0n);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
  slice(()=>{
    assert.equal(core.pulmuPage(va,1),-1n);
    assert.equal(core.pulmuPage(va,2),-1n);
  });
}

// Change the suffix of a cached instruction from a second instance.
// The writer queues after the first checkpoint, while a slice owns the
// old mapping. The next step must see the new bytes or an execute fault.
async function raceCodePage(module, core, Execution, packet, tail, check) {
  async function writer() {
    const {parentPort,workerData}=await import('node:worker_threads');
    const {module,memory,stack,packet,tail,queued}=workerData;
    const execution=new ProcessExecution(2);
    const browser={memory};
    for (const {kind,name} of WebAssembly.Module.imports(module))
      if (kind==='function') browser[name]=()=>{throw Error(name);};
    browser.beginMapping=()=>execution.beginMapping();
    browser.endMapping=()=>execution.endMapping();
    const peer=new WebAssembly.Instance(module,{browser}).exports;
    peer.__stack_pointer.value=stack;
    execution.attach(peer);
    execution.release();
    const wait=execution.wait.bind(execution);
    execution.wait=(index,count)=>{
      if (index===0 && count===1) {
        Atomics.store(queued,0,1);
        Atomics.notify(queued,0);
      }
      wait(index,count);
    };
    function protect(rights) {
      peer.scatter(packet,0n,8,tail);
      peer.scatter(packet,8n,8,4096n);
      const status=peer.NtProtectVirtualMemory(-1n,packet,packet+8n,rights,packet+16n);
      if (status) throw Error('protect: '+status);
    }
    parentPort.on('message',value=>{
      execution.acquire();
      execution.beginMapping();
      try {
        if (value===null) protect(1);
        else {
          protect(4);
          peer.scatter(tail,0n,4,value);
          protect(0x20);
        }
      } finally {
        execution.endMapping();
        execution.release();
      }
      parentPort.postMessage('changed');
    });
  }
  const memory=core.memory,stack=(memory.grow(1n)+1n)*65536n;
  const queued=new Int32Array(new SharedArrayBuffer(4));
  const state=new Int32Array(core.memory.buffer,Number(core.mappingControl()),2);
  const peer=new Worker(Execution.toString()+'\n('+writer.toString()+')()',{
    eval:true,workerData:{module,memory,stack,packet,tail,queued},
  });
  try {
    // Include RX -> RX with different bytes and a return to the original.
    let previous=0x71234567n;
    check(previous);
    for (const value of [0x8965bcedn,null,0x327a0931n,0x71234567n]) {
      const epoch=core.pulmuEpoch();
      check(previous,()=>{
        Atomics.store(queued,0,0);
        peer.postMessage(value);
        assert.notEqual(Atomics.wait(queued,0,0,5000),'timed-out');
        assert.equal(core.pulmuEpoch(),epoch);
      });
      check(value);
      assert.deepEqual(await once(peer,'message',{signal:AbortSignal.timeout(5000)}),['changed']);
      assert.deepEqual(Array.from(state),[1,0]);
      assert.equal(core.pulmuCodeCurrent(tail-4096n,epoch),0);
      previous=value;
    }
  } finally {
    await peer.terminate();
  }
}

// Exercise the production tag table and low page index from inside a CPU
// lease. A stale translation can bypass pulmuPage, even when probing the
// PTE directly returns the right answer.
async function checkLiveTranslations(module,compiler,tier,longMode,soleThread,Execution) {
  const execution=new Execution(1);
  const maximum=262144n,pc=0x53000000n,va=0x31400000n,high=va+(1n<<32n);
  let slice,cpu;
  const core=guestCore(module,maximum,{
    beginMapping() { if (execution.state) execution.beginMapping(); },
    endMapping() { if (execution.state) execution.endMapping(); },
    pollMapping() { execution.checkpoint(); },
    yieldCpu() { execution.checkpoint(); },
    pulmuRun(frame,budget) {
      const f=new BigUint64Array(core.memory.buffer,Number(frame),128);
      const saved=f.slice();
      if (!cpu) cpu=new PagedCpu(compiler,{frame,space,maximum,
        lock:f[LOCK],lockMask:f[LOCK_MASK],versionedLocks:true,soleThread,
        longMode,tier,trace:true,warmup:1,follow:"observed",deopt:true});
      else cpu.bindFrame(frame);
      slice(f);
      execution.releaseCpuLease();
      assert.ok(Atomics.load(execution.state,0)>0);
      f.set(saved);
      return budget;
    },
  });
  core.pulmuPrepareLowPages();
  execution.attach(core);
  const space={memory:core.memory,page:core.pulmuPage,epoch:core.pulmuEpoch,
    codeVersion:core.pulmuEpoch,epochAddress:core.pulmuEpochAddress(),
    codeCurrent:core.pulmuCodeCurrent,mappingEpoch:core.pulmuMappingEpoch,
    tagOffset:core.pulmuTagOffset(),lowPages:core.pulmuLowPages,
    bindCpuLease:execution.bindCpuLease.bind(execution)};
  const packet=core.imageNameVA();
  function prepare(base,size=4096n) {
    core.scatter(packet,0n,8,base);
    core.scatter(packet,8n,8,size);
  }
  function allocate(base,size) {
    prepare(base,size);
    assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
    assert.equal(core.gather(packet,0n,8),base);
  }
  function protect(base,rights) {
    prepare(base);
    assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,rights,packet+16n),0);
  }
  allocate(pc,8192n);
  allocate(va);
  allocate(high);
  // mov eax,[ecx] / mov [ecx],eax / mov eax,imm32 straddling two pages.
  // Each instruction is followed by a jump back to the same entry.
  const load=pc,store=pc+32n,split=pc+4095n;
  core.scatter(load,0n,4,0xfceb018bn);
  core.scatter(store,0n,4,0xfceb0189n);
  core.scatter(split,0n,1,0xb8n);
  core.scatter(split,1n,4,0x12345678n);
  core.scatter(split,5n,2,0xf9ebn);
  core.scatter(va,0n,4,0x1234n);
  core.scatter(high,0n,4,0x5678n);
  for (const base of [pc,pc+4096n,va,high]) protect(base,0x20);
  const sentinel=0x11335577n;
  function check(entry,want,stop=0n,fault=0n,{budget=2n,addr=va,collide=false,beforeRun}={}) {
    slice=f=>{
      beforeRun?.();
      if (collide) assert.notEqual(core.pulmuPage(high,1),-1n);
      f[PC]=entry;
      f[1]=addr;
      f[0]=entry===load && !stop ? 0xdeadbeefn : sentinel;
      f[STOP]=f[FAULT]=0n;
      const n=cpu.run(budget);
      assert.deepEqual([n,f[PC],f[0],f[STOP],f[FAULT]],
        [stop?0n:budget,entry,want,stop,fault],
        "Tier "+tier+" longMode="+longMode+" soleThread="+soleThread+
        " at "+entry.toString(16)+" data "+addr.toString(16));
    };
    assert.equal(core.step(),0);
  }
  check(load,0x1234n,0n,0n,{budget:8n});
  check(load,0x1234n,0n,0n,{collide:true});
  if (longMode) {
    check(load,0x5678n,0n,0n,{addr:high});
    check(store,sentinel,8n,high,{addr:high});
    check(load,0x1234n);
  }
  check(store,sentinel,8n,va);
  check(split,0x12345678n,0n,0n,{budget:8n});
  protect(va,1);
  check(load,sentinel,7n,va);
  check(store,sentinel,8n,va);
  protect(va,0x40);
  const epoch=core.pulmuEpoch();
  check(store,sentinel);
  assert.equal(core.pulmuEpoch(),epoch+1n);
  assert.equal(core.gather(va,0n,4),sentinel);
  check(load,sentinel);
  protect(va,4);
  check(load,sentinel);
  protect(va,0x20);
  check(load,sentinel);
  prepare(va,0n);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
  check(load,sentinel,7n,va);
  allocate(va,8192n);
  check(load,0n);
  // Populate both translations, revoke just the suffix, then retry.
  // Even the first two writable bytes must survive a rejected store.
  const addr=va+4094n,next=va+4096n;
  core.scatter(addr,0n,4,0xabcd1234n);
  check(load,0xabcd1234n,0n,0n,{addr});
  protect(next,0x20);
  check(store,sentinel,8n,next,{addr});
  check(load,0xabcd1234n,0n,0n,{addr});
  protect(next,1);
  check(load,sentinel,7n,next,{addr});
  check(store,sentinel,8n,next,{addr});
  protect(next,4);
  check(load,0xabcd1234n,0n,0n,{addr});
  check(store,sentinel,0n,0n,{addr});
  assert.equal(core.gather(addr,0n,4),sentinel);
  protect(pc+4096n,1);
  check(split,sentinel,10n,pc+4096n);
  protect(pc+4096n,4);
  core.scatter(split,1n,4,0x71234567n);
  protect(pc+4096n,0x20);
  check(split,0x71234567n);
  protect(pc,2);
  check(load,sentinel,10n,pc);
  protect(pc,0x20);
  check(load,0n);
  function checkTier(before) {
    const after=cpu.counters();
    assert.equal(after.retired>before.retired,tier!==0);
    assert.equal(after.tier2Retired>before.tier2Retired,tier===2);
    assert.equal(after.precompiledRetired>before.precompiledRetired,tier===3);
  }
  checkTier({retired:0n,tier2Retired:0n,precompiledRetired:0n});
  if (!soleThread) {
    await raceCodePage(module,core,Execution,packet,pc+4096n,(value,beforeRun)=>{
      if (value===null) return check(split,sentinel,10n,pc+4096n,{beforeRun});
      const before=cpu.counters();
      check(split,value,0n,0n,{budget:64n,beforeRun});
      checkTier(before);
    });
  }
  execution.release();
  assert.equal(Atomics.load(execution.state,0),0);
}

export async function checkGuestMemory(module,Execution) {
  const core = guestCore(module);
  checkGrowthLimit(module,core.memory.buffer.byteLength);
  if (core.pulmuEpoch) {
    checkThreadFrame(module);
    checkPrivateTranslations(module);
    const [bytes]=WebAssembly.Module.customSections(module,"execute.pulmu");
    const compiler=new WebAssembly.Module(bytes);
    for (let tier=0;tier<=3;tier++) {
      // PE32 also uses the low page index on a single-threaded CPU.
      await checkLiveTranslations(module,compiler,tier,false,true,Execution);
      await checkLiveTranslations(module,compiler,tier,false,false,Execution);
      await checkLiveTranslations(module,compiler,tier,true,false,Execution);
    }
    checkFetchEpoch(core);
    await checkImagePages(module);
  }

  // Exercise both sides of the one-page fast path in disposable startup RAM.
  const page = 4096n, base = core.imageNameVA();
  for (const offset of [-9n, -8n, -7n, -1n, 0n]) {
    const src = base + page + offset, dst = src + 2n * page;
    core.memset(src - 1n, 0x5a, 10n);
    core.scatter(src, 0n, 8, 0x1122334455667788n);
    core.memcpy(dst, src, 8n);
    assert.equal(core.gather(dst, 0n, 8), 0x1122334455667788n);
    assert.equal(core.gather(src - 1n, 0n, 1), 90n);
    assert.equal(core.gather(src + 8n, 0n, 1), 90n);
  }

  // A fault on the second page must leave even the writable prefix untouched.
  let guard = base;
  while (guard < base + 256n * page && core.guestCanRead(guard, 1n)) guard += page;
  assert.equal(core.guestCanRead(guard, 1n), 0);
  // Startup memory is mapped contiguously. A failed optional view must
  // not fault, grant partial access, or alias the first page on overflow.
  assert.equal(core.linearRead(base+3n,page*2n),core.guestSpan(base,3n,page*2n,1));
  assert.equal(core.linearRead(guard-8n,9n),0n);
  assert.equal(core.linearRead(0xffffffffffffffffn,2n),0n);
  assert.equal(core.linearRead(base,0n),0n);
  checkDxtSurface(core,base);
  checkCommitBursts(core,base);
  if (core.testRaster) checkRaster(core, base, guard);
  core.memset(guard - 8n, 0x22, 8n);
  for (const operation of [
    () => core.memset(guard - 4n, 0, 5n),
    () => core.scatter(guard - 4n, 0n, 8, 0n),
    () => core.memcpy(guard - 4n, base, 6n),
    () => core.memcpy(guard - 8n, guard - 2n, 6n),
  ]) {
    assert.throws(operation, /^Error: fault$/);
    assert.equal(core.gather(guard - 8n, 0n, 8), 0x2222222222222222n);
  }
}

// The final 64 KiB commit must still work when a 1 MiB request cannot.
// Also consume a near-limit run spanning the previous batch's free tail
// and the very last Wasm page. The result must be contiguous for PE images.
function checkGrowthLimit(module, initial) {
  const block = 65536, batch = 16;
  for (const extra of [1, batch+1]) {
    const core = guestCore(module,BigInt(initial/block+extra));
    let start;
    for (let i=0; i<=batch && core.memory.buffer.byteLength===initial; ++i) {
      start = core.mapStartupBlock(block);
      assert.ok(start);
    }
    assert.ok(core.memory.buffer.byteLength > initial);
    if (extra > 1) {
      start = core.mapStartupBlock(batch*block);
      assert.ok(start);
      assert.ok(core.linearRead(start,BigInt(batch*block)));
    }
    assert.equal(core.memory.buffer.byteLength,initial+extra*block);
    assert.equal(core.mapStartupBlock(block),0n);
  }
}

// Observe the process page tables directly. Private data churn must not
// force code snapshot comparisons. Changing code via either native APIs
// or a guest write and removing execute permissions must all be visible.
function checkFetchEpoch(core) {
  const packet=core.imageNameVA(), va=0x31500000n;
  const prepare=()=>{ core.scatter(packet,0n,8,va); core.scatter(packet,8n,8,4096n); };
  const protect=rights=>{
    prepare();
    assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,rights,packet+16n),0);
  };
  const initial=core.pulmuEpoch();
  const mappings=core.pulmuMappingEpoch();
  const address=core.pulmuEpochAddress();
  assert(address>0n && !(address&7n));
  const generation=new BigUint64Array(core.memory.buffer,Number(address),1);
  assert.equal(Atomics.load(generation,0),initial);
  prepare();
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
  core.scatter(va,0n,1,0xc3n);
  assert.equal(core.pulmuPage(va,4),-1n);
  assert.equal(core.pulmuEpoch(),initial);
  assert.equal(core.pulmuMappingEpoch(),mappings);
  protect(0x40);
  const mapped=core.pulmuEpoch();
  assert.notEqual(mapped,initial);
  assert.equal(core.pulmuMappingEpoch(),mapped);
  assert.equal(core.pulmuCodeCurrent(va,mapped),0,"a writable instruction page needs its bytes checked");
  assert.notEqual(core.pulmuPage(va,4),-1n);
  assert.equal(core.pulmuEpoch(),mapped);
  core.scatter(va,0n,1,0x90n);
  const written=core.pulmuEpoch();
  assert.notEqual(written,mapped);
  assert.equal(core.pulmuPage(va,2)&1n,1n);
  const guest=core.pulmuEpoch();
  assert.equal(Atomics.load(generation,0),guest);
  assert.notEqual(guest,written);
  assert.equal(core.pulmuMappingEpoch(),mapped);
  protect(4);
  assert.notEqual(core.pulmuEpoch(),guest);
  assert.equal(core.pulmuMappingEpoch(),core.pulmuEpoch());
  assert.equal(core.pulmuPage(va,4),-1n);
  protect(0x20);
  const beforeFree=core.pulmuEpoch();
  assert.equal(core.pulmuCodeCurrent(va,guest),0,"an older snapshot cannot pass a permission change");
  assert.equal(core.pulmuCodeCurrent(va,beforeFree),1);
  assert.equal(core.pulmuCodeCurrent(va+1n,beforeFree),0);
  prepare();
  core.scatter(packet,8n,8,0n);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
  assert.notEqual(core.pulmuEpoch(),beforeFree);
  assert.equal(core.pulmuMappingEpoch(),core.pulmuEpoch());
  assert.equal(core.pulmuCodeCurrent(va,beforeFree),0);
  assert.equal(Atomics.load(generation,0),core.pulmuEpoch());
  assert.equal(core.pulmuPage(va,4),-1n);
  // An unrelated mapping may advance the global epoch. The fetch
  // window also includes up to fourteen bytes on the following page.
  prepare();
  core.scatter(packet,8n,8,3n*4096n);
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,0x20),0);
  const fresh=core.pulmuEpoch();
  assert.equal(core.pulmuCodeCurrent(va,beforeFree),0);
  assert.equal(core.pulmuCodeCurrent(va,fresh),1);
  function change(page,rights) {
    prepare();
    core.scatter(packet,0n,8,va+page*4096n);
    assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,rights,packet+16n),0);
  }
  change(2n,0x40);
  assert.notEqual(core.pulmuEpoch(),fresh);
  assert.equal(core.pulmuCodeCurrent(va,fresh),1);
  change(1n,0x40);
  assert.equal(core.pulmuCodeCurrent(va,fresh),0);
  assert.equal(core.pulmuCodeCurrent(va,core.pulmuEpoch()),0);
  core.scatter(va+4096n,0n,1,0xccn);
  change(1n,0x20);
  assert.equal(core.pulmuCodeCurrent(va,fresh),0);
  assert.equal(core.pulmuCodeCurrent(va,core.pulmuEpoch()),1);
  prepare();
  core.scatter(packet,8n,8,0n);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
}

// Successive 64 KiB commits should amortize shared-memory growth. A
// decommitted page may immediately be reused by a different guest view.
function checkCommitBursts(core, packet) {
  const origin = 0x31000000n, other = 0x32000000n, page = 4096n, chunk = 65536n;
  const length = 64n*chunk;
  function change(type, va, bytes) {
    core.scatter(packet,0n,8,va);
    core.scatter(packet,8n,8,bytes);
    const status = type & 0xc000
      ? core.NtFreeVirtualMemory(-1n,packet,packet+8n,type)
      : core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,type,4);
    assert.equal(status,0);
  }
  change(0x2000,origin,length);
  let grows = 0;
  for (let i=0n; i<length; i+=chunk) {
    const before = core.memory.buffer.byteLength;
    change(0x1000,origin+i,chunk);
    if (before !== core.memory.buffer.byteLength) grows++;
    core.memset(origin+i,0x57,chunk);
  }
  assert.ok(grows < 12, `64 small commits grew memory ${grows} times`);
  for (let i=0n; i<length; i+=chunk) change(0x4000,origin+i,page);
  change(0x3000,other,64n*page);
  for (let i=0n; i<64n*page; i+=page) assert.equal(core.gather(other+i,0n,8),0n);
  core.memset(other,0xbe,64n*page);
  change(0x8000,other,0n);
  for (let i=0n; i<length; i+=chunk) {
    change(0x1000,origin+i,page);
    assert.equal(core.gather(origin+i,0n,8),0n);
    assert.equal(core.gather(origin+i,page-8n,8),0n);
    assert.equal(core.gather(origin+i,page,1),0x57n);
  }
  change(0x8000,origin,0n);
}

function checkRaster(core, base, guard) {
  const bits = base + 4092n, packet = base + 8192n;
  const put = (offset, value, width = 4) => core.scatter(packet, BigInt(offset), width, BigInt(value));
  const pixel = (n) => core.gather(bits, BigInt(4*n), 4);
  core.memset(packet, 0, 160n);
  put(0, bits, 8);
  put(8, 2);
  put(12, 0xff806040);
  put(16, 255);
  assert.equal(core.testRaster(2, packet), 1);
  assert.equal(pixel(0), 0xff806040n);
  assert.equal(pixel(1), pixel(0));

  // Copy, swapping red/blue, and reject an unreadable second row before
  // writing the first. The two source pixels straddle a page boundary.
  put(0, bits + 8n, 8);
  put(8, bits, 8);
  put(16, 4); put(20, 4); put(24, 1); put(28, 2); put(32, 1);
  assert.equal(core.testRaster(3, packet), 1);
  assert.equal(pixel(2), 0xff406080n);
  assert.equal(pixel(3), pixel(2));
  put(8, guard - 4n, 8);
  assert.equal(core.testRaster(3, packet), 0);
  assert.equal(pixel(2), 0xff406080n);

  core.memset(packet, 0, 160n);
  put(0, bits, 8);
  put(8, 2); put(12, 2); put(16, 1);
  put(56, 2); put(60, 2);
  put(84, 0x40000000); put(108, 0x40000000); // (0,0), (2,0), (0,2)
  for (const offset of [80, 100, 120]) put(offset, 0xff112233);
  assert.equal(core.testRaster(1, packet), 1);
  assert.equal(pixel(0), 0xff332211n);
  assert.equal(pixel(1), 0xff806040n);
  put(56, 3);
  assert.equal(core.testRaster(1, packet), 0);

  // The second triangle must be validated before the first pixel changes.
  core.memset(packet+64n,0,400n);
  put(56,2);
  put(64,packet+160n,8); put(72,packet+320n,8);
  put(80,4); put(84,6); put(88,2); put(92,-1);
  put(100,0x3f800000); put(104,0x3f800000);
  for (let i=0;i<4;i++) {
    const off=160+i*32;
    put(off,i&1 ? 0x3f800000 : 0xbf800000);
    put(off+4,i&2 ? 0xbf800000 : 0x3f800000);
    put(off+8,0x3f800000);
    put(off+12,0xffabcdef);
  }
  for (const width of [2,4]) {
    core.memset(bits,0,16n);
    put(88,width);
    [1,2,3,3,2,5].forEach((v,i)=>put(320+i*width,v,width));
    assert.equal(core.testRaster(4,packet),0);
    assert.equal(pixel(0),0n);
    put(320+5*width,4,width);
    assert.equal(core.testRaster(4,packet),1);
    for (let i=0;i<4;i++) assert.equal(pixel(i),0xffefcdabn);
  }

  // The two page boundaries split the first scanline at different
  // columns. The second source row is above the first in memory.
  const src=base+4096n-8n, dst=base+12288n-12n;
  const bgra=[0xff123456,0x80180020,0x80503090,0,0x7f00007f];
  const rgb=[0x563412,0x200018,0x903050,0,0x7f0000];
  const overlay=[0xff563412,0x80200018,0xff903050,0x00ffffff,0x7f7f0000];
  for (let row=0;row<2;row++) {
    const input=row ? bgra.toReversed() : bgra;
    input.forEach((v,i)=>core.scatter(src-32n*BigInt(row),BigInt(i*4),4,BigInt(v)));
  }
  put(0,dst,8); put(8,src,8);
  put(16,32); put(20,-32); put(24,bgra.length); put(28,2);
  for (const alpha of [0,1,2]) {
    core.memset(dst-4n,0x5a,64n);
    put(32,alpha);
    assert.equal(core.testRaster(3,packet),1);
    const rgba=alpha===2 ? overlay : rgb.map(v=>v+(alpha ? 0xff000000 : 0));
    for (let row=0;row<2;row++) {
      const addr=dst+32n*BigInt(row);
      const output=row ? rgba.toReversed() : rgba;
      output.forEach((v,i)=>assert.equal(core.gather(addr,BigInt(i*4),4),BigInt(v)));
      assert.equal(core.gather(addr-4n,0n,4),0x5a5a5a5an);
      assert.equal(core.gather(addr,BigInt(bgra.length*4),4),0x5a5a5a5an);
    }
  }

  // Unaligned vectors, a four-opaque-pixel group and a scalar tail.
  // Exercise each channel above the premultiplied limit independently.
  const from=base+1028n, to=base+2012n;
  const colors=[0xff123456,0xff00ff00,0xff00ffff,0xff890abc,
    0x80112233,0x80224481,0x8000ff00,0x80ff0011,0,0x00000020,0x7f7f7f7f,0x01000100,0x82121820];
  colors.forEach((v,i)=>core.scatter(from,BigInt(4*i),4,BigInt(v)));
  put(0,to,8); put(8,from,8);
  put(24,colors.length); put(28,1);
  for (const alpha of [0,1,2]) {
    core.memset(to-4n,0x5a,64n);
    put(32,alpha);
    assert.equal(core.testRaster(3,packet),1);
    for (const [i,v] of colors.entries()) {
      const b=v&255, g=v>>8&255, r=v>>16&255, a=v>>>24;
      const opacity=alpha===0 ? 0 : alpha===1 || Math.max(r,g,b)>a ? 255 : a;
      const expected=alpha===2 && !v ? 0xffffff : r+256*g+65536*b+16777216*opacity;
      assert.equal(core.gather(to,BigInt(4*i),4),BigInt(expected));
    }
    assert.equal(core.gather(to-4n,0n,4),0x5a5a5a5an);
    assert.equal(core.gather(to,BigInt(4*colors.length),4),0x5a5a5a5an);
  }
  // Each source pixel after the first sees the preceding store.
  put(0,from+4n,8); put(24,8); put(32,1);
  assert.equal(core.testRaster(3,packet),1);
  for (let i=1;i<=8;i++)
    assert.equal(core.gather(from,BigInt(4*i),4),i%2 ? 0xff563412n : 0xff123456n);

  // One wide surface spans more than 64 MiB. Use it in place for the
  // channel swap and clip a triangle to its last column.
  const surface=0x33000000n, width=65537, height=257, count=width*height;
  const last=BigInt((count-1)*4);
  put(0,surface,8); put(8,BigInt(count)*4n,8);
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
  core.memset(packet,0,160n);
  put(0,surface,8); put(8,count); put(12,0xff123456); put(16,255);
  assert.equal(core.testRaster(2,packet),1);
  assert.equal(core.gather(surface,last,4),0xff123456n);
  put(8,surface,8); put(16,width*4); put(20,width*4);
  put(24,width); put(28,height); put(32,1);
  assert.equal(core.testRaster(3,packet),1);
  assert.equal(core.gather(surface,last,4),0xff563412n);
  put(16,4); put(20,4); put(24,1); put(28,width);
  assert.equal(core.testRaster(3,packet),1);
  assert.equal(core.gather(surface,4n*BigInt(width-1),4),0xff123456n);

  // A row or a fill larger than the mapping must not wrap to four bytes.
  put(24,0x40000001); put(28,1);
  assert.equal(core.testRaster(3,packet),0);
  put(8,0x40000001); put(12,0); put(16,255);
  assert.equal(core.testRaster(2,packet),0);
  assert.equal(core.gather(surface,0n,4),0xff123456n);

  core.memset(packet,0,160n);
  put(0,surface,8); put(8,width); put(12,1);
  put(48,width-1); put(56,width); put(60,1);
  const f32=x=>new Uint32Array(new Float32Array([x]).buffer)[0];
  put(64,f32(width-1)); put(84,f32(width+1)); put(104,f32(width-1)); put(108,f32(2));
  for (const offset of [80,100,120]) put(offset,0xffabcdef);
  assert.equal(core.testRaster(1,packet),1);
  assert.equal(core.gather(surface,4n*BigInt(width-1),4),0xffabcdefn);
  assert.equal(core.gather(surface,4n*BigInt(width-2),4),0xff123456n);
  for (const x of [NaN,Infinity,-Infinity,2**31]) {
    put(84,f32(x));
    assert.equal(core.testRaster(1,packet),0);
  }
  put(8,0n,8);
  assert.equal(core.NtFreeVirtualMemory(-1n,packet,packet+8n,0x8000),0);
}

// A disposable low mapping for a PE32 surface. Both compressed input
// and BGRA output cross a page, and the last strip can be sub-block size.
function checkDxtSurface(core, packet) {
  const start=0x20000000n, end=start+0x10000n;
  const src=start+4093n, dst=start+12286n;
  core.scatter(packet,0n,8,start);
  core.scatter(packet,8n,8,end-start);
  assert.equal(core.NtAllocateVirtualMemory(-1n,packet,0n,packet+8n,0x3000,4),0);
  const load=(bc,w=4,h=1,xrgb=0,input=src,output=dst)=>{
    [input,output,w,h,bc,xrgb].forEach((v,i)=>core.scatter(packet,BigInt(i*4),4,BigInt(v)));
    return core.loadDxtSurface(packet);
  };
  const pixel=i=>Number(core.gather(dst,BigInt(i*4),4));
  const colors=()=>[0,1,2,3].map(pixel);
  // The 24-31 SDKs interpolate before rounding, and clear the X byte.
  core.scatter(src,0n,8,0xe446f6f2cfn);
  assert.equal(load(1),1);
  assert.deepEqual(colors(),[0xfff7597b,0xff42dfb5,0xffba868f,0xff7eb2a2]);
  assert.equal(load(1,4,1,1),1);
  assert.deepEqual(colors(),[0xf7597b,0x42dfb5,0xba868f,0x7eb2a2]);

  core.scatter(src,0n,8,0xf840n);
  core.scatter(src,8n,8,0xe4d81c042an);
  assert.equal(load(2),1);
  assert.deepEqual(colors(),[0x008652,0x44de00e6,0x886f439c,0xff000000]);
  core.scatter(src,0n,8,0x0200ffn);
  assert.equal(load(3,1),1);
  assert.equal(pixel(0),0xdb008652);

  core.memset(src,0,65n*8n*2n);
  core.scatter(src,129n*8n,8,0x07e0n);
  assert.equal(load(1,257,5),1);
  assert.equal(pixel(257*5-2),0xff000000);
  assert.equal(pixel(257*5-1),0xff00ff00);

  // No partial writes on invalid input or a truncated destination.
  core.memset(end-8n,0x37,8n);
  for (const params of [[0],[4],[1,0],[1,4097],[1,4,4097],[1,4,1,2],
       [1,4,1,0,src,src+2n],[1,4,1,0,end-4n],[1,4,1,0,src,end-8n],
       [3,4,1,0,0xfffffff8n],[3,4,1,0,src,0xfffffffen]]) assert.equal(load(...params),0);
  assert.equal(core.loadDxtSurface(end-4n),0);
  assert.equal(core.gather(end-8n,0n,8),0x3737373737373737n);
  assert.equal(core.gather(src,0n,8),0n);
  assert.equal(pixel(0),0xff000000);
}
