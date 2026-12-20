// Guest-local byte and message pipes. Handles belong to the process that opened them.
// Only the broker transfers endpoints through inheritance or DuplicateHandle.
export function createGuestPipes(replyToThread,events) {
  function respond(caller,status,values=[]) {
    if (caller.complete) caller.complete(status,values);
    else replyToThread(caller,status,values);
  }
  const handles=new Map(), named=new Map(), waits=new Set();
  let next=0x50000003;
  const key=(pid,h)=>pid+':'+h;
  const lookup=(pid,h)=>handles.get(key(pid,h));
  function attach(pid,end,access,flags=0) {
    if (next>=0x60000000) return 0;
    const handle=next;
    next+=4;
    handles.set(key(pid,handle),{pid,handle,end,access,flags});
    // Count distinct ConDrv reference objects. Duplication and inheritance
    // keep the same object alive until its last handle closes.
    if (end.reference && !end.refs) end.console.references=(end.console.references??0)+1;
    end.refs++;
    return handle;
  }
  function endpoint(limit=4096) {
    return {refs:0,limit,pendingBytes:0,
      bytes:0,queue:[],reads:[],writes:[],offset:0};
  }
  function pair(inbound,outbound) {
    const a=endpoint(inbound),b=endpoint(outbound);
    a.peer=b; b.peer=a;
    return [a,b];
  }
  function available(name) {
    for (const end of named.get(name)??[])
      if (!end.disconnected && !end.peer.refs && !end.peer.closed) return end;
  }
  function wake(name) {
    if (!name || (named.has(name) && !available(name))) return;
    for (const wait of waits) if (wait.name===name) {
      waits.delete(wait);
      clearTimeout(wait.timeout);
      respond(wait.caller,named.has(name) ? 0 : 2);
    }
  }
  function disconnect(end) {
    if (!end.listen) return 1;
    const other=end.peer;
    if (end.disconnected || (!other.refs && !other.closed)) return 233;
    for (const pending of [end.reads,end.writes,other.reads,other.writes])
      for (const item of pending.splice(0)) respond(item.caller,233);
    end.bytes=end.offset=end.pendingBytes=other.bytes=other.offset=other.pendingBytes=0;
    other.queue.length=end.queue.length=0;
    end.readClient=false;
    other.disconnected=end.disconnected=true;
    other.peer=endpoint(0);
    other.peer.closed=true;
    other.peer.peer=other;
    end.peer=endpoint(other.limit);
    end.peer.peer=end;
    end.peer.message=end.message;
    return 0;
  }
  function copy(end,pages,count,consume) {
    const length=Math.min(count,end.bytes);
    let offset=end.offset,i=0,pos=0;
    for (const target of pages) {
      for (let at=0;at<target.length && pos<length;) {
        const chunk=end.queue[i];
        const n=Math.min(length-pos,chunk.length-offset,target.length-at);
        target.set(chunk.subarray(offset,offset+n),at);
        pos+=n; offset+=n; at+=n;
        if (offset===chunk.length) { i++; offset=0; }
      }
      if (pos===length) break;
    }
    if (consume) {
      if (i) end.queue.splice(0,i);
      end.offset=offset;
      end.bytes-=length;
    }
    return length;
  }
  function pump(end) {
    // Drain in FIFO order. A full pipe holds the writing thread until
    // space is available, without blocking the broker or the reading thread.
    for (;;) {
      if (end.reads.length && (end.queue.length || end.peer.closed)) {
        const {caller,pages,count}=end.reads.shift();
        if (!end.queue.length) respond(caller,109);
        else {
          const first=end.queue[0].length-end.offset;
          const more=end.readMessage && count<first;
          if (!first) end.queue.shift();
          const n=first ? copy(end,pages,end.readMessage ? Math.min(count,first) : count,true) : 0;
          if (end.listen) end.readClient=true;
          respond(caller,more ? 234 : 0,[0,n,0,2]);
        }
        continue;
      }
      if (!end.writes.length) break;
      const write=end.writes[0];
      // NPFS exposes the entire pending write to reads and peeks. A write
      // completes as soon as the unread bytes up to its end fit the quota.
      const through=end.bytes-end.pendingBytes+write.bytes.length;
      if (!end.closed && through>end.limit) break;
      end.writes.shift();
      end.pendingBytes-=write.bytes.length;
      if (end.closed) respond(write.caller,109);
      else respond(write.caller,0,[write.bytes.length]);
    }
  }
  function cancel(end,handle,address,thread,synchronous) {
    let cancelled=false;
    for (const list of [end.reads??[],end.peer?.writes??[],end.listen??[]]) {
      for (let i=list.length-1;i>=0;i--) if (list[i].handle===handle &&
          (!thread || thread===list[i].caller.issuer) &&
          (synchronous===undefined || synchronous===list[i].caller.tid) && (!address || address===list[i].caller.address)) {
        cancelled=true;
        const [pending]=list.splice(i,1);
        if (pending.bytes) {
          const peer=end.peer, index=peer.queue.indexOf(pending.bytes);
          peer.pendingBytes-=pending.bytes.length;
          if (index>=0) {
            peer.queue.splice(index,1);
            peer.bytes-=pending.bytes.length-(index ? 0 : peer.offset);
            if (!index) peer.offset=0;
          }
        }
        respond(pending.caller,995);
      }
    }
    if (cancelled && end.peer?.writes.length) pump(end.peer);
    return cancelled;
  }
  function close(handle) {
    const {end}=handles.get(handle);
    handles.delete(handle);
    cancel(end,handle);
    if (--end.refs) return;
    if (end.reference && !--end.console.references) end.console.lastReference?.();
    if (!end.peer) return;
    if (end.port) events.releasePort(end.port);
    end.closed=true;
    if (end.name) {
      const instances=named.get(end.name);
      instances.delete(end);
      if (!instances.size) named.delete(end.name);
      wake(end.name);
    }
    end.queue.length=0;
    end.bytes=0;
    pump(end);
    pump(end.peer);
  }
  function overlapped(pid,caller,q) {
    const {io}=q;
    const i386=io.status instanceof Uint32Array;
    const Field=i386 ? Uint32Array : BigUint64Array;
    const validField=a=>a instanceof Field && a.length===1 && a.buffer instanceof SharedArrayBuffer;
    if (!validField(io.status) || !validField(io.information) ||
        !Number.isInteger(q.count) || q.count<0 || q.count>0xffffffff ||
        !['fileWrite','fileBeginRead','pipeConnect','pipeTransact'].includes(q.op)) return respond(caller,87);
    const read=q.op==='fileBeginRead' || q.op==='pipeTransact';
    if (read) {
      if (!Array.isArray(io.pages) || !io.pages.every(p=>p instanceof Uint8Array &&
          p.buffer instanceof SharedArrayBuffer) || io.pages.reduce((n,p)=>n+p.length,0)!==q.count)
        return respond(caller,87);
    }
    let event=0;
    if (io.event) {
      event=events?.acquire(pid,caller.tid,io.event);
      if (!event) {
        Atomics.store(io.status,0,i386 ? 0xc0000008 : 0xc0000008n);
        return respond(caller,6);
      }
    }
    const end=lookup(pid,q.handle)?.end;
    const port=io.skipPort ? 0 : end?.port;
    let pending=false,done=false;
    const completion={address:io.address,issuer:caller.tid,complete(error,values) {
      const length=error && error!==234 ? 0 : values[read ? 1 : 0]??0;
      const status=({0:0n,1:0xc0000010n,5:0xc0000022n,6:0xc0000008n,
        87:0xc000000dn,109:0xc000014bn,232:0xc00000d9n,233:0xc00000b0n,234:0x80000005n,
        535:0xc00000b2n,536:0xc00000b3n,995:0xc0000120n})[error]??0xc0000001n;
      Atomics.store(io.information,0,i386 ? length : BigInt(length));
      Atomics.store(io.status,0,i386 ? Number(status) : status);
      done=true;
      if (event) events.release(pid,event,true);
      if (port && (pending || error===234 || (!error && !(end.completionModes&1))))
        events.post(port,end.key,io.address,status,length);
      if (!pending) respond(caller,error,[length]);
    }};
    request(pid,completion,{...q,io:undefined},read ? io.pages : undefined);
    if (!done && (event || port)) {
      pending=true;
      respond(caller,997); // ERROR_IO_PENDING
    }
  }
  function request(pid,caller,q,pages) {
    if (q.io) return overlapped(pid,caller,q);
    const reply=(status,...values)=>respond(caller,status,values);
    const rec=lookup(pid,q.handle),id=key(pid,q.handle);
    // NUL is a character device. Share the broker's ConDrv/pipe handle
    // table so duplication, inheritance and close keep their normal rules.
    if (q.op==='nullOpen') {
      if (q.directory) return reply(267);
      if (q.mode<1 || q.mode>5 || (q.share&~7)) return reply(87);
      if (q.mode===5) return reply(q.access&0x50000002 ? 1 : 87);
      const h=attach(pid,{refs:0,nullDevice:true,fileMode:q.fileMode},q.access,q.inherit ? 1 : 0);
      return reply(h ? 0 : 4,h);
    }
    if (q.op==='pipeWait') {
      const name=q.name.toUpperCase();
      if (!named.has(name)) return reply(2);
      if (available(name)) return reply(0);
      const entry={pid,caller,name};
      waits.add(entry);
      if (q.timeout!==0xffffffff) entry.timeout=setTimeout(()=>{
        if (waits.delete(entry)) respond(caller,121);
      },Math.min(0x7fffffff,q.timeout||[...named.get(name)][0].timeout||50));
      return;
    }
    if (q.op==='pipeCancelSync') {
      let cancelled=false;
      for (const [key,rec] of handles) if (rec.pid===pid) {
        if (cancel(rec.end,key,0,0,q.tid)) cancelled=true;
      }
      return reply(cancelled ? 0 : 1168);
    }
    if (q.op==='pipeOpen') {
      if (q.root && !lookup(pid,q.root)) return reply(6);
      const root=lookup(pid,q.root)?.end;
      if (!q.root && q.name.toLowerCase()==='\\device\\condrv\\server') {
        const console={};
        return reply(0,attach(pid,{refs:0,console,server:true},q.access,q.inherit));
      }
      if (root?.server && q.name.toLowerCase()==='\\reference')
        return reply(0,attach(pid,{refs:0,console:root.console,reference:true},q.access,q.inherit));
      const match=q.root ? null : /^\\(?:Device\\NamedPipe|\?\?\\pipe)\\(.*)$/i.exec(q.name);
      if (!root && !match) return reply(3);
      const original=root ? q.name : match[1], name=original.toUpperCase();
      if (q.create) {
        if (root && !root.directory) return reply(6);
        if (q.readMessage && !q.message) return reply(87);
        const instances=named.get(name)??new Set();
        const first=instances.values().next().value;
        if (first && (first.message!==!!q.message || first.share!==q.share)) return reply(5);
        if (first && (q.exclusive || instances.size>=first.max)) return reply(231);
        const [a,b]=pair(q.inbound,q.outbound);
        const h=attach(pid,a,q.access,q.inherit);
        if (!h) return reply(4);
        a.message=b.message=!!q.message;
        Object.assign(a,{serverPid:pid,fileMode:q.fileMode,readMessage:!!q.readMessage,nowait:!!q.nowait,share:q.share,
          listen:[],max:first?.max ?? q.instances ?? 1,timeout:q.timeout});
        if (name) {
          a.fileName=b.fileName='\\'+original;
          named.set(a.name=name,instances);
          instances.add(a);
          wake(name);
        }
        return reply(0,h);
      }
      if (!name && !root) return reply(0,attach(pid,{directory:true,refs:0,reads:[]},q.access));
      const server=name ? available(name) : root;
      if (!server?.peer || server.closed) return reply(named.has(name) ? 231 : 2);
      if (server.peer.refs || server.peer.closed || server.disconnected) return reply(231);
      if (server.share && ((q.access&0x90000001 && !(server.share&1)) ||
                           (q.access&0x50000002 && !(server.share&2)))) return reply(5);
      const h=attach(pid,server.peer,q.access,q.inherit);
      if (!h) return reply(4);
      server.peer.clientPid=pid;
      server.peer.fileMode=q.fileMode;
      for (const {caller} of server.listen?.splice(0)??[]) respond(caller,0);
      return reply(0,h);
    }
    if (q.op==='pipePair') {
      if (next>0x5ffffffb) return reply(4);
      const [a,b]=pair(q.size||4096,q.size||4096);
      a.serverPid=b.clientPid=pid;
      a.share=1;
      a.max=1;
      // CreatePipe grants FILE_WRITE_ATTRIBUTES on the reader and
      // FILE_READ_ATTRIBUTES on the writer in addition to generic access.
      return reply(0,attach(pid,a,0x80000100,q.inherit),attach(pid,b,0x40000080,q.inherit));
    }
    if (!rec) return reply(6);
    const end=rec.end;
    if (q.op==='fileFinalPath' && q.relative) {
      if (!end.fileName) return reply(6);
      if (!(q.buffer instanceof SharedArrayBuffer) || end.fileName.length*2>q.buffer.byteLength) return reply(87);
      const path=new Uint16Array(q.buffer);
      for (let i=0;i<end.fileName.length;i++) path[i]=end.fileName.charCodeAt(i);
      return reply(0,end.fileName.length);
    }
    if (q.op==='fileClose') {
      if (rec.flags&2) return reply(5);
      close(id);
      return reply(0);
    }
    if (q.op==='pipeDuplicate') {
      const access=q.same ? rec.access : q.access;
      if (access&~rec.access) return reply(5);
      const h=attach(pid,end,access,q.inherit);
      if (!h) return reply(4);
      if (q.close) close(id);
      return reply(0,h);
    }
    if (q.op==='pipeFlags') {
      if (q.mask&~3) return reply(87);
      rec.flags=(rec.flags&~q.mask)|(q.flags&q.mask);
      return reply(0,rec.flags,end.console || end.nullDevice ? 1 : 0);
    }
    if (q.op==='fileBeginRead' && q.native && end.fileMode===0) return reply(50);
    if (end.nullDevice) {
      if (q.op==='fileBeginRead') {
        if (!(rec.access&0x90000001)) return reply(5);
        return q.native ? reply(38) : reply(0,0,0,0,2);
      }
      if (q.op==='fileWrite') {
        if (!(rec.access&0x50000006)) return reply(5);
        return q.bytes instanceof Uint8Array ? reply(0,q.bytes.length) : reply(87);
      }
      if (q.op==='fileFlush' && !(rec.access&0x50000002)) return reply(5);
      return reply(1);
    }
    if (end.directory || end.console) return reply(1);
    if (q.op==='pipeProcess' || q.op==='pipeLocal') {
      // A transferred handle retains the identity of the process which
      // opened its endpoint. A reconnect creates a fresh client endpoint.
      const server=end.serverPid ? end : end.peer;
      const client=server.peer;
      if (q.op==='pipeProcess') {
        const id=q.server ? server.serverPid : client.clientPid;
        return id ? reply(0,id,0) : reply(233);
      }
      if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==40) return reply(87);
      if (!(rec.access&0x90000081)) return reply(5);
      const state=end.disconnected ? 1 : end.peer.closed ? 4 : !end.peer.refs ? 2 : 3;
      new Uint32Array(q.buffer).set([+!!end.message,server.share===1 ? 0 : server.share===2 ? 1 : 2,
        server.max,server.name ? named.get(server.name)?.size ?? 0 : 1,server.limit,end.bytes,
        client.limit,Math.max(0,end.peer.limit-end.peer.bytes),state,+(end===server)]);
      return reply(0);
    }
    if (q.op==='pipeCancel') {
      const found=cancel(end,id,q.address,q.own ? caller.tid : 0);
      return reply(found || q.own ? 0 : 1168);
    }
    if (q.op==='pipeClientContext') {
      if (!end.listen) return reply(1);
      if (end.disconnected || !end.peer.refs) return reply(233);
      return reply(end.readClient ? 0 : 1368); // ERROR_CANNOT_IMPERSONATE
    }
    if (q.op==='pipeCompletionModes') {
      if (q.flags&~3) return reply(87);
      // Completion flags can be added but not cleared. Pipe file objects
      // have no implicit wait event. Explicit OVERLAPPED events still fire.
      end.completionModes=(end.completionModes||0)|q.flags;
      return reply(0);
    }
    if (q.op==='pipeBindPort') {
      if (end.port || typeof q.key!=='bigint') return reply(87);
      const port=events?.retainPort(caller.tid,q.port);
      if (!port) return reply(6);
      end.port=port;
      end.key=q.key;
      return reply(0);
    }
    if (q.op==='pipeMode') {
      if (q.mode&~3 || ((q.mode&2) && !end.message)) return reply(87);
      end.readMessage=!!(q.mode&2);
      end.nowait=!!(q.mode&1);
      return reply(0);
    }
    if (q.op==='pipeConnect') {
      if (!end.listen) return reply(1);
      if (end.peer.refs) return reply(535);
      if (end.peer.closed) return reply(232);
      end.disconnected=false;
      wake(end.name);
      if (end.nowait) return reply(536);
      end.listen.push({caller,handle:id});
      return;
    }
    if (q.op==='pipeDisconnect') return reply(disconnect(end));
    if (end.disconnected) return reply(233);
    if (q.op==='pipeTransact') {
      if (!end.message || !end.readMessage) return reply(232);
      if (!(rec.access&0x90000001)) return reply(5);
      return request(pid,{address:caller.address,issuer:caller.issuer,tid:caller.tid,complete(error) {
        if (error) return reply(error);
        request(pid,caller,{op:'fileBeginRead',handle:q.handle,count:q.count,inline:q.inline},pages);
      }},{op:'fileWrite',handle:q.handle,bytes:q.bytes});
    }
    if (end.listen && !end.peer.refs && !end.peer.closed) return reply(536);
    if (q.op==='fileWrite') {
      if (!(rec.access&0x50000002)) return reply(5);
      if (end.peer.closed) return reply(109);
      if (!(q.bytes instanceof Uint8Array)) return reply(87);
      if (!q.bytes.length && !end.message) return reply(0,0);
      if (end.nowait && end.peer.bytes+q.bytes.length>end.peer.limit) return reply(0,0);
      // A distinct view also identifies the queued data during cancellation.
      const bytes=q.bytes.subarray();
      end.peer.queue.push(bytes);
      end.peer.bytes+=bytes.length;
      end.peer.pendingBytes+=bytes.length;
      end.peer.writes.push({caller,handle:id,bytes});
      return pump(end.peer);
    }
    if (q.op==='fileBeginRead' || q.op==='pipePeek') {
      if (!(rec.access&0x90000001)) return reply(5);
      if (!end.queue.length && end.peer.closed) return reply(109);
      const message=end.message && end.queue.length ? end.queue[0].length-end.offset : 0;
      if (!q.count) return q.op==='pipePeek' && end.message ? reply(0,0,end.bytes,message) :
        reply(0,0,q.op==='pipePeek' ? end.bytes : 0,0,2);
      if (!pages) {
        if (!(q.inline instanceof SharedArrayBuffer) || q.count>q.inline.byteLength || q.count<0) return reply(87);
        pages=[new Uint8Array(q.inline,0,q.count)];
      }
      if (q.op==='pipePeek') {
        const n=copy(end,pages,end.message ? Math.min(q.count,message) : q.count,false);
        return end.message ? reply(0,n,end.bytes,message-n) : reply(0,n,end.bytes);
      }
      if (end.nowait && !end.queue.length) return reply(232);
      end.reads.push({caller,handle:id,pages,count:q.count});
      return pump(end);
    }
    if (q.op==='fileFlush') return reply(0);
    return reply(1);
  }
  // Take a reference before starting the child. Kernel handles retain
  // their numeric value in the child's independent handle table.
  function inherit(parent,child,launch,driver) {
    if (!launch) return;
    const allowed=new Set(launch.handles);
    if (launch.inherit) for (const rec of Array.from(handles.values())) {
      if (rec.pid!==parent || !(rec.flags&1) || (allowed.size && !allowed.has(rec.handle))) continue;
      handles.set(key(child,rec.handle),{...rec,pid:child});
      rec.end.refs++;
      if (rec.end.server) driver?.bind(rec.end.console,child,rec.handle);
    }
    const reference=lookup(parent,launch.console);
    if (reference?.end.reference && !lookup(child,launch.console)) {
      handles.set(key(child,launch.console),{...reference,pid:child});
      reference.end.refs++;
    }
    return reference?.end.reference ? reference.end.console : undefined;
  }
  function freeConsole(pid,handle) {
    if (lookup(pid,handle)?.end.reference) close(key(pid,handle));
  }
  // The broker resolved both guest processes with PROCESS_DUP_HANDLE.
  // Attach before dropping the old reference, including a last handle
  // in a process that is about to exit.
  function duplicate(from,to,handle,access,attributes,options) {
    const rec=lookup(from,handle);
    if (!rec) return [0xc0000008];
    if ((rec.flags&2) && (options&1)) return [0xc0000235];
    if ((options&2) || access===0x2000000) access=rec.access;
    if (access&~rec.access) return [0xc0000022];
    const copy=attach(to,rec.end,access,attributes>>1);
    if (!copy) return [0xc0000017];
    if (options&1) close(key(from,handle));
    return [0,copy];
  }
  function queryObject(pid,handle,kind) {
    const rec=lookup(pid,handle);
    if (!rec) return;
    if (kind===16) return [rec.end.fileMode??0x20]; // FileModeInformation
    if (kind===2) {
      const objects=new Set();
      for (const {end} of handles.values()) objects.add(end);
      return [objects.size,handles.size,objects.size,handles.size];
    }
    let access=rec.access&0x0fffffff;
    if (rec.access&0x80000000) access|=0x120089; // FILE_GENERIC_READ
    if (rec.access&0x40000000) access|=0x120116;
    if (rec.access&0x20000000) access|=0x1200a0;
    if (rec.access&0x10000000) access|=0x1f01ff;
    return [access,rec.end.refs,rec.end.refs,(rec.flags&1)*2+((rec.flags&2)>>>1)];
  }
  return {request,inherit,duplicate,queryObject,freeConsole,server(pid,h) {return !!lookup(pid,h)?.end.server;},release(pid) {
    for (const wait of waits) if (wait.pid===pid) {
      waits.delete(wait);
      clearTimeout(wait.timeout);
    }
    for (const [handle,rec] of handles) if (rec.pid===pid) close(handle);
  }};
}
