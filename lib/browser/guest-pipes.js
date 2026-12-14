// Guest-local byte pipes. Handles belong to the process that opened them.
// Only the broker transfers endpoints to a child with explicit inheritance.
export function createGuestPipes(replyToThread,events) {
  function respond(caller,status,values=[]) {
    if (caller.complete) caller.complete(status,values);
    else replyToThread(caller,status,values);
  }
  const handles=new Map(), named=new Map();
  let next=0x50000003;
  const key=(pid,h)=>pid+':'+h;
  const lookup=(pid,h)=>handles.get(key(pid,h));
  function attach(pid,end,access,flags=0) {
    if (next>=0x60000000) return 0;
    const handle=next;
    next+=4;
    handles.set(key(pid,handle),{pid,handle,end,access,flags});
    end.refs++;
    return handle;
  }
  function endpoint(limit) {
    return {refs:0,limit:Math.max(4096,Math.min(limit||0,16*1024*1024)),
      bytes:0,queue:[],reads:[],writes:[],offset:0};
  }
  function pair(inbound,outbound) {
    const a=endpoint(inbound),b=endpoint(outbound);
    a.peer=b; b.peer=a;
    return [a,b];
  }
  function copy(end,buffer,count,consume) {
    const length=Math.min(count,end.bytes,buffer.byteLength);
    const target=new Uint8Array(buffer,0,length);
    let offset=end.offset,i=0;
    for (let pos=0;pos<length;) {
      const chunk=end.queue[i];
      const n=Math.min(length-pos,chunk.length-offset);
      target.set(chunk.subarray(offset,offset+n),pos);
      pos+=n; offset+=n;
      if (offset===chunk.length) { i++; offset=0; }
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
      if (end.reads.length && (end.bytes || end.peer.closed)) {
        const {caller,buffer,count}=end.reads.shift();
        if (!end.bytes) respond(caller,109);
        else respond(caller,0,[0,copy(end,buffer,count,true),0,2]);
        continue;
      }
      if (!end.writes.length) break;
      const write=end.writes[0];
      if (end.closed) {
        end.writes.shift();
        respond(write.caller,109);
        continue;
      }
      const n=Math.min(end.limit-end.bytes,write.bytes.length-write.offset);
      if (!n) break;
      end.queue.push(write.bytes.subarray(write.offset,write.offset+n));
      end.bytes+=n;
      write.offset+=n;
      if (write.offset===write.bytes.length) {
        end.writes.shift();
        respond(write.caller,0,[write.offset]);
      }
    }
  }
  function cancel(end,handle,address) {
    let cancelled=false;
    for (const list of [end.reads??[],end.peer?.writes??[]]) {
      for (let i=list.length-1;i>=0;i--) if (list[i].handle===handle &&
          (!address || address===list[i].caller.address)) {
        cancelled=true;
        const [pending]=list.splice(i,1);
        respond(pending.caller,995);
      }
    }
    return cancelled;
  }
  function close(handle) {
    const {end}=handles.get(handle);
    handles.delete(handle);
    cancel(end,handle);
    if (--end.refs || !end.peer) return;
    end.closed=true;
    if (end.name) named.delete(end.name);
    end.queue.length=0;
    end.bytes=0;
    pump(end);
    pump(end.peer);
  }
  function overlapped(pid,caller,q) {
    const {io}=q;
    const validField=a=>a instanceof BigUint64Array && a.length===1 && a.buffer instanceof SharedArrayBuffer;
    if (!validField(io.status) || !validField(io.information) ||
        !Number.isInteger(q.count) || q.count<0 || q.count>16*1024*1024 ||
        !(q.op==='fileWrite' || q.op==='fileBeginRead')) return respond(caller,87);
    const read=q.op==='fileBeginRead';
    if (read) {
      if (!Array.isArray(io.pages) || !io.pages.every(p=>p instanceof Uint8Array &&
          p.buffer instanceof SharedArrayBuffer) || io.pages.reduce((n,p)=>n+p.length,0)!==q.count)
        return respond(caller,87);
      q.inline=new SharedArrayBuffer(q.count);
    }
    let event=0;
    if (io.event) {
      event=events?.acquire(pid,caller.tid,io.event);
      if (!event) {
        Atomics.store(io.status,0,0xc0000008n);
        return respond(caller,6);
      }
    }
    let pending=false,done=false;
    const completion={address:io.address,complete(error,values) {
      const length=error ? 0 : values[read ? 1 : 0];
      if (read && length) {
        let offset=0;
        for (const page of io.pages) {
          const n=Math.min(page.byteLength,length-offset);
          page.set(new Uint8Array(q.inline,offset,n));
          offset+=n;
          if (offset===length) break;
        }
      }
      const status=({0:0n,1:0xc0000010n,5:0xc0000022n,6:0xc0000008n,
        87:0xc000000dn,109:0xc000014bn,995:0xc0000120n})[error]??0xc0000001n;
      Atomics.store(io.information,0,BigInt(length));
      Atomics.store(io.status,0,status);
      done=true;
      if (event) events.release(pid,event,true);
      if (!pending) respond(caller,error,[length]);
    }};
    request(pid,completion,{...q,io:undefined});
    if (!done && event) {
      pending=true;
      respond(caller,997); // ERROR_IO_PENDING
    }
  }
  function request(pid,caller,q) {
    if (q.io) return overlapped(pid,caller,q);
    const reply=(status,...values)=>respond(caller,status,values);
    const rec=lookup(pid,q.handle),id=key(pid,q.handle);
    if (q.op==='pipeCancelSync') {
      let cancelled=false;
      for (const [key,rec] of handles) if (rec.pid===pid) {
        for (const list of [rec.end.reads??[],rec.end.peer?.writes??[]]) {
          const index=list.findIndex(entry=>entry.handle===key && entry.caller.tid===q.tid);
          if (index<0) continue;
          const [pending]=list.splice(index,1);
          respond(pending.caller,995);
          cancelled=true;
        }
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
      const name=(root ? q.name : match[1]).toUpperCase();
      if (q.create) {
        if (root && !root.directory) return reply(6);
        if (name && named.has(name)) return reply(183);
        const [a,b]=pair(q.inbound,q.outbound);
        const h=attach(pid,a,q.access,q.inherit);
        if (!h) return reply(4);
        if (name) named.set(a.name=name,a);
        return reply(0,h);
      }
      if (!name && !root) return reply(0,attach(pid,{directory:true,refs:0,reads:[]},q.access));
      const server=name ? named.get(name) : root;
      if (!server?.peer || server.closed) return reply(2);
      if (server.peer.refs || server.peer.closed) return reply(231);
      const h=attach(pid,server.peer,q.access,q.inherit);
      if (!h) return reply(4);
      return reply(0,h);
    }
    if (q.op==='pipePair') {
      if (next>0x5ffffffb) return reply(4);
      const [a,b]=pair(q.size,0);
      return reply(0,attach(pid,a,0x80000000,q.inherit),attach(pid,b,0x40000000,q.inherit));
    }
    if (!rec) return reply(6);
    const end=rec.end;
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
      return reply(0,rec.flags,end.console ? 1 : 0);
    }
    if (end.directory || end.console) return reply(1);
    if (q.op==='pipeCancel') {
      return reply(cancel(end,id,q.address) ? 0 : 1168);
    }
    if (q.op==='fileWrite') {
      if (!(rec.access&0x50000002)) return reply(5);
      if (end.peer.closed) return reply(109);
      if (!(q.bytes instanceof Uint8Array)) return reply(87);
      if (!q.bytes.length) return reply(0,0);
      end.peer.writes.push({caller,handle:id,bytes:q.bytes,offset:0});
      return pump(end.peer);
    }
    if (q.op==='fileBeginRead' || q.op==='pipePeek') {
      if (!(rec.access&0x90000001)) return reply(5);
      if (!end.bytes && end.peer.closed) return reply(109);
      if (!q.count) return reply(0,0,q.op==='pipePeek' ? end.bytes : 0,0,2);
      if (!(q.inline instanceof SharedArrayBuffer) || q.count>q.inline.byteLength || q.count<0) return reply(87);
      if (q.op==='pipePeek') return reply(0,copy(end,q.inline,q.count,false),end.bytes);
      end.reads.push({caller,handle:id,buffer:q.inline,count:q.count});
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
  return {request,inherit,server(pid,h) {return !!lookup(pid,h)?.end.server;},release(pid) {
    for (const [handle,rec] of handles) if (rec.pid===pid) close(handle);
  }};
}
