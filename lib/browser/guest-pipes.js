// Guest-local byte pipes. Handles belong to the process that opened them.
// Only the broker transfers endpoints to a child with explicit inheritance.
export function createGuestPipes(respond) {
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
  function cancel(end,handle) {
    for (const list of [end.reads??[],end.peer?.writes??[]]) {
      for (let i=list.length-1;i>=0;i--) if (list[i].handle===handle) {
        const [pending]=list.splice(i,1);
        respond(pending.caller,995);
      }
    }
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
  function request(pid,caller,q) {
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
      return reply(0,rec.flags);
    }
    if (end.directory || end.console) return reply(1);
    if (q.op==='pipeCancel') {
      cancel(end,id);
      return reply(0);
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
  function inherit(parent,child,launch) {
    if (!launch) return;
    const allowed=new Set(launch.handles);
    if (launch.inherit) for (const rec of Array.from(handles.values())) {
      if (rec.pid!==parent || !(rec.flags&1) || (allowed.size && !allowed.has(rec.handle))) continue;
      handles.set(key(child,rec.handle),{...rec,pid:child});
      rec.end.refs++;
    }
    const reference=lookup(parent,launch.console);
    if (reference?.end.reference && !lookup(child,launch.console)) {
      handles.set(key(child,launch.console),{...reference,pid:child});
      reference.end.refs++;
    }
  }
  return {request,inherit,release(pid) {
    for (const [handle,rec] of handles) if (rec.pid===pid) close(handle);
  }};
}
