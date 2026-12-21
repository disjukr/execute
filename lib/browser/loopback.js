// SPDX-License-Identifier: MIT
// One TCP loopback namespace per Execute session. No browser or host network
// provider is involved. Endpoint identity, not a recyclable PID, owns slots.
export function createLoopback() {
  const writable=2,readable=4,eof=8;
  const invalid=10022,wouldBlock=10035,inUse=10048,unbound=10049,reset=10054,refused=10061;
  const listeners=new Set(),owned=new Map();
  const reply=(status=0,length=0)=>({status,values:[length]});
  function attach(owner,q,s) {
    let table=owned.get(owner);
    if (!table) owned.set(owner,table=new Map());
    table.set(q.slot,s);
    Object.assign(s,{owner,slot:q.slot,serial:q.serial});
    publish(s);
  }
  // Use the same seqlock and epoch as the optional outbound transport.
  function publish(s) {
    if (!s?.owner) return;
    const state=s.owner.networkState,i=1+5*s.slot;
    let flags=0;
    if (s.accepts) flags=s.accepts.length?readable:0;
    else {
      if (s.unread) flags|=readable;
      if (!s.peer || s.peer.shutdown) flags|=eof;
      // A send after a full close must return an error instead of blocking.
      if (!s.shutdown && !s.error && (!s.peer || s.peer.unread<s.peer.capacity)) flags|=writable;
    }
    Atomics.add(state,i,1);
    Atomics.store(state,i+1,s.serial);
    Atomics.store(state,i+2,flags);
    Atomics.store(state,i+3,s.unread??0);
    Atomics.store(state,i+4,s.error??0);
    Atomics.add(state,i,1);
    Atomics.add(state,0,1);
    Atomics.notify(state,0);
  }
  function close(s,abort) {
    if (s.owner) {
      const map=owned.get(s.owner);
      map.delete(s.slot);
      if (!map.size) owned.delete(s.owner);
      s.owner=undefined;
    }
    if (s.accepts) {
      listeners.delete(s);
      for (const child of s.accepts) close(child,true);
      s.accepts=[];
    } else if (s.peer) {
      const peer=s.peer;
      peer.peer=s.peer=undefined;
      if (abort) {
        peer.error=reset;
        peer.queue=[];
        peer.unread=0;
      }
      publish(peer);
    }
  }
  function connection(local,remote,capacity) {
    return {local,remote,capacity,queue:[],unread:0};
  }
  function receive(s,q) {
    if (!s.unread) return reply(s.error || (s.peer && !s.peer.shutdown ? wouldBlock:0));
    const out=new Uint8Array(q.buffer);
    out.set(s.remote,0);
    let n=0,consumed=0;
    for (const data of s.queue) {
      const take=Math.min(data.length,q.length-n);
      out.set(data.subarray(0,take),28+n);
      n+=take;
      if (!q.peek) {
        if (take===data.length) consumed++;
        else s.queue[consumed]=data.subarray(take);
      }
      if (n===q.length) break;
    }
    if (!q.peek) {
      s.unread-=n;
      s.queue.splice(0,consumed);
      publish(s);
      publish(s.peer);
    }
    return reply(0,n);
  }
  function request(owner,q) {
    if (typeof q.action!=="string") return;
    const table=owned.get(owner),s=table?.get(q.slot);
    if (s && s.serial!==q.serial) return reply(10038);
    if (q.action==="localListen" || q.action==="localConnect") {
      const addr=q.address,view=new DataView(addr.buffer,addr.byteOffset,addr.byteLength);
      const ip=view.getUint32(4,true),port=view.getUint16(2,true);
      if (q.family!==2 || !port || (ip && addr[4]!==127)) return reply(invalid);
      const listener=[...listeners].find(l=>l.port===port && (!ip || !l.ip || l.ip===ip));
      if (q.action==="localListen") {
        if (listener && s!==listener) return reply(inUse);
        if (s && !s.accepts) return reply(invalid);
        const entry=s??{ip,port,accepts:[]};
        entry.backlog=q.backlog;
        entry.capacity=q.capacity;
        listeners.add(entry);
        attach(owner,q,entry);
        return reply();
      }
      if (s || addr[4]!==127 || (q.sourceIP&255)!==127) return reply(invalid);
      // Only an unbound address may be retried on an optional host network.
      if (!listener) return reply(unbound);
      if (listener.accepts.length>=listener.backlog) return reply(refused);
      const remote=addr.slice(0,16),local=new Uint8Array(16);
      const src=new DataView(local.buffer);
      src.setUint16(0,2,true);
      src.setUint16(2,q.sourcePort,true);
      src.setUint32(4,q.sourceIP,true);
      const client=connection(local,remote,q.capacity);
      const child=connection(remote,local,listener.capacity);
      child.peer=client;
      client.peer=child;
      listener.accepts.push(child);
      attach(owner,q,client);
      publish(listener);
      return reply();
    }
    if (q.action==="localAccept") {
      const listener=table?.get(q.listenerSlot);
      if (s || !listener?.accepts || listener.serial!==q.listenerSerial) return reply(invalid);
      if (!listener.accepts.length) return reply(wouldBlock);
      const child=listener.accepts.shift(),out=new Uint8Array(q.buffer);
      child.capacity=listener.capacity;
      out.set(child.local);
      out.set(child.remote,16);
      attach(owner,q,child);
      publish(listener);
      publish(child.peer);
      return reply();
    }
    if (!s) return;
    if (q.action==="close") {
      close(s,q.reset);
      return reply();
    }
    if (q.action==="localCapacity") {
      s.capacity=q.capacity;
      if (s.accepts) for (const child of s.accepts) {
        child.capacity=q.capacity;
        publish(child.peer);
      }
      publish(s.peer);
      return reply();
    }
    if (s.accepts) return reply(invalid);
    if (q.action==="receive") return receive(s,q);
    if (q.action==="shutdown") {
      s.shutdown=true;
      publish(s);
      publish(s.peer);
      return reply();
    }
    if (q.action==="send") {
      if (s.shutdown) return reply(10058);
      if (!s.peer) return reply(reset);
      const n=Math.min(q.bytes.length,s.peer.capacity-s.peer.unread);
      if (n<=0) return reply(wouldBlock);
      s.peer.queue.push(n===q.bytes.length ? q.bytes : q.bytes.slice(0,n));
      s.peer.unread+=n;
      publish(s.peer);
      publish(s);
      return reply(0,n);
    }
    return reply(invalid);
  }
  function release(owner) {
    const table=owned.get(owner);
    if (table) for (const s of table.values()) close(s,false);
  }
  return {request,release};
}
