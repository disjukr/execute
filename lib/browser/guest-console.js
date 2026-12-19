// Broker for the AMD64 ConDrv message ABI used by OpenConsole.
// Layouts follow microsoft/terminal dep/Console/{condrv,conmsgl1}.h.
// A process or object cookie is meaningful only to the server that
// returned it. Never dereference a guest pointer in another address space.
export function createConsoleDriver(respond) {
  const servers=new Map(), clients=new Map(), streams=new Map();
  let identifier=1n;
  const view=bytes=>new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const limit=16*1024*1024;
  const ioHeader=40;
  const handleError=6,badData=87,broken=109;
  function bind(pty,pid,handle) {
    if (pty.server || servers.has(pid) || clients.has(pid) || streams.has(pid)) return false;
    servers.set(pid,pty);
    Object.assign(pty,{server:pid,handle,ready:[],byId:new Map(),waiting:[],clients:new Set()});
    pty.lastReference=()=>pump(pty);
    return true;
  }
  function submit(pty,request) {
    request.id=identifier++;
    pty.ready.push(request);
    pump(pty);
  }
  function pump(pty) {
    while (pty.ready.length && pty.waiting.length) {
      const next=pty.ready.shift();
      const {caller,output}=pty.waiting.shift();
      const v=new DataView(output), app=next.client;
      v.setBigUint64(0,next.id,true);
      v.setBigUint64(8,next.fn===1 ? BigInt(app.pid) : app.process,true);
      v.setBigUint64(16,next.fn===1 ? BigInt(app.tid) : app.objects[next.channel]??0n,true);
      v.setUint32(24,next.fn,true);
      v.setUint32(28,next.input.length,true);
      v.setUint32(32,next.output.byteLength,true);
      v.setUint32(36,0,true);
      const size=Math.min(output.byteLength-ioHeader,next.input.length);
      new Uint8Array(output,ioHeader,size).set(next.input.subarray(0,size));
      pty.byId.set(next.id,next);
      respond(caller,0,[ioHeader+size]);
    }
    // OpenConsole's I/O loop exits on ERROR_PIPE_NOT_CONNECTED. The
    // client disconnect message must be delivered and acknowledged first.
    // A retained reference allows another client to connect in the meantime.
    if (pty.references===0 && !pty.clients.size && !pty.ready.length && !pty.byId.size)
      for (const {caller} of pty.waiting.splice(0)) respond(caller,233);
  }
  function connect(pty,pid,tid,path,cwd) {
    if (!pty?.server || servers.get(pty.server)!==pty || clients.has(pid) || servers.has(pid) || streams.has(pid)) return false;
    const client={pid,tid,pty,process:0n,objects:[0n,0n,0n],pending:[]};
    clients.set(pid,client);
    pty.clients.add(client);
    // CONSOLE_SERVER_MSG. Lengths exclude the NUL and count bytes.
    const input=new Uint8Array(1340),v=view(input);
    const put=(offset,capacity,text)=>{
      const n=Math.min(capacity,text.length);
      v.setUint16(offset,n*2,true);
      for(let i=0;i<n;i++) v.setUint16(offset+2+i*2,text.charCodeAt(i),true);
    };
    v.setUint16(12,7,true);
    v.setUint16(14,1,true);
    v.setUint32(28,pid,true);
    input[32]=1;
    input[33]=1;
    put(34,260,path);
    put(558,127,path.split('\\').pop());
    put(816,260,cwd||'');
    submit(pty,{fn:1,client,input,output:new SharedArrayBuffer(24)});
    return true;
  }
  function failClient(client,error) {
    client.error=error;
    for (const item of client.pending.splice(0)) respond(item.caller,error);
  }
  function disconnect(client) {
    submit(client.pty,{fn:2,client,input:new Uint8Array(),output:new SharedArrayBuffer(0)});
  }
  function complete(pty,q) {
    const item=pty.byId.get(q.id);
    if (!item) return 1168;
    if (q.bytes?.length) {
      if (q.offset>item.output.byteLength-q.bytes.length) return badData;
      new Uint8Array(item.output,q.offset,q.bytes.length).set(q.bytes);
    }
    const app=item.client;
    pty.byId.delete(q.id);
    if (item.fn===1) {
      if (q.status>>>31) failClient(app,broken);
      else {
        const v=new DataView(item.output);
        app.process=v.getBigUint64(0,true);
        app.objects[1]=v.getBigUint64(8,true);
        app.objects[2]=v.getBigUint64(16,true);
        if (!app.process) failClient(app,broken);
        else if (!pty.clients.has(app)) disconnect(app);
        else for (const pending of app.pending.splice(0)) submit(pty,pending);
      }
    } else if (item.caller && clients.get(app.pid)===app) {
      respond(item.caller,0,[q.status,q.information]);
    }
    pump(pty);
    return 0;
  }
  function device(pid,caller,q) {
    const pty=servers.get(pid);
    if (!pty || q.handle!==pty.handle) return respond(caller,handleError);
    const reply=(status,count=0)=>respond(caller,status,[count]);
    switch (q.code) {
      case 0x500006: { // READ_IO also completes the previous request
        if (!(q.output instanceof SharedArrayBuffer) || q.output.byteLength<ioHeader) return reply(122);
        if (q.id) {
          const status=complete(pty,q);
          if (status) return reply(status);
        }
        pty.waiting.push({caller,output:q.output});
        pump(pty);
        return;
      }
      case 0x50000b: return reply(complete(pty,q));
      case 0x50000f: { // READ_INPUT
        const item=pty.byId.get(q.id);
        if (!item) return reply(1168);
        if (!(q.output instanceof SharedArrayBuffer) || q.offset>item.input.length-q.output.byteLength)
          return reply(badData);
        new Uint8Array(q.output).set(item.input.subarray(q.offset,q.offset+q.output.byteLength));
        return reply(0,q.output.byteLength);
      }
      case 0x500013: { // WRITE_OUTPUT
        const item=pty.byId.get(q.id);
        if (!item) return reply(1168);
        if (!(q.bytes instanceof Uint8Array) || q.offset>item.output.byteLength-q.bytes.length)
          return reply(badData);
        new Uint8Array(item.output,q.offset,q.bytes.length).set(q.bytes);
        return reply(0,q.bytes.length);
      }
      case 0x50001f: // SET_SERVER_INFORMATION
        pty.inputEvent=q.inputEvent;
        return reply(0);
      default: return reply(1);
    }
  }
  // AllocConsole creates a process-local byte stream. Output goes to the
  // launcher, and there is no interactive input source without a pty.
  function allocate(pid) {
    if (clients.has(pid) || streams.has(pid) || servers.has(pid)) return false;
    streams.set(pid,{mode:[0,7,3],title:new Uint8Array()});
    return true;
  }
  function attach(pid,target,tid,path,cwd) {
    if (clients.has(pid) || streams.has(pid) || servers.has(pid)) return 5;
    const stream=streams.get(target);
    if (stream) {
      streams.set(pid,stream);
      return 0;
    }
    return connect(clients.get(target)?.pty,pid,tid,path,cwd) ? 0 : 6;
  }
  function streamCall(stream,caller,channel,q) {
    const reply=(error,bytes=0)=>respond(caller,error,[0,bytes]);
    if (q.fn===6) return reply(channel===1 ? 0 : handleError);
    if (q.fn!==7 || !(q.input instanceof Uint8Array) || q.input.length<8 ||
        !(q.output instanceof SharedArrayBuffer)) return reply(badData);
    const v=view(q.input),size=v.getUint32(4,true);
    if (size+8>q.input.length || size>q.output.byteLength) return reply(badData);
    const out=new DataView(q.output);
    switch (v.getUint32(0,true)) {
      case 0x01000000: // GetConsoleCP
        if (size<4) return reply(badData);
        out.setUint32(0,65001,true);
        return reply(0);
      case 0x01000001:
      case 0x01000002:
        if (!channel || size<4) return reply(handleError);
        if (v.getUint32(0,true)===0x01000002) stream.mode[channel]=v.getUint32(8,true);
        out.setUint32(0,stream.mode[channel],true);
        return reply(0);
      case 0x01000003: // No events on a standalone stream.
      case 0x01000004:
      case 0x01000005: // ReadConsole, EOF
        return reply(channel===1 ? 0 : handleError);
      case 0x02000004: // Stream clients always use UTF-8.
        if (size!==8) return reply(badData);
        return reply(v.getUint32(8,true)===65001 ? 0 : 50);
      case 0x02000013: // No screen buffer behind an allocated byte stream.
        return reply(50);
      case 0x02000014: {
        const count=Math.min(stream.title.length,q.output.byteLength-size);
        new Uint8Array(q.output,size,count).set(stream.title.subarray(0,count));
        return reply(0,count);
      }
      case 0x03000011: // GetConsoleDisplayMode. Byte streams have no fullscreen surface.
        if (size!==4) return reply(badData);
        out.setUint32(0,0,true);
        return reply(0);
      case 0x02000015:
        if (q.input.length-size-8>65534) return reply(badData);
        stream.title=q.input.slice(size+8);
        return reply(0);
      default: return reply(1);
    }
  }
  function issue(pid,caller,channel,q) {
    const stream=streams.get(pid);
    if (stream) return streamCall(stream,caller,channel,q);
    const client=clients.get(pid);
    if (!client) return respond(caller,handleError);
    if (client.error) return respond(caller,client.error);
    if (!(q.input instanceof Uint8Array) || !(q.output instanceof SharedArrayBuffer) ||
        q.input.byteLength>limit || q.output.byteLength>limit ||
        ![5,6,7,8].includes(q.fn)) return respond(caller,badData);
    const item={client,caller,fn:q.fn,channel,input:q.input,output:q.output};
    if (client.process) submit(client.pty,item);
    else client.pending.push(item);
  }
  function detach(pid) {
    streams.delete(pid);
    const app=clients.get(pid);
    if (app) {
      clients.delete(pid);
      const pty=app.pty;
      pty.clients.delete(app);
      failClient(app,995);
      for (const item of [...pty.ready,...pty.byId.values()])
        if (item.client===app && item.caller) respond(item.caller,995);
      if (pty.server && app.process) disconnect(app);
      else if (pty.server) pump(pty);
    }
  }
  function release(pid) {
    detach(pid);
    const pty=servers.get(pid);
    if (!pty) return;
    servers.delete(pid);
    pty.server=0;
    delete pty.lastReference;
    for (const client of pty.clients) failClient(client,broken);
    for (const item of [...pty.ready,...pty.byId.values()])
      if (item.caller && clients.get(item.client.pid)===item.client) respond(item.caller,broken);
    pty.waiting.length=pty.ready.length=0;
    pty.byId.clear();
  }
  return {bind,connect,issue,device,release,allocate,attach,detach,
    attached:pid=>clients.has(pid) || streams.has(pid),interactive:pid=>clients.has(pid)};
}
