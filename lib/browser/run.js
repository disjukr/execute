// These Wine object operations complete in the server without waiting for
// host or guest work. The process worker checks the mapping lease separately.
function isMappingLockedRPC(op) {
  return op==='libraryRead' || op==='libraryPin' || op==='libraryClose' ||
    op===RPC_SECTION_PUBLISH || op===RPC_SECTION_IMPORT || op===RPC_SECTION_REAP ||
    op===RPC_COMPOSITION_TOKEN_ENTRY || op===RPC_COMPOSITION_LOOKUP_SURFACE || op===RPC_COMPOSITION_PRESENT || op===RPC_COMPOSITION_OPEN_RESOURCE ||
    op===RPC_COMPOSITION_EXPORT_RESOURCE ||
    op===RPC_COMPOSITION_SET_EVENT || op===RPC_COMPOSITION_SIGNAL_EVENT ||
    op===RPC_WARP_SHARE_RESOURCE || op===RPC_WARP_QUERY_RESOURCE || op===RPC_WARP_RESOURCE_LIVE;
}

function runExecutable(module, file, write, options = {}) {
  const PAGE = 4096;
  let messageReply, networkReply;
  // ws2_32 uses one pointer-width-independent request on both architectures.
  // The desktop receives only copied bytes and an isolated reply buffer.
  function guestNetwork(action, ptr) {
    const state=options.networkState;
    if (action===NET_AVAILABLE) return state && !options.networkOffline ? 1 : 0;
    if (action===NET_LOCAL_AVAILABLE) return state ? 1 : 0;
    if (action===NET_ADAPTERS || action===NET_ADAPTER_ADDRESSES) {
      if (!state || options.networkOffline) return 232; // ERROR_NO_DATA
      if (!ptr) return 87;
      const buffer=new SharedArrayBuffer(256*1024);
      const {status,values}=options.request({op:"networkOperation",action:"adapters",buffer,
        includeLoopback:action===NET_ADAPTER_ADDRESSES});
      if (status) return status;
      const length=values?.[0];
      if (!Number.isInteger(length) || length<4 || length>buffer.byteLength) return 13;
      storeGuestBytes(ptr,new Uint8Array(buffer,0,length));
      return 0;
    }
    if (!state) return 10050;
    if (action===NET_EPOCH) return Atomics.load(state,0);
    if (action===NET_WAKE) {
      Atomics.add(state,0,1);
      Atomics.notify(state,0);
      return 0;
    }
    if (!ptr || !core.guestCanRead(ptr,action===NET_WAIT ? 8n : 60n)) return 10014;
    const word=offset=>Number(core.gather(ptr,BigInt(offset),4))>>>0;
    if (action===NET_WAIT) return options.waitNetwork(word(0),word(4));
    const serial=word(0), slot=word(4);
    if (slot>=256) return 10038;
    if (action===NET_STATUS) {
      const i=1+slot*5;
      for (;;) {
        const seq=Atomics.load(state,i);
        if (seq&1) continue;
        const id=Atomics.load(state,i+1)>>>0, flags=Atomics.load(state,i+2);
        const unread=Atomics.load(state,i+3), error=Atomics.load(state,i+4);
        if (seq!==Atomics.load(state,i)) continue;
        if (!serial || serial!==id) return 10038;
        core.scatter(ptr,8n,4,BigInt(flags));
        core.scatter(ptr,12n,4,BigInt(unread));
        core.scatter(ptr,16n,4,BigInt(error));
        return 0;
      }
    }
    const q={op:'networkOperation',serial,slot,family:word(20)};
    const length=word(12), data=core.gather(ptr,24n,8);
    switch (action) {
      case NET_LOCAL_LISTEN: case NET_LOCAL_CONNECT:
        q.action=action===NET_LOCAL_LISTEN?"localListen":"localConnect";
        q.capacity=Math.max(1,word(16));
        if (action===NET_LOCAL_LISTEN) q.backlog=length;
        else { q.sourceIP=word(8); q.sourcePort=length; }
        break;
      case NET_LOCAL_CAPACITY:
        q.action="localCapacity";
        q.capacity=Math.max(1,word(16));
        break;
      case NET_LOCAL_ACCEPT:
        if (!data || !core.guestCanWrite(data,32n)) return 10014;
        q.action="localAccept";
        q.listenerSlot=word(8);
        q.listenerSerial=length;
        q.buffer=networkReply??=new SharedArrayBuffer(28+65536);
        break;
      case NET_RESOLVE:
        if (!length || length>255 || !data || !core.guestCanRead(data,BigInt(length))) return 11001;
        q.action='resolve';
        q.bytes=new Uint8Array(length);
        copyGuestBytes(data,q.bytes);
        q.host=new TextDecoder().decode(q.bytes);
        delete q.bytes;
        break;
      case NET_CONNECT: q.action='connect'; break;
      case NET_OPEN_UDP: q.action='udp'; break;
      case NET_SET_PEER: q.action='peer'; break;
      case NET_SEND:
        if (length>65536) return 10040;
        if (length && (!data || !core.guestCanRead(data,BigInt(length)))) return 10014;
        q.action='send';
        q.bytes=new Uint8Array(length);
        copyGuestBytes(data,q.bytes);
        break;
      case NET_RECEIVE:
        if (length>65536) return 10040;
        if (length && !data) return 10014;
        q.action='receive';
        q.length=length;
        q.peek=!!word(8);
        break;
      case NET_SHUTDOWN: q.action='shutdown'; break;
      case NET_CLOSE: q.action='close'; q.reset=!!word(8); break;
      default: return 10022;
    }
    if (action===NET_CONNECT || action===NET_SET_PEER || action===NET_SEND ||
        action===NET_LOCAL_LISTEN || action===NET_LOCAL_CONNECT) {
      q.address=new Uint8Array(28);
      copyGuestBytes(ptr+32n,q.address);
    }
    if (action===NET_RECEIVE || action===NET_RESOLVE)
      q.buffer=networkReply ??=new SharedArrayBuffer(28+65536);
    const {status,values}=options.request(q);
    if (!status || (action===NET_RECEIVE && status===10040)) {
      const n=values[0];
      if (action===NET_LOCAL_ACCEPT) storeGuestBytes(data,new Uint8Array(q.buffer,0,32));
      if (action===NET_RESOLVE && n<=64)
        storeGuestBytes(data,new Uint8Array(q.buffer,0,28*n));
      if (action===NET_RECEIVE && n<=length) {
        storeGuestBytes(ptr+32n,new Uint8Array(q.buffer,0,28));
        storeGuestBytes(data,new Uint8Array(q.buffer,28,n));
      }
      core.scatter(ptr,12n,4,BigInt(n));
    }
    return status;
  }
  const builtinNames = ['msvcrt.dll', 'kernel32.dll', 'ntdll.dll', 'advapi32.dll'];
  // The object manager preserves the spelling of the section names. Only
  // images actually bundled with this runtime can back a KnownDll section.
  const knownDllNames = new Map([
    'ntdll.dll','kernel32.dll','kernelbase.dll','MSVCRT.dll','advapi32.dll','ucrtbase.dll',
    'user32.dll','gdi32.dll','gdi32full.dll','win32u.dll','gdiplus.dll','MSCTF.dll','IMM32.dll',
    'SHELL32.dll','SHLWAPI.dll','SHCORE.dll','COMCTL32.dll','COMDLG32.dll','combase.dll',
    'ole32.dll','OLEAUT32.dll','coml2.dll','clbcatq.dll','rpcrt4.dll','sechost.dll','WS2_32.dll',
    'NSI.dll','PSAPI.DLL','NORMALIZ.dll','Setupapi.dll','IMAGEHLP.dll','msvcp_win.dll',
    'WINTRUST.dll','CRYPT32.dll','bcryptPrimitives.dll','WLDAP32.dll','difxapi.dll',
  ].map(name=>[name.toLowerCase(),name]));
  const packaged = options.packageData?.executablePath?.toLowerCase() === options.imagePath?.toLowerCase() &&
    !!options.imagePath;
  function queryPackageGraph(operation,reply) {
    if (operation===12 || operation===13) {
      const name=guestString(core.gather(reply,0n,8),true).toLowerCase();
      const metadata=packaged ? options.packageData : undefined;
      const entry=metadata?.packageDirectories?.find(record=>record.fullName.toLowerCase()===name);
      const value=operation===12 ? entry?.registrationStatus : entry?.isMsix;
      if (value===undefined && (entry || metadata?.packageFullName.toLowerCase()===name))
        return 1168;
      // The guest exposes an empty result for names outside its registration graph.
      core.scatter(reply,8n,4,BigInt(value ?? 0));
      return 0;
    }
    if (!packaged) return 15700; // APPMODEL_ERROR_NO_PACKAGE
    const pkg=options.packageData;
    if (operation===10 || operation===11) {
      const properties=operation===10 ? pkg.packageResources : pkg.applicationResources;
      if (!properties) return 1168;
      if (!reply) return 0;
      const id=Number(core.gather(reply,8n,4));
      const property=properties[id-1];
      if (!property) return 1168;
      const bytes=atob(property.bytes);
      const capacity=Number(core.gather(reply,12n,4));
      core.scatter(reply,12n,4,BigInt(bytes.length));
      core.scatter(reply,16n,4,BigInt(property.kind));
      if (capacity<bytes.length) return 122;
      const output=core.gather(reply,0n,8);
      for (let i=0;i<bytes.length;++i) core.scatter(output,BigInt(i),1,BigInt(bytes.charCodeAt(i)));
      return 0;
    }
    if (operation===9) {
      if (pkg.globalizationFlags===undefined) return 1168;
      core.scatter(reply,0n,4,BigInt(pkg.globalizationFlags));
      return 0;
    }
    // WoW64 uses the same request envelope, with PE32 pointers in its output records.
    const ptrSize=operation===0x100 || operation===0x101 ? 4 : 8;
    if (ptrSize===4) operation-=0x100;
    const aliases=operation===8;
    const isInfo=operation!==0 && !aliases;
    if (operation>8) return 87;
    const pathType=operation>=2 ? operation-2 : 0;
    const directoryList=pkg.packageDirectories ?? [];
    const head=directoryList.find(entry=>entry.fullName.toLowerCase()===pkg.packageFullName.toLowerCase());
    const primary={...head,fullName:pkg.packageFullName,
      publisher:pkg.packagePublisher || head?.publisher,flags:(head?.flags ?? 0)|0x10};
    const requested=Number(core.gather(reply,12n,4));
    const dynamicOnly=!!(requested&0x100000) && !(requested&0x80000);
    const filters=requested&0x2600f0 || 0x30;
    const selected=[primary,...directoryList.filter(entry=>entry!==head)].filter(entry=>{
      if (!isInfo && !aliases) return entry===primary;
      if (dynamicOnly) return false;
      if (aliases) return true; // Native alias records use static/dynamic filtering only.
      const flags=entry.flags ?? 0x20;
      return !!(filters&flags&0x260030 || filters&0x40 && flags&0x02 ||
        filters&0x80 && flags&0x04 || filters&0x20000 && flags&0x08);
    });
    // appmodel.h uses 4-byte packing even on the 64-bit host.
    const idOffset=isInfo ? 8+3*ptrSize : 0;
    const recordSize=aliases ? 16 : idOffset+16+4*ptrSize;
    const machines={x86:0,arm:5,x64:9,neutral:11,arm64:12,x86a64:14};
    const records=[];
    for (const entry of selected) {
      if (aliases) {
        for (const name of entry.nameAliases ?? [])
          records.push({strings:[[0,entry.fullName],[8,name]]});
        continue;
      }
      if (pathType===1) return 15707; // APPMODEL_ERROR_NO_MUTABLE_DIRECTORY
      const path=pathType===0 || pathType===2 ? entry.path : undefined;
      if (isInfo && pathType<=2 && !path) return 1168;
      const [name,release,arch,resource,publisherId]=entry.fullName.split('_');
      if (!name || !release || !arch || !publisherId) return 13;
      const version=release.split('.').map(Number);
      const machine=machines[arch.toLowerCase()];
      if (!Number.isInteger(machine) || version.length!==4 ||
          version.some(value=>!Number.isInteger(value) || value<0 || value>65535)) return 13;
      const strings=[
        [idOffset+16,name],[idOffset+16+3*ptrSize,publisherId],
        [idOffset+16+ptrSize,entry.publisher],[idOffset+16+2*ptrSize,resource],
      ];
      if (isInfo) {
        strings.unshift([8,path]);
        strings.push([8+ptrSize,entry.fullName],[8+2*ptrSize,name+'_'+publisherId]);
      }
      records.push({machine,version,strings,flags:entry.flags ?? 0x20});
    }
    let required=recordSize*records.length;
    for (const {strings} of records) {
      for (const [,text] of strings) if (text) required+=2*(text.length+1);
    }
    if (required>0xffffffff) return 8;
    core.scatter(reply,16n,4,BigInt(required));
    if (!dynamicOnly || aliases) core.scatter(reply,20n,4,BigInt(records.length));
    if (!required) return 0;
    if (required>Number(core.gather(reply,8n,4))) return 122;
    const output=core.gather(reply,0n,8);
    if (!output) return 87;
    if (ptrSize===4 && output+BigInt(required)>0x100000000n) return 998;
    const pages=[];
    try {
      for (let offset=0;offset<required;) {
        const n=Math.min(required-offset,PAGE-Number((output+BigInt(offset))%BigInt(PAGE)));
        const at=core.guestSpan(output,BigInt(offset),BigInt(n),2);
        pages.push({at,offset,n});
        offset+=n;
      }
    } catch { return 998; }
    const buffer=new Uint8Array(required);
    const data=new DataView(buffer.buffer);
    let tail=recordSize*records.length;
    records.forEach(({machine,version,strings,flags},index)=>{
      const entry=index*recordSize;
      if (!aliases) {
        if (isInfo) data.setUint32(entry+4,flags,true);
        data.setUint32(entry+idOffset+4,machine,true);
        for (let i=0;i<4;i++) data.setUint16(entry+idOffset+8+2*i,version[3-i],true);
      }
      for (const [field,text] of strings) {
        if (!text) continue;
        if (ptrSize===4) data.setUint32(entry+field,Number(output)+tail,true);
        else data.setBigUint64(entry+field,output+BigInt(tail),true);
        for (let i=0;i<text.length;i++) data.setUint16(tail+2*i,text.charCodeAt(i),true);
        tail+=2*(text.length+1);
      }
    });
    for (const {at,offset,n} of pages)
      new Uint8Array(core.memory.buffer,Number(at),n).set(buffer.subarray(offset,offset+n));
    return 0;
  }
  // Native registry handles and Win32 HKEYs share the same provider table.
  function registryProviderKey(handle) {
    handle>>>=0;
    return (handle&0xe0000000)===0x60000000 ? handle&0x1fffffff : handle;
  }
  function missingExport(dll, sym, importer, target) {
    const error = Error('Missing export '+(sym<65536n ? '#'+sym : guestString(sym,false))+
      ' in '+guestString(dll,false)+
      (target ? ' (loaded from '+guestString(target,true)+')' : '')+
      (importer ? ', imported by '+guestString(importer,true) : ''));
    error.ntstatus = 0xc0000139;
    return error;
  }
  function readMenu(root, pointerSize, onlyItem=false) {
    // menu-port.h uses native guest pointers.
    const seen=new Set();
    function field(address,offset,width) {
      const va=core.guestSpan(address,BigInt(offset),BigInt(width),1);
      const view=new DataView(core.memory.buffer,Number(va),width);
      return width===8 ? view.getBigUint64(0,true) : view.getUint32(0,true);
    }
    const pointer=(address,index) => BigInt(field(address,index*pointerSize,pointerSize));
    function items(first, one=false) {
      const result=[];
      for (let p=first;p;p=pointer(p,0)) {
        check(!seen.has(p),'Cyclic guest menu');
        seen.add(p);
        const text=pointer(p,2);
        const submenu=pointer(p,1);
        result.push({address:p,text:text ? guestString(text,true) : '',id:field(p,3*pointerSize,4),
          flags:field(p,3*pointerSize+4,4),children:items(submenu && pointer(submenu,0))});
        if (one) break;
      }
      return result;
    }
    return onlyItem ? items(root,true)[0] : items(root && pointer(root,0));
  }
  function guestString(va, wide, limit = 32768, truncate = false) {
    check(!wide || !(va & 1n), 'Invalid guest string');
    const width=wide ? 2 : 1;
    let result='';
    for (let i=0;i<limit;) {
      // Never touch the page following a terminator. One translation also
      // covers an entire page of UTF-16, including unpaired surrogates.
      const offset=BigInt(i*width);
      const count=Math.min(limit-i,(PAGE-Number((va+offset)%4096n))/width);
      const ptr=Number(core.guestSpan(va,offset,BigInt(count*width),1));
      const units=wide ? new Uint16Array(core.memory.buffer,ptr,count)
        : new Uint8Array(core.memory.buffer,ptr,count);
      for (let j=0;j<count;j++) {
        const unit=units[j];
        if (!unit) return result;
        result+=String.fromCharCode(unit);
      }
      i+=count;
    }
    if (truncate) return result;
    throw Error('Unterminated guest string');
  }
  function check(ok, message) { if (!ok) throw Error(message); }
  function wide(ptr, value, capacity) {
    check(ptr && value.length < capacity && !value.includes('\0'), 'Invalid startup string');
    const out = new Uint16Array(core.memory.buffer, Number(ptr), capacity);
    for (let i = 0; i < value.length; ++i) out[i] = value.charCodeAt(i);
    out[value.length] = 0;
  }
  function waitPair(changed,reply) {
    return {op:'waitPair',changed:changed>>>0,object:Number(core.gather(reply,0n,4)),
      timeout:BigInt.asIntN(64,core.gather(reply,8n,8))};
  }
  function processRequest(op, handle, timeout, app, cmd, out) {
      if (op===RPC_SECTION_REAP) {
        if (!options.retiredSections || !Atomics.load(options.retiredSections,0)) return 0;
        if (!out) return 1;
        const {status,values}=options.request({op},true);
        if (status) return 0;
        new Uint32Array(core.memory.buffer,Number(out),4).set(values);
        return values[0] ? 1 : 0;
      }
      if (!options.request) {
        // Standalone processes have no server-issued target handles.
        if (op===RPC_TERMINATE_TARGET) return 0xc0000008;
        if (op!==RPC_PROCESS_TERMINATE) return 0xc00000bb;
        new Uint32Array(core.memory.buffer,Number(out),1)[0] = timeout;
        return 0;
      }
      if (op===RPC_CHILD_MEMORY) {
        const size=Number(cmd);
        if (size<CHILD_MEMORY_HEADER || size>CHILD_MEMORY_HEADER+CHILD_MEMORY_CHUNK) return 0xc000000d;
        const buffer=new SharedArrayBuffer(size);
        const bytes=new Uint8Array(buffer);
        bytes.set(new Uint8Array(core.memory.buffer,Number(app),size));
        const reply=options.request({op,handle:handle>>>0,operation:timeout,buffer});
        if (!reply.status) new Uint8Array(core.memory.buffer,Number(app),size).set(bytes);
        return reply.status;
      }
      if (op===RPC_OBJECT_INFO) {
        const buffer=timeout===2 ? new SharedArrayBuffer(120) : undefined;
        const reply=options.request({op,handle:handle>>>0,timeout,buffer});
        if (!reply.status) {
          if (buffer) new Uint8Array(core.memory.buffer,Number(app),120).set(new Uint8Array(buffer));
          new Uint32Array(core.memory.buffer,Number(out),4).set(reply.values);
        }
        return reply.status;
      }
      if (op===RPC_SET_THREAD_TOKEN) {
        const data=app ? new Uint8Array(core.memory.buffer,Number(app),core.tokenDataSize()).slice() : null;
        return options.request({op,handle:handle>>>0,level:timeout,data}).status;
      }
      if (op===RPC_GET_THREAD_TOKEN) {
        const buffer=new SharedArrayBuffer(core.tokenDataSize());
        const reply=options.request({op,handle:handle>>>0,buffer});
        if (!reply.status) {
          new Uint8Array(core.memory.buffer,Number(app),buffer.byteLength).set(new Uint8Array(buffer));
          new Uint32Array(core.memory.buffer,Number(out),1)[0]=reply.values[0];
        }
        return reply.status;
      }
      if (op===RPC_DUP_HANDLE) {
        const words=new Uint32Array(core.memory.buffer,Number(out),4);
        const [from,access,attributes,flags]=words;
        const reply=options.request({op,from,handle:handle>>>0,to:timeout>>>0,access,attributes,flags});
        if (!reply.status) words[0]=reply.values[0];
        return reply.status;
      }
      if (op===RPC_SECTION_PUBLISH || op===RPC_SECTION_IMPORT) {
        const info=new Uint32Array(core.memory.buffer,Number(out),4);
        const bytes=cmd ? new Uint8Array(core.memory.buffer,Number(app),Number(cmd)) : null;
        const reply=options.request({op,handle:handle>>>0,process:timeout>>>0,bytes,
          access:info[0],protection:info[1],attributes:info[2],flags:info[3]},true);
        info.set(reply.values);
        return reply.status;
      }
      const wideString = ptr => ptr ? guestString(ptr,true) : null;
      const message = {op, handle:handle >>> 0, timeout:timeout >>> 0, path:wideString(app)};
      if (op===RPC_PROCESS_CREATE && timeout===1) {
        const item=index=>core.gather(cmd,BigInt(index*8),8);
        const count=Number(item(9)), size=Number(item(3));
        // The server carries a DWORD byte count of 32-bit handles. The startup
        // mapping includes four 64-bit fields and a double UTF-16 terminator.
        if (count<0 || count*4>0xffffffff || size<0 || size+36>0xffffffff || size%2) return 0xc000000d;
        const list=item(8),env=item(2);
        if ((count && !core.guestCanRead(list,BigInt(count)*8n)) ||
            (size && !core.guestCanRead(env,BigInt(size)))) return 0xc0000005;
        const handles=[];
        for (let i=0;i<count;i++) {
          const h=core.gather(list,BigInt(i*8),8);
          if (h>0xffffffffn) return 0xc0000008;
          handles.push(Number(h));
        }
        let environment;
        if (size) {
          try { environment=new Uint8Array(size); }
          catch (error) {
            if (error instanceof RangeError) return 0xc0000017;
            throw error;
          }
          copyGuestBytes(env,environment);
        }
        const token=core.launchToken(item(14));
        if (!token) return 0xc0000008;
        const primaryToken=new Uint8Array(core.memory.buffer,Number(token),core.tokenDataSize()).slice();
        message.command=wideString(item(0));
        message.launch={cwd:wideString(item(1)) || undefined,environment,inherit:!!item(10),breakaway:!!item(11),handles,
          job:Number(item(12)),noChildProcesses:!!item(13),primaryToken,
          std:[4,5,6].map(i=>Number(item(i)&0xffffffffn)),console:Number(item(7)&0xffffffffn)};
      } else message.command=wideString(cmd);
      const reply = options.request(message,isMappingLockedRPC(op));
      new Uint32Array(core.memory.buffer,Number(out),4).set(reply.values);
      return reply.status;
  }
  // Resolve Windows profile paths from the connected registry. Never inherit
  // arbitrary host environment entries. Standalone guests keep Wine's defaults.
  function initializeEnvironment(processors) {
    if (!core.setInitialVariable) return;
    const cu=0x80000001,lm=0x80000002;
    const windows='Software\\Microsoft\\Windows\\CurrentVersion';
    const profileList='Software\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList';
    const folders=windows+'\\Explorer\\User Shell Folders';
    // Mirror the loader's defaults for REG_EXPAND_SZ values.
    const root='C:\\windows';
    const env=new Map([['SYSTEMROOT',root],['SYSTEMDRIVE',root.slice(0,2)],['WINDIR',root]]);
    function read(hive,path,name,list=false) {
      const capacity=list ? 65536 : 2048;
      const result=readShellRegistry(hive,path,name,capacity);
      if (result.status) return;
      const [type,bytes]=result.values;
      if ((type!==1 && type!==2) || !bytes || bytes>capacity || bytes%2) return;
      const text=String.fromCharCode(...new Uint16Array(result.raw,0,bytes/2)).replace(/\0+$/,'');
      if (!text || text.includes('\0')) return;
      const value=type===1 ? text : text.replace(/%([^%]+)%/g,(m,k)=>env.get(k.toUpperCase()) ?? m);
      if (list) return value;
      if (/^[a-z]:\\/i.test(value) && !/%[^%]+%/.test(value)) return value;
    }
    function set(key,value) {
      if (!value || value.length>=32767) return;
      // Reuse the CWD page after the process parameters own their copy.
      // A merged machine and user PATH can exceed that page.
      const ptr=core.cwdBuffer();
      wide(ptr,key,key.length+1);
      let address=0n;
      if (key.length+value.length+2<=2048) wide(Number(ptr)+(key.length+1)*2,value,value.length+1);
      else {
        const text=new Uint16Array(value.length+1);
        for (let i=0;i<value.length;i++) text[i]=value.charCodeAt(i);
        address=core.allocateInitialValue(text.length);
        check(address,'Could not allocate guest environment value');
        storeGuestBytes(address,new Uint8Array(text.buffer));
      }
      check(core.setInitialVariable(key.length+1,address),'Could not initialize guest environment');
      env.set(key.toUpperCase(),value);
    }
    // Wine's wineboot derives the machine environment from CPUID. Match the
    // virtual CPU (signature 000a0671), never the browser host's CPU.
    const wow64=isI386(file);
    set('NUMBER_OF_PROCESSORS',String(processors));
    set('PROCESSOR_ARCHITECTURE',wow64 ? 'x86' : 'AMD64');
    if (wow64) set('PROCESSOR_ARCHITEW6432','AMD64');
    set('PROCESSOR_IDENTIFIER','Intel64 Family 6 Model 167 Stepping 1, GenuineIntel');
    set('PROCESSOR_LEVEL','6');
    set('PROCESSOR_REVISION','a701');
    if (!options.profileEnvironment || !options.registryProvider || !options.request) return;
    const profile=read(cu,'Volatile Environment','USERPROFILE');
    if (!profile) return;
    set('ComSpec',root+'\\System32\\cmd.exe');
    set('USERPROFILE',profile);
    set('HOMEDRIVE',profile.slice(0,2));
    set('HOMEPATH',profile.slice(2));
    set('ProgramData',read(lm,profileList,'ProgramData'));
    set('PUBLIC',read(lm,profileList,'Public'));
    set('ProgramFiles',read(lm,windows,'ProgramFilesDir'));
    set('ProgramFiles(x86)',read(lm,windows,'ProgramFilesDir (x86)'));
    set('ProgramW6432',env.get('PROGRAMFILES'));
    set('LOCALAPPDATA',read(cu,folders,'Local AppData'));
    set('APPDATA',read(cu,folders,'AppData'));
    set('TEMP',read(cu,'Environment','TEMP'));
    set('TMP',read(cu,'Environment','TMP'));
    // Windows appends the user's search path to the machine path.
    // Only use the connected registry and expand known guest variables.
    const system='System\\CurrentControlSet\\Control\\Session Manager\\Environment';
    const machine=read(lm,system,'Path',true) || root+'\\System32;'+root;
    env.set('PATH',machine);
    const user=read(cu,'Environment','Path',true);
    const paths=user ? machine+(machine.endsWith(';') ? '' : ';')+user : machine;
    set('Path',paths);
    set('PATHEXT',read(cu,'Environment','PATHEXT',true) ||
      read(lm,system,'PATHEXT',true) || '.COM;.EXE;.BAT;.CMD');
  }
  function readShellRegistry(hive,path,name,capacity) {
    if (!options.registryProvider || !options.request) return {status:2};
    if (options.registryQueryPath) {
      const raw=new SharedArrayBuffer(capacity);
      return {...options.request({op:'registryQuery',handle:hive,path,name,capacity,buffer:raw}),raw};
    }
    const opened=options.request({op:'registryOpen',handle:hive,path,access:1});
    if (opened.status) return opened;
    const handle=opened.values[0];
    try {
      const raw=new SharedArrayBuffer(capacity);
      const value=options.request({op:'registryQuery',handle,name,capacity,buffer:raw});
      return {...value,raw};
    } finally {
      options.request({op:'registryClose',handle});
    }
  }
  const fileChunkSize = 65536;
  let gamepadSnapshot;
  let fileBuffer,registryBuffer,threadTimesBuffer,threadDescriptionBuffer,processImageNameBuffer;
  // One window per worker, separate from the ordinary inline scratch buffer.
  // The file provider grants it only for a synchronous immutable snapshot.
  // Cursor, first byte and end are absolute 64-bit offsets. A negative cursor
  // means a different worker, range lock, seek or close took it back.
  let readWindow,readWindowBytes,lastReadHandle;
  // The provider can lend us just a synchronous file position without
  // lending us bytes. A negative value sends the next seek to the provider.
  let seekPosition;
  function offerPosition(handle) {
    if ((handle&0xf0000003)!==0x40000001) return;
    if (seekPosition?.handle!==handle) {
      const cursor=new BigInt64Array(new SharedArrayBuffer(8));
      cursor[0]=-1n;
      seekPosition={handle,cursor};
    }
    return seekPosition.cursor;
  }
  function transferBuffer(size,Type=SharedArrayBuffer) {
    try { return new Type(size); }
    catch (error) {
      if (error instanceof RangeError) return null;
      throw error;
    }
  }
  function readChunks(handle,count,copy,fileOffset,{section,executable=false,native=false}) {
    let readAhead;
    if (!section && fileOffset===undefined && count>0 && count<=4096) {
      let capacity=fileChunkSize;
      if (readWindow?.handle===handle) {
        const {cursor,bytes}=readWindow;
        const pos=Atomics.load(cursor,0);
        if (pos>=0n) {
          const end=pos+BigInt(count);
          if (pos>=cursor[1] && end<=cursor[2] && Atomics.compareExchange(cursor,0,pos,end)===pos) {
            const offset=Number(pos-cursor[1]);
            copy(bytes.subarray(offset,offset+count),0);
            return {error:0,offset:count};
          }
          // Grow only after consuming a complete grant on this handle. A
          // seek, competing reader or lock revokes the cursor before reuse.
          if (end>cursor[2] && cursor[2]-cursor[1]===BigInt(bytes.length))
            capacity=Math.min(1024*1024,bytes.length*2);
        }
      }
      // -2 means this provider/handle did not grant a window. Do not
      // allocate another shared cursor for every byte of a writable file.
      if (lastReadHandle===handle && (handle&0xf0000003)===0x40000001 &&
          !(readWindow?.handle===handle && Atomics.load(readWindow.cursor,0)===-2n)) {
        // Start on the second short read. Never expose this buffer to a
        // file-system adapter or use it for pipes, sections or positioned IO.
        if (!readWindowBytes || readWindowBytes.length<capacity)
          readWindowBytes=new Uint8Array(new SharedArrayBuffer(capacity));
        const cursor=new BigInt64Array(new SharedArrayBuffer(24));
        cursor[0]=-2n;
        readAhead={cursor,bytes:readWindowBytes.subarray(0,capacity)};
        readWindow={handle,...readAhead};
      }
      lastReadHandle=handle;
    }
    // Reserve a single file range per ReadFile even when several threads share the handle.
    // The provider already returns the reserved range in a single message.
    // Use short-lived storage for larger inline reads so idle workers do
    // not retain a multi-megabyte high-water mark. Keep the chunked path
    // for very large reads and providers that only reserve the range.
    // A pipe read consumes a single request and cannot fall back to the
    // offset-based disk protocol, even when larger than an inline disk read.
    const pipe=(handle&0xf0000003)===0x50000003;
    let inline;
    if (!section && (pipe || count<=16*1024*1024)) {
      inline=count>fileChunkSize ? transferBuffer(count) : (fileBuffer ??= new SharedArrayBuffer(fileChunkSize));
      if (!inline && pipe) return {error:8,offset:0};
    }
    const range=options.request({op:'fileBeginRead',handle,count,...(native ? {native} : {}),
      ...(inline ? {inline} : {}), ...(readAhead ? {readAhead} : {}),
      ...(fileOffset===undefined && !section && seekPosition?.handle===handle ? {position:seekPosition.cursor} : {}),
      ...(fileOffset===undefined ? {} : {offset:fileOffset,seek:!section}), ...(section ? {section,executable} : {})});
    if(range.status && !(range.status===234 && range.values[3]===2)) return {error:range.status,offset:0};
    const mode=range.values[3]&3, notify=range.values[3]&4;
    const [low,length,high=0]=range.values;
    const start=(low>>>0)+(high>>>0)*0x100000000;
    if (length!==(length>>>0) || length>count) return {error:87,offset:0};
    // Older request implementations only reserve the range.
    if (section && mode===1) return {error:0,offset:length};
    if (inline && mode===2 && length<=inline.byteLength) {
      if (length) copy(new Uint8Array(inline,0,length),0);
      return {error:range.status,offset:length,notify};
    }
    fileBuffer ??= new SharedArrayBuffer(fileChunkSize);
    let offset=0;
    while(offset<length) {
      const size=Math.min(length-offset,fileChunkSize);
      const reply=options.request({op:'fileRead',handle,count:size,offset:start+offset,buffer:fileBuffer});
      if(reply.status) return {error:reply.status,offset};
      const received=reply.values?.[0] ?? size;
      if (received!==(received>>>0) || received>size) return {error:87,offset};
      copy(new Uint8Array(fileBuffer,0,received),offset);
      offset+=received;
      if (received<size) break;
    }
    return {error:0,offset,notify};
  }
  let guestReady=false;
  function currentDirectory() {
    if (!guestReady) return undefined;
    const ptr=core.snapshotCurrentDirectory();
    if (!ptr) return undefined;
    let dir='';
    for (const c of new Uint16Array(core.memory.buffer,Number(ptr),260)) {
      if (!c) return dir;
      dir+=String.fromCharCode(c);
    }
    return undefined;
  }
  let libraryPathBuffer, libraryBuffer;
  function readLibrary(name, importerPath, i386 = false, searchFlags = 0, alteredPath, tableImport = false, mapping = false) {
    if (!options.request) return;
    libraryPathBuffer ??= new SharedArrayBuffer(260 * Uint16Array.BYTES_PER_ELEMENT);
    const warpInfo = !i386 && core.enableGuestWarpKmt && /(?:^|[\\/])(?:dxgi|d3d10warp)\.dll$/i.test(name)
      ? new SharedArrayBuffer(8) : undefined;
    // The broker can return a small image with the open reply. Never retain
    // the shared scratch buffer as PE backing across recursive DLL loads.
    libraryBuffer ??= new SharedArrayBuffer(256*1024);
    const key=(i386 ? 'i386-' : '') + name.slice(name.lastIndexOf('\\')+1).toLowerCase();
    const candidate=options.libraries?.[key];
    const bundled=candidate?.buffer instanceof SharedArrayBuffer ? key : undefined;
    // Unimplemented PE32 system imports have Wine-style deferred IAT slots.
    // Mounting the host system directory must not pull its native DLL graph
    // into that path. Explicit loads and application DLLs still resolve normally.
    const deferSystem = i386 && tableImport && !candidate && !/[\\/:]/.test(name) &&
      options.getI386Imports?.().has(name.toLowerCase());
    // During mapping the server can copy sections straight into their final
    // frames. Raw NLS callers and the legacy whole-file profiler need all bytes.
    const sections=mapping && !!options.execution && (i386 || !options.jit?.pulmu);
    const open = options.request({op:'libraryOpen',inline:libraryBuffer,sections,paging:sections && !!options.cpuCompiler,bundled,name,importerPath,i386,deferSystem,defaultDirs:!!(searchFlags&0x1000),searchFlags,alteredPath,warpInfo,pathBuffer:libraryPathBuffer,
      cwd:/^[a-z]:[\\/]/i.test(name) ? undefined : currentDirectory()});
    if (open.status === 2) return;
    check(!open.status, 'Could not resolve dependency '+name);
    const [handle,size,pathLength,flags] = open.values;
    const inline=!!(flags&0x10000),bulk=!!(flags&0x20000),local=!!(flags&0x40000);
    const direct=!!(flags&0x80000), imageFlags=flags&~0x1f0000;
    let source;
    try {
      const path = String.fromCharCode(...new Uint16Array(libraryPathBuffer,0,pathLength));
      let bytes;
      if (local) {
        check(bundled && candidate.byteLength===size, 'Mismatched bundled image '+path);
        bytes=candidate;
      } else if (inline) {
        bytes=new Uint8Array(libraryBuffer,0,size).slice();
      } else if (direct) {
        check(sections && bulk && size>libraryBuffer.byteLength,'Invalid section transfer for '+path);
        bytes=new Uint8Array(libraryBuffer).slice();
        source={size,handle,pages:flags&0x100000 ? handle : 0,close:()=>options.request({op:'libraryClose',handle})};
      } else if (bulk) {
        // Give this mapping its own buffer. Recursive loads can use the
        // normal scratch area without invalidating the caller's PE data.
        bytes=new Uint8Array(new SharedArrayBuffer(size));
        const read=options.request({op:'libraryRead',handle,offset:0,count:size,buffer:bytes.buffer});
        check(!read.status && read.values[0]===size, 'Could not read '+path);
      } else {
        bytes=new Uint8Array(size);
        for (let offset=0;offset<size;offset+=fileChunkSize) {
          const count=Math.min(size-offset,fileChunkSize);
          const read=options.request({op:'libraryRead',handle,offset,count,buffer:libraryBuffer});
          check(!read.status && read.values[0]===count, 'Could not read '+path);
          bytes.set(new Uint8Array(libraryBuffer,0,count),offset);
        }
      }
      const warpVersion=warpInfo && new BigUint64Array(warpInfo)[0];
      return {path,bytes,source,verifiedFixture:imageFlags&7,d3dxSurface:!!(imageFlags&8),bundled:!!(imageFlags&16),warpVersion};
    } finally {
      if (!inline && !local && !source) options.request({op:'libraryClose',handle});
    }
  }
  const images = [];
  const bundledImages = new Set();
  let attachFailure, localeDataPath, nativeNlsInit, nativeNlsReset;
  const codePages=new Map();
  function installNlsFile(bytes) {
    const base=core.mapLocaleNls(bytes.length);
    check(base,'Could not map Windows NLS data');
    for (let offset=0;offset<bytes.length;offset+=PAGE) {
      const chunk=bytes.subarray(offset,offset+PAGE);
      const ptr=core.guestSpan(base,BigInt(offset),BigInt(chunk.length),1);
      new Uint8Array(core.memory.buffer,Number(ptr),chunk.length).set(chunk);
    }
    return base;
  }
  function codePageNls(codePage) {
    if (codePages.has(codePage)) return codePages.get(codePage);
    if (!localeDataPath || !codePage || codePage>65535) return;
    const file=readLibrary(localeDataPath.replace(/locale\.nls$/i,'c_'+String(codePage).padStart(3,'0')+'.nls'));
    if (!file) return;
    const {bytes}=file;
    const header=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const words=Math.floor(bytes.length/2), get=i=>header.getUint16(2*i,true);
    check(words>=270 && get(1)===codePage && get(0)>=13 &&
      get(0)+258<words && get(0)+get(get(0))+1<words, 'Invalid Windows code page table '+codePage);
    const result={base:installNlsFile(bytes),size:Math.ceil(bytes.length/PAGE)*PAGE};
    codePages.set(codePage,result);
    return result;
  }
  function bootstrapNativeNls() {
    if (!localeDataPath || !nativeNlsInit || !nativeNlsReset) return;
    // A localized KernelBase uses the same East Asian page for ANSI
    // and OEM. Bare process launches retain the en-US NLS defaults.
    const ansi=codePageNls(options.codePage ?? 1252), oem=codePageNls(options.codePage ?? 437);
    const cases=readLibrary(localeDataPath.replace(/locale\.nls$/i,'l_intl.nls'));
    if (!ansi || !oem || !cases) return;
    const {bytes}=cases;
    const header=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    check(bytes.length>=8 && 2*(header.getUint16(2,true)+3)<bytes.length,
      'Invalid Windows Unicode case table');
    check(core.initializeNativeNls(nativeNlsInit,nativeNlsReset,ansi.base,oem.base,installNlsFile(bytes)),
      'Could not initialize native Windows code page tables');
  }
  let readingLoader = false;
  function threadImage(va, collect) {
    // The worker that maps an image may differ from the one reporting a fault.
    // Read only the AMD64 loader's shared InLoadOrder list, without taking the
    // loader lock on a failing thread. Ignore incomplete or changing entries.
    if (readingLoader || !options.thread || !core.NtCurrentTeb) return;
    const read = (p, n=8) => p && core.guestCanRead(p,BigInt(n)) ? core.gather(p,0n,n) : 0n;
    readingLoader = true;
    try {
      const peb = read(core.NtCurrentTeb()+0x60n);
      const ldr = peb && read(peb+0x18n);
      if (!ldr) return;
      const head = ldr+0x10n;
      let entry = read(head);
      for (let i=0; i<1024 && entry && entry!==head; i++,entry=read(entry)) {
        const base = read(entry+0x30n);
        if (!base || (!collect && va<base)) continue;
        const end = base + read(entry+0x40n,4);
        if (end===base || (!collect && va>=end)) continue;
        const size = Number(read(entry+0x58n,2));
        const buf = read(entry+0x60n);
        if (!buf || !size || size>520 || size%2 || !core.guestCanRead(buf,BigInt(size))) continue;
        let name = "";
        for (let j=0;j<size;j+=2) name+=String.fromCharCode(Number(core.gather(buf,BigInt(j),2)));
        if (/[\x00-\x1f\\/]/.test(name)) continue;
        if (!collect) return {base,name};
        collect.push({base,end,name});
      }
    } catch { /* Keep the original fault if the module was unloaded. */ }
    finally { readingLoader = false; }
  }
  function traceImages() {
    // Snapshot the shared loader once per detailed report. The current
    // worker's own mappings also cover PE32 and partially loaded images.
    if (!options.thread) return images;
    const result = images.slice();
    threadImage(undefined,result);
    return result;
  }
  function location(va) {
    const hex = n => '0x' + n.toString(16);
    const image = images.find(image => va >= image.base && va < image.end) ?? threadImage(va);
    return image ? image.name + '+' + hex(va - image.base) + ' (' + hex(va) + ')' : hex(va);
  }
  function storeGuestBytes(address,bytes) {
    for (let i=0;i<bytes.length;) {
      const n=Math.min(bytes.length-i,PAGE-Number((address+BigInt(i))%4096n));
      const ptr=core.guestSpan(address,BigInt(i),BigInt(n),2);
      new Uint8Array(core.memory.buffer,Number(ptr),n).set(bytes.subarray(i,i+n));
      i+=n;
    }
  }
  function readIntoGuest(handle,dest,count,fileOffset,native=false) {
    if ((handle&0xf0000003)===0x40000003) {
      const output=new SharedArrayBuffer(Math.min(count,16*1024*1024));
      const result=options.request({op:'consoleIssue',handle,fn:6,input:new Uint8Array(),output});
      if (result.status || result.values[0]>>>31) return {error:result.status||109,offset:0};
      const n=Math.min(output.byteLength,result.values[1]>>>0);
      storeGuestBytes(dest,new Uint8Array(output,0,n));
      return {error:0,offset:n};
    }
    return readChunks(handle,count,(bytes,offset)=>storeGuestBytes(dest+BigInt(offset),bytes),
      fileOffset,{native});
  }
  // Disk I/O may complete inline. Explicit offsets apply to synchronous
  // handles too (e.g. SQLite journal writes), in both guest word sizes.
  function beginDiskIo(overlapped,word,writing) {
    if (!overlapped) return {};
    const offset=BigInt(2*word);
    const at=BigInt.asIntN(64,core.gather(overlapped,offset,8));
    const rawEvent=core.gather(overlapped,offset+8n,word);
    const h=rawEvent&~1n;
    if (at!==-2n && (at<(writing ? -1n : 0n) || at>BigInt(Number.MAX_SAFE_INTEGER))) return {error:87};
    if (h>0xffffffffn) return {error:6};
    const event=Number(h);
    if (event) {
      const reset=options.request({op:RPC_EVENT_CHANGE,handle:event,timeout:0});
      if (reset.status) return {error:reset.status===0xc0000022 ? 5 : 6};
    }
    core.scatter(overlapped,0n,word,0x103n);
    return {fileOffset:at===-2n ? undefined : Number(at),event,skipPort:!!(rawEvent&1n)};
  }
  function completeDiskIo(handle,overlapped,word,io,out,count,error,notify) {
    if (out) core.scatter(out,0n,4,BigInt(count));
    if (overlapped) {
      core.scatter(overlapped,BigInt(word),word,BigInt(count));
      core.scatter(overlapped,0n,word,BigInt(providerNtStatus(error)));
      // The waiting guest thread can reclaim both the buffer and OVERLAPPED
      // as soon as it dequeues a packet. Publish their contents first.
      if (notify && !error && !io.skipPort)
        options.request({op:'diskIoSuccess',handle,address:overlapped,count});
      if (io.event) options.request({op:RPC_EVENT_CHANGE,handle:io.event,timeout:1});
    }
    return error;
  }
  // OVERLAPPED is owned by the guest until completion. Translate its
  // fields and buffer while the issuing thread's address space is active.
  // The broker can then publish the byte count before it signals hEvent.
  function sharedIo(overlapped,address,count,eventHandle,word) {
    const size=BigInt(word);
    if (overlapped&(size-1n) || !(memory.buffer instanceof SharedArrayBuffer)) return 87;
    const Field=word===4 ? Uint32Array : BigUint64Array;
    const field=offset=>new Field(memory.buffer,
      Number(core.guestSpan(overlapped,offset,size,2)),1);
    const rawEvent=eventHandle ?? core.gather(overlapped,2n*size+8n,word);
    const event=rawEvent&~1n;
    if (event>0xffffffffn) return 6;
    const io={address:overlapped,status:field(0n),information:field(size),event:Number(event),skipPort:!!(rawEvent&1n)};
    if (count) {
      // Keep each contiguous run as one shared view. Large buffers may have
      // many guest pages, and crossing a page does not imply a host discontinuity.
      io.pages=[];
      let start=0,length=0;
      for (let i=0;i<count;) {
        const n=Math.min(count-i,PAGE-Number((address+BigInt(i))%BigInt(PAGE)));
        const at=Number(core.guestSpan(address,BigInt(i),BigInt(n),2));
        if (length && at!==start+length) {
          io.pages.push(new Uint8Array(memory.buffer,start,length));
          length=0;
        }
        if (!length) start=at;
        length+=n;
        i+=n;
      }
      io.pages.push(new Uint8Array(memory.buffer,start,length));
    }
    Atomics.store(io.information,0,word===4 ? 0 : 0n);
    Atomics.store(io.status,0,word===4 ? 0x103 : 0x103n);
    return io;
  }
  function pipeIo(handle,overlapped,address,count,out,bytes,op=bytes ? 'fileWrite' : 'fileBeginRead',eventHandle,word=8) {
    const receives=op==='fileBeginRead' || op==='pipeTransact';
    const io=sharedIo(overlapped,address,receives ? count : 0,eventHandle,word);
    if (typeof io==='number') return io;
    if (receives && !count) io.pages=[];
    const result=options.request({op,handle,count,bytes,io});
    if ((!result.status || result.status===234) && out) core.scatter(out,0n,4,BigInt(result.values[0]));
    return result.status;
  }
  function consoleIo(handle,code,request) {
    if (!options.request || !request) return 6;
    const u32=(at,offset)=>Number(core.gather(at,BigInt(offset),4))>>>0;
    const ptr=(at,offset)=>core.gather(at,BigInt(offset),8);
    const input=ptr(request,0),size=u32(request,8),extra=u32(request,12);
    const out=ptr(request,16),capacity=u32(request,24),limit=16*1024*1024;
    const load=(address,n)=>{
      const bytes=new Uint8Array(n);
      copyGuestBytes(address,bytes);
      return bytes;
    };
    if (size+extra>limit || capacity>limit) return 87;
    let bytes=0;
    if (code>>>24) {
      // User I/O: CONSOLE_MSG_HEADER, fixed arguments and any string/array.
      // Only the message body, not the header, is present in the reply.
      if (size>1024 || extra+size+8>limit || capacity+size>limit) return 87;
      const data=new Uint8Array(8+size+extra);
      new Uint32Array(data.buffer,0,2).set([code,size]);
      if (size) copyGuestBytes(input,data.subarray(8,8+size));
      if (extra) copyGuestBytes(ptr(request,32),data.subarray(8+size));
      const output=new SharedArrayBuffer(size+capacity);
      const reply=options.request({op:'consoleIssue',fn:7,handle,input:data,output,write:code===0x01000006 || code===0x02000000 || code===0x02000003 ||
          code===0x02000006 || code===0x0200000a || code===0x0200000c || code===0x0200000d || code===0x02000011});
      if (reply.status) return reply.status;
      if (reply.values[0]>>>31) return reply.values[0];
      bytes=Math.min(capacity,reply.values[1]>>>0);
      if (size) storeGuestBytes(input,new Uint8Array(output,0,size));
      if (bytes) storeGuestBytes(out,new Uint8Array(output,size,bytes));
    } else {
      const q={op:'consoleDevice',handle,code};
      let destination=out;
      if (code===0x500006 || code===0x50000b) {
        if (code===0x500006) q.output=new SharedArrayBuffer(capacity);
        if (size || code===0x50000b) {
          if (size<40 || !input) return 87;
          q.id=ptr(input,0);
          q.status=u32(input,8);
          q.information=u32(input,16);
          const n=u32(input,32);
          if (n>limit) return 87;
          q.offset=u32(input,36);
          if (n) q.bytes=load(ptr(input,24),n);
        }
      } else if (code===0x50000f || code===0x500013) {
        if (!input || size<24) return 87;
        q.id=ptr(input,0);
        destination=ptr(input,8);
        const n=u32(input,16);
        if (n>limit) return 87;
        q.offset=u32(input,20);
        if (code===0x50000f) q.output=new SharedArrayBuffer(n);
        else q.bytes=load(destination,n);
      } else if (code===0x50001f) {
        if (!input || size<8) return 87;
        q.inputEvent=u32(input,0);
      }
      const reply=options.request(q);
      if (reply.status) return reply.status;
      bytes=reply.values[0]>>>0;
      if (bytes && q.output) storeGuestBytes(destination,new Uint8Array(q.output,0,bytes));
    }
    core.scatter(request,28n,4,BigInt(bytes));
    return 0;
  }
  function copyGuestBytes(address,destination) {
    const length=destination.byteLength;
    const linear=length>PAGE ? core.linearRead?.(address,BigInt(length)) : 0n;
    if (linear) {
      destination.set(new Uint8Array(core.memory.buffer,Number(linear),length));
      return;
    }
    for (let offset=0;offset<length;) {
      const n=Math.min(length-offset,PAGE-Number((address+BigInt(offset))%4096n));
      const ptr=core.guestSpan(address,BigInt(offset),BigInt(n),1);
      destination.set(new Uint8Array(core.memory.buffer,Number(ptr),n),offset);
      offset+=n;
    }
  }
  function readGuestWideText(address, size) {
    let result='';
    if (!size) return result;
    const units=new Uint16Array(Math.min(size,2048));
    for (let i=0;i<size;i+=units.length) {
      const n=Math.min(units.length,size-i);
      copyGuestBytes(address+BigInt(i*2),new Uint8Array(units.buffer,0,n*2));
      result+=String.fromCharCode(...units.subarray(0,n));
    }
    return result;
  }
  function nativeRegistryText(address,size) {
    const result=readGuestWideText(address,size);
    if (result.includes('\0')) return undefined;
    return result;
  }
  function writeRegistryValue(handle,name,type,address,size) {
    if (!options.registryProvider || !options.request) return 6;
    if (size>65536) return 223;
    if (size && !address) return 87;
    const bytes=new Uint8Array(size);
    copyGuestBytes(address,bytes);
    return options.request({op:'registryWrite',handle,name,type:type>>>0,bytes}).status;
  }
  const providerNtStatus = status => ({
    0:0, 1:0xc0000010, 2:0xc0000034, 5:0xc0000022, 6:0xc0000008, 8:0xc0000017, 13:0xc00001b0,
    33:0xc0000054, 38:0xc0000011, 50:0xc00000bb, 87:0xc000000d, 109:0xc000014b, 122:0xc0000023,
    223:0xc0000904, 234:0x80000005, 259:0x8000001a, 995:0xc0000120,
    1018:0xc000017c, 1020:0xc0000180, 1224:0xc0000243,
  })[status] ?? 0xc0000001;
  let registryExtendedBuffer;
  const fileViewReleases=[];
  const memoryLimit=16*2**30;
  const memory = options.thread?.memory ?? (WebAssembly.Module.imports(module).some(i => i.kind === 'memory')
    ? new WebAssembly.Memory({address:'i64', initial:256n, maximum:BigInt(memoryLimit/65536), shared:true}) : undefined);
  // All threads and processes share the server's uptime, including the
  // timestamps assigned to buffered input before a process polls it.
  const tickOrigin = options.tickOrigin ?? performance.timeOrigin;
  const tickOffset = performance.timeOrigin - tickOrigin;
  const uptime = options.frameClock
    ? () => frameClockTime(options.frameClock,tickOffset+performance.now())
    : () => tickOffset+performance.now();
  // Code that polls KUSER_SHARED_DATA directly may never call a timing API.
  // Use the same uptime as GetTickCount64 and the wall clock behind precise
  // FILETIME, including at CPU yields in synchronous, non-JIT guests.
  let lastClockTick=-1;
  function refreshClock(utc) {
    const ms=Math.max(0,Math.floor(uptime()));
    if (guestReady && (ms!==lastClockTick || utc!==undefined)) {
      lastClockTick=ms;
      core.updateSharedClock(BigInt(ms),utc ??
        (116444736000000000n+BigInt(Math.floor(performance.timeOrigin+performance.now()))*10000n));
    }
    return ms;
  }
  let audioScalar;
  let sectionLease,announcedNativeStore=false;
  const cpuName = typeof createPulmuProcessor === 'function' ? 'Pulmu' : 'kwemu';
  let pulmuProcessor;
  const core = new WebAssembly.Instance(module, {browser: {
    memory,
    pulmuRun(frame, budget, compat, soleThread, advanced, epoch) {
      pulmuProcessor ??= createPulmuProcessor(module, core, memory, BigInt(memoryLimit/65536), location, options, traceImages);
      return pulmuProcessor(frame, budget, compat, soleThread, advanced, epoch);
    },
    sectionAccess(page,op) {
      const bitmap=options.sectionPages;
      if (!bitmap) return;
      if (op===2) {
        if (sectionLease) {
          const reply=options.request({op:'sectionEnd',writes:[...sectionLease]},true);
          sectionLease=undefined;
          if (reply.status) throw Error('Failed to release mapped section pages');
        }
        return;
      }
      if (!(Atomics.load(bitmap,page>>>5)&(1<<(page&31)))) return;
      if (op===3 || op===4) {
        // Writable spans (3) can outlive a call. Completed copies (4)
        // need just one comparison. Publish the page before notifying
        // the group, which can then discover it at any IPC boundary.
        const pages=op===3 ? options.nativeSectionPages : options.storedSectionPages;
        Atomics.or(pages,page>>>5,1<<(page&31));
        if (!announcedNativeStore) {
          Atomics.store(options.nativeSectionActivity,0,1);
          announcedNativeStore=true;
        }
        return;
      }
      if (!sectionLease) {
        const reply=options.request({op:'sectionBegin'},true);
        if (reply.status) throw Error('Failed to acquire mapped section pages');
        sectionLease=new Set();
      }
      if (op) sectionLease.add(page);
    },
    ticks() { return BigInt(refreshClock()); },
    cpuEntropy(out) {
      try {
        const bytes=crypto.getRandomValues(new Uint8Array(8));
        new Uint8Array(memory.buffer,Number(out),8).set(bytes);
        return 1;
      } catch { return 0; }
    },
    performanceCounter() {
      // Convert the shared monotonic origin of the browser contexts to microseconds.
      return BigInt(Math.floor((tickOrigin + uptime()) * 1000));
    },
    audioBuffer(op,va) {
      // Web Audio consumes samples in real time, including when D3D9 is
      // pacing the guest clock. All process workers share tickOrigin.
      if (op===8) return Math.floor(performance.now()+tickOffset)>>>0;
      if (op===9) {
        // The audio endpoint gets copied data only. Keep all pointer
        // translation here, on the worker that owns the guest mapping.
        const [command,context,object,param,option,input,length,output,count]=
          Array.from({length:9},(_,i)=>Number(core.gather(va,BigInt(4*i),4)));
        if (!options.request || count>65536 || length>0x10000000 ||
            (command!==11 && (length>65536*4 || length%4))) return 0xa003;
        const bytes=length ? new Uint8Array(length) : undefined;
        if (bytes) copyGuestBytes(BigInt(input),bytes);
        // Only one synchronous command can be outstanding on this thread.
        let reply;
        if (count===1) {
          audioScalar??=new Int32Array(new SharedArrayBuffer(4));
          audioScalar[0]=0;
          reply=audioScalar.buffer;
        } else if (count) reply=new SharedArrayBuffer(count*4);
        const result=options.request({op:'openAL',command,context,object,param,option,bytes,reply});
        if (!result.status && reply) storeGuestBytes(BigInt(output),new Uint8Array(reply));
        return result.status;
      }
      // DirectSound and waveOut start each packet with two guest pointers.
      const width=op&0x100 ? 8 : 4;
      op&=~0x100;
      const id=Number(core.gather(va,0n,width)),ptr=core.gather(va,BigInt(width),width);
      const [size,rate,channels,bits,position,pan,volume]=
        Array.from({length:7},(_,i)=>Number(core.gather(va,BigInt(width*2+4*i),4)));
      if (!Number.isSafeInteger(id) || !options.audio || size>0x10000000) return 0;
      if (op===10) {
        const offset=Number(core.gather(va,BigInt(width*2+28),4));
        const length=Number(core.gather(va,BigInt(width*2+32),4));
        if (!length || length>size || offset>=size || position>=size) return 0;
        const bytes=new Uint8Array(length),first=Math.min(length,size-offset);
        copyGuestBytes(ptr+BigInt(offset),bytes.subarray(0,first));
        if (first<length) copyGuestBytes(ptr,bytes.subarray(first));
        options.audio({op,id,bytes,size,offset,rate,channels,bits,position,pan:pan|0,volume:volume|0});
        return 1;
      }
      let bytes;
      if (op===5 && size>65536) return 0;
      if(op===1 || op===4 || op===6 || (op===5 && size)) {
        bytes=new Uint8Array(size);
        copyGuestBytes(ptr,bytes);
      }
      options.audio({op,id,bytes,rate,channels,bits,position,pan:pan|0,volume:volume|0});return 1;
    },
    systemTime() {
      const utc=BigInt(Date.now())*10000n+116444736000000000n;
      if (utc>=0n) refreshClock(utc);
      return utc;
    },
    futexWake(ptr) { Atomics.notify(new Int32Array(core.memory.buffer,Number(ptr),1),0,1); },
    futexWait(ptr,ms) {
      const word = new Int32Array(core.memory.buffer,Number(ptr),1);
      const active=options.timing?.pause();
      options.execution.release();
      const waitStart=options.timing?.waits?.start();
      try { return Atomics.wait(word,0,0,ms) === 'timed-out' ? -1 : 0; }
      finally {
        options.timing?.waits?.end('futex',waitStart);
        options.execution.acquire();
        refreshClock();
        if (active) options.timing.resume();
      }
    },
    endThread() { throw threadStopped; },
    endProcess(status) { exitCode = status >>> 0; throw stopped; },
    beginMapping() { options.execution?.beginMapping(); },
    endMapping() {
      options.execution?.endMapping();
      // Unmap can destroy the last reference while holding the mapping
      // writer lock. Never wait on the file-system adapter under that lock.
      if (fileViewReleases.length && !options.execution?.mappingDepth)
        for (const message of fileViewReleases.splice(0)) options.request(message);
    },
    pollMapping() { options.execution?.checkpoint(); },
    yieldCpu() {
      if (options.execution) options.execution.checkpoint();
      refreshClock();
    },
    registerThread(state,tid,nativeStack,wineStack) {
      options.registerThread({memory,state,tid,nativeStack,wineStack,wineDataBase:core.wineDataBase.value,
        ...(main32 ? {wow64:shareModules32()} : {})});
    },
    publishSharedJit(slot,generation,pc,ptr,length) {
      const bytes = new Uint8Array(memory.buffer,Number(ptr),Number(length)).slice();
      options.jit.publish({slot,generation,pc,bytes});
    },
    requestSharedJit(slot,generation) { options.jit.request(slot,generation); },
    retireSharedJit(slot,generation) { options.jit.retire({slot,generation}); },
    retirePulmu(pc, traceOnly) { options.jit.pulmu.retire(core,pc,traceOnly); },
    pulmuClock() { return options.timing?.elapsed() ?? performance.now(); },
    profilePulmu(pc, next, retired, promoted) { return options.jit.pulmu.learn(pc, next, retired, promoted); },
    observePulmu(pc, next, retired, calls, misses, balance, ms, length) {
      return options.jit.pulmu.observe(pc, next, Number(retired), calls, misses, balance, ms, length);
    },
    processRequest,
    wow64Module,
    wow64ModulePath,
    nativeWaitMultiple(count,handles,all,alertable,timeout) {
      if (!options.request) return 0xc00000bb;
      const objects=Array.from(new Uint32Array(core.memory.buffer,Number(handles),count));
      return options.request({op:'nativeWaitMultiple',objects,all,alertable,timeout}).status;
    },
    nativeAlpcPort(operation,handle,flags,attrs,address,chars,maximum,out) {
      if (!options.request) return 0xc00000bb;
      let name='';
      for (let i=0;i<chars;i++) name+=String.fromCharCode(Number(core.gather(address,BigInt(i*2),2)));
      const {status,values}=options.request({op:'nativeAlpcPort',operation,handle:handle>>>0,
        flags:flags>>>0,attrs,name,maximum});
      const count=operation===2 ? 4 : 1;
      new Uint32Array(core.memory.buffer,Number(out),count).set(values.subarray(0,count));
      return status;
    },
    nativeAlpcExchange(operation,handle,flags,attrs,address,chars,context,maximum,deadline,bytes,length,capacity,out) {
      if (!options.request) return 0xc00000bb;
      let name='';
      for (let i=0;i<chars;i++) name+=String.fromCharCode(Number(core.gather(address,BigInt(i*2),2)));
      const input=length ? new Uint8Array(core.memory.buffer,Number(bytes),length).slice() : undefined;
      const output=capacity ? new SharedArrayBuffer(capacity) : undefined;
      const {status,values}=options.request({op:'nativeAlpcExchange',operation,handle:handle>>>0,flags:flags>>>0,
        attrs,name,context,maximum,deadline,input,output,capacity});
      const received=values[1];
      if (!status && output && received<=capacity) new Uint8Array(core.memory.buffer,Number(bytes),received)
        .set(new Uint8Array(output,0,received));
      const count=operation===2 ? 4 : 2;
      new Uint32Array(core.memory.buffer,Number(out),count).set(values.subarray(0,count));
      return status;
    },
    nativeSyncObject(kind,root,access,flags,initial,max,address,chars,out) {
      if (!options.request) return 0xc00000bb;
      if (kind===6) {
        // Query names from the server object, including through duplicate handles.
        const buffer=new SharedArrayBuffer(65534);
        const {status,values}=options.request({op:'querySyncName',handle:root>>>0,buffer});
        if (!status) {
          new Uint16Array(core.memory.buffer,Number(address),values[0]).set(new Uint16Array(buffer,0,values[0]));
          new Uint32Array(core.memory.buffer,Number(out),1)[0]=values[0];
        }
        return status;
      }
      let name='';
      for (let i=0;i<chars;i++) name+=String.fromCharCode(Number(core.gather(address,BigInt(i*2),2)));
      const reply=options.request({op:'nativeSyncObject',kind,root:root>>>0,access:access>>>0,flags,initial:initial>>>0,max:max>>>0,name});
      new Uint32Array(core.memory.buffer,Number(out),4).set(reply.values||[]);
      return reply.status;
    },
    nativeJob(operation,handle,argument,data,size,used) {
      if (!options.request) {
        // Standalone execution has a single process and no job objects.
        if (operation===1) return !handle && (argument>>>0)===0xffffffff ? 0x123 : 0xc0000008;
        return 0xc00000bb;
      }
      const length=Math.min(size>>>0,GUEST_JOB_CAPACITY);
      const buffer=new SharedArrayBuffer(length);
      if (operation===5 && length) copyGuestBytes(data,new Uint8Array(buffer));
      const reply=options.request({op:'nativeJob',operation,handle:handle>>>0,argument:argument>>>0,size:size>>>0,buffer});
      if (operation===4) {
        const bytes=reply.values[0]>>>0;
        if (used) core.scatter(used,0n,4,BigInt(bytes));
        if (!reply.status || reply.status===0x105) {
          if (bytes>length) return 0xc0000004;
          storeGuestBytes(data,new Uint8Array(buffer,0,bytes));
        }
      }
      return reply.status;
    },
    userApc(handle,routine,a,b,c,out) {
      if (!options.request) return out ? 0 : 0xc00000bb;
      if (!out) return options.request({op:'queueUserApc',handle:handle>>>0,routine,a,b,c}).status;
      const data=new SharedArrayBuffer(32);
      if (options.request({op:'takeUserApc',data}).status) return 0;
      new Uint8Array(core.memory.buffer,Number(out),32).set(new Uint8Array(data));
      return 1;
    },
    nativeIoCompletion(operation,handle,second,flags,key,value,info,timeout,entries,count,out) {
      if (!options.request) return 0xc00000bb;
      const records=count ? new SharedArrayBuffer(count*32) : undefined;
      const {status,values}=options.request({op:'nativeIoCompletion',operation,handle:handle>>>0,second:second>>>0,
        flags:flags>>>0,key,value,info,timeout,count,records});
      const received=values[0];
      if (records && !status && received<=count) {
        new Uint8Array(core.memory.buffer,Number(entries),received*32).set(new Uint8Array(records,0,received*32));
      }
      new DataView(core.memory.buffer).setUint32(Number(out),received,true);
      return status;
    },
    namedPipe(action,root,address,chars,access,flags,inbound,outbound,instances,timeout) {
      if (!options.request) return -50;
      const name=chars ? nativeRegistryText(address,chars) : '';
      if (name===undefined || name.includes('\0')) return -123;
      const q=action===2 ? {op:'pipeDuplicate',handle:root,access:access>>>0,
        same:!!(flags&2),close:!!(flags&1),inherit:(flags>>2)&1} :
        {op:'pipeOpen',root,name,access:access>>>0,create:action===1,inherit:flags&1,fileMode:flags>>>16,inbound:inbound>>>0,outbound:outbound>>>0,
          message:!!(flags&2),readMessage:!!(flags&4),nowait:!!(flags&8),share:flags>>4&3,exclusive:!!(flags&64),
          instances:instances>>>0,timeout:timeout>>>0};
      const {status,values}=options.request(q);
      return status ? -status : values[0];
    },
    fileOpen(va,format,access,share,mode,lastError) {
      if (!options.request) return -2;
      let path;
      if (format > 1) {
        // Native opens pass a counted UTF-16 NT pathname.
        const name = nativeRegistryText(va,format-2);
        if (name === undefined) return -123;
        const drivePath = /^\\(?:\?\?|DosDevices)\\([a-z]:\\[^/]*)$/i.exec(name);
        if (/^\\(?:Device\\Null|(?:\?\?|DosDevices)\\NUL)$/i.test(name)) path='NUL';
        else if (drivePath) path=drivePath[1];
        else return -3;
      } else {
        path=guestString(va,format);
        if (!format) path=new TextDecoder(options.encoding ?? 'shift_jis').decode(Uint8Array.from(path,c=>c.charCodeAt(0)));
      }
      if (/^\\\\[.?]\\pipe\\/i.test(path)) {
        if ((mode&255)!==3) return -87;
        const name='\\??'+path.slice(3);
        const reply=options.request({op:'pipeOpen',root:0,name,access:access>>>0,inherit:(mode>>11)&1,fileMode:mode>>>16});
        return reply.status ? -reply.status : reply.values[0];
      }
      // Resolve the DOS device before a filesystem provider sees the path.
      // Avoid treating a UNC share or a named pipe ending in NUL as a device.
      const nul=/^\\\\[.?]\\NUL$/i.test(path) ||
        (!/^[\\/]{2}/.test(path) && /^(?:[a-z]:)?(?:.*[\\/])?NUL:? *$/i.test(path));
      const reply=options.request({op:nul ? 'nullOpen' : 'fileOpen',path,access:access>>>0,share,mode:mode&255,
        fileMode:mode>>>16,directory:!!(mode&256),...(mode&512 ? {asynchronous:true} : {}),
        ...(mode&1024 ? {allowDirectory:true} : {}),
        ...(mode&2048 ? {inherit:true} : {}),
        cwd:/^[a-z]:[\\/]/i.test(path) ? undefined : currentDirectory()});
      new DataView(memory.buffer).setUint32(Number(lastError),reply.values[2] ?? 0,true);
      return reply.status ? -reply.status : reply.values[0];
    },
    fileInformation(handle,operation,out) {
      const data = new DataView(core.memory.buffer);
      if (operation===9) {
        if (!options.request || (handle&0xf0000003)!==0x50000003) return 0xc0000008;
        const buffer=new SharedArrayBuffer(40);
        const {status}=options.request({op:'pipeLocal',handle,buffer});
        if (status) return providerNtStatus(status);
        new Uint8Array(core.memory.buffer,Number(out),40).set(new Uint8Array(buffer));
        return 0;
      }
      if (operation===7 || operation===8) {
        if (!options.request) return 0xc0000008;
        const buffer=new SharedArrayBuffer(32767*2);
        const {status,values}=options.request({op:'fileFinalPath',handle,relative:true,buffer});
        if (status) return providerNtStatus(status);
        const length=values[0], path=new Uint16Array(buffer);
        // FileNameInformation omits the volume prefix. Named pipes already
        // provide a path relative to the named pipe device.
        const skip=path[1]===58 ? 2 : 0;
        if (!Number.isInteger(length) || length<=skip || length>path.length || path[skip]!==92)
          return 0xc000000d;
        // Match QueryDosDeviceW's volume numbering for ObjectNameInformation.
        let prefix='';
        if (operation===8) {
          const drive=(path[0]|32)-96;
          if (skip && (drive<1 || drive>26)) return 0xc000000d;
          prefix=skip ? '\\Device\\HarddiskVolume'+drive : '\\Device\\NamedPipe';
        }
        const n=length-skip+prefix.length;
        if (n>32766) return 0xc0000106;
        data.setUint32(Number(out),n*2,true);
        const chars=new Uint16Array(core.memory.buffer,Number(out)+4,n);
        for (let i=0;i<prefix.length;i++) chars[i]=prefix.charCodeAt(i);
        chars.set(path.subarray(skip,length),prefix.length);
        return 0;
      }
      if (operation===6 || operation===10) {
        if (!options.request) return 0xc0000008;
        const buffer=new SharedArrayBuffer(52);
        const {status,values}=options.request({op:'fileHandleStat',handle,buffer});
        if (status) return providerNtStatus(status);
        const info=new DataView(buffer), offset=Number(out);
        // FILE_BASIC_INFORMATION has four aligned times. The file provider
        // only supplies three, so report the write time for ChangeTime.
        for (let i=0;i<4;++i)
          data.setBigUint64(offset+i*8,info.getBigUint64(4+Math.min(i,2)*8,true),true);
        const attributes=info.getUint32(0,true);
        data.setUint32(offset+32,attributes,true);
        data.setUint32(offset+36,0,true);
        if (operation===10) {
          // Fixed prefix of FILE_ALL_INFORMATION. Size and index are pairs
          // of high/low DWORDs in BY_HANDLE_FILE_INFORMATION.
          const pair=p=>BigInt(info.getUint32(p,true))<<32n | BigInt(info.getUint32(p+4,true));
          const size=pair(32);
          data.setBigUint64(offset+40,size,true);
          data.setBigUint64(offset+48,size,true);
          data.setUint32(offset+56,info.getUint32(40,true),true);
          data.setUint32(offset+60,attributes&0x10 ? 0x100 : 0,true);
          data.setBigUint64(offset+64,pair(44),true);
          data.setUint32(offset+72,0,true); // No extended attributes.
          for (let i=0;i<4;i++) data.setUint32(offset+76+4*i,values[i],true);
          data.setUint32(offset+92,0,true); // Byte-aligned provider.
        }
        return 0;
      }
      if (operation===5) {
        const arg=i=>data.getBigUint64(Number(out)+8*i,true);
        const dest=arg(0), capacity=Number(arg(1)), type=Number(arg(2)), single=!!arg(3);
        const mask=arg(5) ? nativeRegistryText(arg(4),Number(arg(5))) : "";
        data.setBigUint64(Number(out),0n,true);
        if (!options.request) return 0xc0000008;
        if (mask===undefined) return 0xc0000033;
        const buffer=new SharedArrayBuffer(Math.min(capacity,65536));
        const {status,values}=options.request({op:'fileQueryDirectory',handle,type,single,mask,restart:!!arg(6),buffer});
        const used=values?.[0]>>>0;
        if (used>buffer.byteLength) return 0xc000000d;
        for (let i=0;i<used;) {
          const n=Math.min(used-i,PAGE-Number((dest+BigInt(i))%4096n));
          const ptr=core.guestSpan(dest,BigInt(i),BigInt(n),2);
          new Uint8Array(core.memory.buffer,Number(ptr),n).set(new Uint8Array(buffer,i,n));
          i+=n;
        }
        data.setBigUint64(Number(out),BigInt(used),true);
        if (status===234) return 0x80000005;
        if (status===2) return 0xc000000f;
        if (status===259) return 0x80000006; // STATUS_NO_MORE_FILES
        if (status===267) return 0xc0000103;
        return providerNtStatus(status);
      }
      if (!options.request) return 0xc0000008;
      const setting = operation === 1 || operation === 2;
      const length = setting ? data.getBigUint64(Number(out),true) : 0n;
      if (length > BigInt(Number.MAX_SAFE_INTEGER)) return 0xc0000904;
      const seek=operation===0 || operation===2;
      if (seek) {
        // The provider grants at most one of these per handle. A read
        // window also bounds the range of a local seek.
        let cursor=readWindow?.handle===handle ? readWindow.cursor : undefined;
        let pos=cursor ? Atomics.load(cursor,0) : -1n;
        if (pos<0n && seekPosition?.handle===handle) {
          cursor=seekPosition.cursor;
          pos=Atomics.load(cursor,0);
        }
        if (pos>=0n) {
          if (!setting) {
            data.setBigUint64(Number(out),pos,true);
            return 0;
          }
          if ((cursor.length===1 || (length>=cursor[1] && length<=cursor[2])) &&
              Atomics.compareExchange(cursor,0,pos,length)===pos) return 0;
        }
      }
      const op = ['fileGetPosition','fileSetEof','fileSetPosition','fileGetSize','fileGetSize'][operation];
      const request=setting ? {op,handle,length:Number(length)} :
        operation===4 ? {op,handle,withLinkCount:true} : {op,handle};
      if (seek) request.position=offerPosition(handle);
      const reply=options.request(request);
      if (!reply.status && !setting) {
        const [low, high] = reply.values;
        data.setBigUint64(Number(out),BigInt(low >>> 0) | (BigInt(high >>> 0) << 32n),true);
        if (operation===4) {
          // FILE_STANDARD_INFORMATION ends with NumberOfLinks, DeletePending and Directory.
          data.setUint32(Number(out)+8,reply.values[2] ?? 1,true);
          data.setUint32(Number(out)+12,reply.values[3] ? 0x100 : 0,true);
        }
      }
      return providerNtStatus(reply.status);
    },
    fileClose(handle) { return options.request?.({op:'fileClose',handle})?.status ?? 6; },
    fileWrite(handle,src,count,out,overlapped,word=8) {
      if (out) core.scatter(out,0n,4,0n);
      if(!options.request) return 6;
      let bytes;
      try {bytes=new Uint8Array(count>>>0);} catch {return 8;}
      copyGuestBytes(src,bytes);
      if (overlapped && (handle&0xf0000003)===0x50000003)
        return pipeIo(handle,overlapped,src,count>>>0,out,bytes,'fileWrite',undefined,word);
      if ((handle & 0xf0000003)===0x40000003) {
        const {status,values}=options.request({op:'consoleAccess',handle,write:true});
        if (status) return status;
        if (values[0]) {
          const result=options.request({op:'consoleIssue',handle,fn:5,write:true,input:bytes,output:new SharedArrayBuffer(0)});
          if (result.status || result.values[0]>>>31) return result.status||109;
          if (out) core.scatter(out,0n,4,BigInt(result.values[1]>>>0));
          return 0;
        }
        write(bytes);
        if (out) core.scatter(out,0n,4,BigInt(bytes.length));
        return 0;
      }
      const io=beginDiskIo(overlapped,word,true);
      if (io.error) return io.error;
      const reply=options.request({op:'fileWrite',handle,bytes,offset:io.fileOffset});
      return completeDiskIo(handle,overlapped,word,io,out,reply.status ? 0 : reply.values[0],reply.status,reply.values?.[3]&4);
    },
    nativeReadFile(handle,dest,count,iosb,position,event) {
      if (!options.request) return 0xc0000008;
      if (position>BigInt(Number.MAX_SAFE_INTEGER)) return 0xc000000d;
      const at=position===-2n ? undefined : Number(position);
      const reset=event ? options.request({op:RPC_EVENT_CHANGE,handle:event,timeout:0}) : undefined;
      if (reset?.status) return reset.status;
      const {error,offset}=readIntoGuest(handle,dest,count>>>0,at,true);
      // Parameter, handle and grant validation failures do not complete I/O.
      if (error===5 || error===6 || error===87 || error===50) {
        if (reset?.values[0]) options.request({op:RPC_EVENT_CHANGE,handle:event,timeout:1});
        return providerNtStatus(error);
      }
      const status=error ? providerNtStatus(error) : count && !offset ? 0xc0000011 : 0;
      core.scatter(iosb,8n,8,BigInt(offset));
      core.scatter(iosb,0n,4,BigInt(status));
      if (event) options.request({op:RPC_EVENT_CHANGE,handle:event,timeout:1});
      return status;
    },
    fileRead(handle,dest,count,out,overlapped,word=8) {
      if (out) core.scatter(out,0n,4,0n);
      if(!options.request) return 6;
      if (overlapped && (handle&0xf0000003)===0x50000003)
        return pipeIo(handle,overlapped,dest,count>>>0,out,undefined,'fileBeginRead',undefined,word);
      const io=beginDiskIo(overlapped,word,false);
      if (io.error) return io.error;
      const result=readIntoGuest(handle,dest,count>>>0,io.fileOffset);
      const error=result.error || (overlapped && count && !result.offset ? 38 : 0);
      return completeDiskIo(handle,overlapped,word,io,out,result.offset,error,result.notify);
    },
    fileMapping(handle,op,base,length,offset) {
      if (!options.request) return 0xc0000008;
      if (op===3) {
        fileViewReleases.push({op:'fileMapClose',handle});
        return 0;
      }
      const section=new Uint8Array(core.memory.buffer,Number(base),Number(length));
      if (!op) {
        const {status,values}=options.request({op:'fileMap',handle,length:section.length,section});
        return status ? providerNtStatus(status) : values[0];
      }
      const message={op:'fileMapWrite',handle,offset:Number(offset),bytes:section.slice()};
      if (op===1) return providerNtStatus(options.request(message).status);
      fileViewReleases.push(message);
      return 0;
    },
    knownDllImage(name,chars,insensitive,i386,dest,capacity) {
      const leaf=String.fromCharCode(...new Uint16Array(core.memory.buffer,Number(name),chars));
      const key=leaf.toLowerCase();
      const canonical=knownDllNames.get(key);
      if (!canonical || (!insensitive && leaf!==canonical)) return 0;
      const index=i386 ? -1 : builtinNames.indexOf(key);
      const data=index<0 ? options.libraries?.[(i386?'i386-':'')+key] :
        new Uint8Array(core.memory.buffer,Number(core.builtinImage(index)),core.builtinSize(index));
      if (!data?.byteLength) return 0;
      if (dest) {
        if (capacity!==data.byteLength) return 0;
        new Uint8Array(core.memory.buffer,Number(dest),capacity).set(data);
      }
      return data.byteLength;
    },
    captureImage(handle,length,executable,idOut,headersOut) {
      // Use the normal positioned section reads and their access checks.
      // Reuse a transfer buffer while the broker verifies each part.
      if (!options.cpuCompiler || !options.request || !options.execution) return 0;
      const total=length>>>0, chunk=Math.min(total,16*1024*1024);
      const buffer=transferBuffer(chunk);
      if (!buffer) return 0;
      let id=0;
      try {
        for (let offset=0;offset<total;offset+=chunk) {
          const size=Math.min(chunk,total-offset), part=new Uint8Array(buffer,0,size);
          const result=readChunks(handle,size,(bytes,pos)=>part.set(bytes,pos),offset,
            {section:part,executable:!!executable});
          if (result.error) return providerNtStatus(result.error);
          if (result.offset!==size) return 0xc0000011;
          const reply=options.request({op:'libraryCapture',id,total,offset,part});
          if (reply.status) return providerNtStatus(reply.status);
          id=reply.values[0];
        }
        // The header length is a hint for allocating the validation
        // buffer. The Wine loader bounds all fields against it again.
        const open=options.request({op:'libraryHeader',handle:id});
        if (open.status) return providerNtStatus(open.status);
        const view=new DataView(core.memory.buffer);
        view.setUint32(Number(headersOut),open.values[0],true);
        view.setUint32(Number(idOut),id,true);
        id=0;
        return 0;
      } finally {
        if (id) options.request({op:'libraryClose',handle:id});
      }
    },
    fileReadSection(handle,dest,length,executable) {
      if (!options.request) return 0xc0000008;
      const total=Number(length),target=Number(dest);
      for (let position=0;position<total;) {
        const size=Math.min(total-position,16*1024*1024);
        // NtCreateSection owns these contiguous frames until publication.
        // Ordinary ReadFile destinations need page validation after each wait.
        const section=new Uint8Array(core.memory.buffer,target+position,size);
        const result=readChunks(handle,size,(bytes,offset)=>section.set(bytes,offset),position,{section,executable:!!executable});
        if (result.error) return providerNtStatus(result.error);
        if (result.offset!==size) return 0xc0000011; // STATUS_END_OF_FILE
        position+=size;
      }
      return 0;
    },
    openNativeRegistryKey(root,address,chars,access,out,create) {
      let path=nativeRegistryText(address,chars);
      if (path===undefined) return 0xc000000d;
      if (!root) {
        // Expose application configuration only. The host's SAM, SECURITY,
        // service and state-separation policy are not a guest registry.
        const machineSoftware = /^\\Registry\\Machine\\(Software(?:\\.*)?)$/i.exec(path);
        if (!machineSoftware) return 0xc00000bb;
        root=0x80000002;
        path=machineSoftware[1];
      }
      if (!options.registryProvider || !options.request) return 0xc0000034;
      const result=options.request({op:'registryOpen',handle:root,path,access:access>>>0,
        ...(create ? {create:true} : {})});
      if (!result.status) {
        const view=new DataView(core.memory.buffer);
        view.setUint32(Number(out),result.values[0],true);
        if (create) view.setUint32(Number(out)+4,result.values[1],true);
      }
      return providerNtStatus(result.status);
    },
    readNativeRegistryValue(handle,address,chars,kind,buffer,capacity,required) {
      if (!options.registryProvider || !options.request) return 0xc0000008;
      const name=nativeRegistryText(address,chars);
      if (name===undefined) return 0xc000000d;
      // Wine's four supported KEY_VALUE_INFORMATION_CLASS layouts share the
      // same provider read. The basic/full layouts preserve the caller's name.
      const headerSize=kind===1 ? 20 : kind===4 ? 8 : 12;
      const named=kind===0 || kind===1;
      const dataOffset=headerSize+(named ? name.length*2 : 0);
      const dataCapacity=Math.max(0,capacity-dataOffset);
      const readData=kind!==0 && dataCapacity>0;
      const reply=options.request({op:'registryQuery',handle,name,capacity:readData ? 65536 : 0,
        buffer:readData ? (registryBuffer ??= new SharedArrayBuffer(65536)) : undefined});
      if (reply.status && reply.status!==234) return providerNtStatus(reply.status);
      const [type,size]=reply.values;
      if (!Number.isInteger(size) || size<0 || size>65536) return 0xc0000001;
      const expected=dataOffset+(kind===0 ? 0 : size);
      new DataView(core.memory.buffer).setUint32(Number(required),expected,true);
      const header=new DataView(new ArrayBuffer(dataOffset));
      if (kind===4) {
        header.setUint32(0,type,true);
        header.setUint32(4,size,true);
      } else {
        header.setUint32(4,type,true);
        header.setUint32(8,kind===0 ? name.length*2 : kind===1 ? dataOffset : size,true);
        if (kind===1) {
          header.setUint32(12,size,true);
          header.setUint32(16,name.length*2,true);
        }
      }
      if (named)
        for (let i=0;i<name.length;++i) header.setUint16(headerSize+2*i,name.charCodeAt(i),true);
      function write(bytes,offset) {
        for (let i=0;i<bytes.length;) {
          const dest=buffer+BigInt(offset+i);
          const count=Math.min(bytes.length-i,PAGE-Number(dest%4096n));
          const ptr=core.guestSpan(dest,0n,BigInt(count),2);
          new Uint8Array(core.memory.buffer,Number(ptr),count).set(bytes.subarray(i,i+count));
          i+=count;
        }
      }
      write(new Uint8Array(header.buffer,0,Math.min(capacity,dataOffset)),0);
      if (readData && !reply.status && size)
        write(new Uint8Array(registryBuffer,0,Math.min(size,dataCapacity)),dataOffset);
      return capacity<headerSize ? 0xc0000023 : capacity<expected ? 0x80000005 : 0;
    },
    writeNativeRegistryValue(handle,address,chars,type,buffer,size) {
      const name=nativeRegistryText(address,chars);
      if (name===undefined) return 0xc000000d;
      return providerNtStatus(writeRegistryValue(handle,name,type,buffer,size>>>0));
    },
    registryWrite(handle,name,reserved,type,buffer,size) {
      if (reserved) return 87;
      return writeRegistryValue(registryProviderKey(handle),name?guestString(name,true):'',type,buffer,size>>>0);
    },
    closeNativeRegistryKey(handle) {
      return options.registryProvider && options.request ?
        providerNtStatus(options.request({op:'registryClose',handle}).status) : 0xc0000008;
    },
    registryOpen(handle,path,flags,access,out,create,disposition) {
      if(!options.registryProvider || !options.request) return 6;
      if(flags || !out) return 87;
      const reply=options.request({op:'registryOpen',handle:registryProviderKey(handle),path:path?guestString(path,true):'',access:access>>>0,
        ...(create ? {create:true} : {})});
      if(!reply.status) {
        core.scatter(out,0n,8,BigInt(reply.values[0]));
        if (create && disposition) core.scatter(disposition,0n,4,BigInt(reply.values[1]));
      }
      return reply.status;
    },
    registryClose(handle) {
      return options.registryProvider && options.request ? options.request({op:'registryClose',handle:registryProviderKey(handle)}).status : 6;
    },
    registryExtended(kind,handle,index,infoClass,out,size,returned) {
      if (kind===3 && (index>>>0)===0xffffffff) return 0x8000001a;
      if (!options.registryProvider || !options.request) return 0xc0000008;
      handle>>>=0;
      if (kind===2) return providerNtStatus(options.request({op:'registryDelete',handle}).status);
      if (kind===4) {
        const name=nativeRegistryText(out,size>>>0);
        if (name===undefined) return 0xc000000d;
        return providerNtStatus(options.request({op:'registryDeleteValue',handle,name}).status);
      }
      const enumKey=kind===3;
      if (enumKey ? ![0,1,2].includes(infoClass) : infoClass!==(kind===0 ? 1 : 2))
        return enumKey ? 0xc000000d : 0xc0000003;
      size>>>=0;
      const buffer=registryExtendedBuffer ??= new SharedArrayBuffer(98352);
      const reply=options.request(kind===0 ? {op:'registryEnumValue',handle,index:index>>>0,buffer}
        : enumKey ? {op:'registryEnumKey',handle,index:index>>>0,infoClass,buffer}
        : {op:'registryQueryInfo',handle,buffer});
      if (reply.status) return providerNtStatus(reply.status);
      const [length]=reply.values;
      const header=kind===0 ? 20 : enumKey ? [16,24,44][infoClass] : 44;
      if (!Number.isInteger(length) || length<header || length>buffer.byteLength) return 0xc0000001;
      if (returned) core.scatter(returned,0n,4,BigInt(length));
      if (size<header && !enumKey) return 0xc0000023;
      if (enumKey && infoClass && size<length) {
        const data=new DataView(buffer);
        const offset=data.getUint32(12,true);
        const available=Math.max(0,Math.min(size,length)-offset);
        data.setUint32(12,available ? offset : 0xffffffff,true);
        data.setUint32(16,available,true);
      }
      const copy=Math.min(size,length);
      const bytes=new Uint8Array(buffer,0,copy);
      for (let i=0;i<copy;) {
        const count=Math.min(copy-i,PAGE-Number((out+BigInt(i))%4096n));
        const ptr=core.guestSpan(out,BigInt(i),BigInt(count),2);
        new Uint8Array(core.memory.buffer,Number(ptr),count).set(bytes.subarray(i,i+count));
        i+=count;
      }
      return size<header ? 0xc0000023 : size<length ? 0x80000005 : 0;
    },
    registryQuery(handle,name,path,type,buffer,length) {
      if(!options.registryProvider || !options.request) return 6;
      if(buffer && !length) return 87;
      if(path && !options.registryQueryPath) return 50;
      const capacity=buffer ? Number(core.gather(length,0n,4)) : 0;
      const reply=options.request({op:'registryQuery',handle:registryProviderKey(handle),name:name?guestString(name,true):'',capacity,
        ...(path ? {path:guestString(path,true)} : {}),
        buffer:buffer ? (registryBuffer ??= new SharedArrayBuffer(65536)) : undefined});
      if(!reply.status || reply.status===234) {
        const [kind,size]=reply.values;
        if(type) core.scatter(type,0n,4,BigInt(kind));
        if(length) core.scatter(length,0n,4,BigInt(size));
        if(buffer && !reply.status) {
          const bytes=new Uint8Array(registryBuffer,0,size);
          for(let i=0;i<size;) {
            const n=Math.min(size-i,PAGE-Number((buffer+BigInt(i))%4096n));
            const ptr=core.guestSpan(buffer,BigInt(i),BigInt(n),2);
            new Uint8Array(core.memory.buffer,Number(ptr),n).set(bytes.subarray(i,i+n));
            i+=n;
          }
        }
      }
      return reply.status;
    },
    pinImage(handle,acquire) {
      const op=acquire ? 'libraryPin' : 'libraryClose';
      check(!options.request({op,handle:handle>>>0},true).status,'Lost PE image snapshot');
    },
    fillImage(handle,offset,dest,size) {
      const target=new Uint8Array(core.memory.buffer,Number(dest),size);
      const result=options.request({op:'libraryPage',handle:handle>>>0,offset:offset>>>0,count:size,target},true);
      check(!result.status && result.values[0]===size,'Incomplete PE page transfer');
    },
    readImage(offset, dest, size) {
      const {bytes,source}=imageFile;
      const target=new Uint8Array(core.memory.buffer,Number(dest),size);
      offset>>>=0;
      if (!source || offset+target.length<=bytes.length) {
        target.set(bytes.subarray(offset,offset+target.length));
        return;
      }
      // The server already owns the image. This operation never opens a file
      // or waits for another guest. Keep the exclusive lease until it replies.
      const result=options.request({op:'libraryRead',handle:source.handle,offset,count:target.length,target},true);
      check(!result.status && result.values[0]===target.length,'Incomplete PE section transfer');
    },
    forgetMappedImage(base) {
      if (options.jit) core.unbindBuiltinLeaves(base);
      options.jit?.pulmu?.forget(base);
      bundledImages.delete(base);
      const index=images.findIndex(image=>image.base===base);
      if (index>=0) images.splice(index,1);
    },
    knownSystemImport(dll, symbol, target) {
      if (target && !bundledImages.has(target)) return false;
      // Wine has already selected a host (including importer-specific API
      // set redirects). Only accept a real bundled host and a callable
      // export in its catalog, keeping unknown contracts and data strict.
      let name=guestString(dll,false).toLowerCase();
      if (target && /^(?:api|ext)-[^\\/:]+-\d+(?:\.dll)?$/.test(name))
        name=images.find(image=>image.base===target)?.name.toLowerCase() ?? name;
      const functions=options.getAMD64Imports?.().get(name);
      return functions?.has(symbol<65536n ? Number(symbol) : guestString(symbol,false)) ?? false;
    },
    mapLibrary(ptr, optional, importer, altered) {
      const requested=guestString(ptr,true);
      // The loader has already collapsed extended DOS paths. Use an ordinary
      // drive path for broker lookups and retain the first spelling in the PEB.
      const displayPath=/^\\\\\?\\[a-z]:\\/i.test(requested) ? requested : undefined;
      const name=(displayPath ? requested.slice(4) : requested).toLowerCase();
      // Frameworks use LOAD_LIBRARY_SEARCH_SYSTEM32 for their own
      // dependencies. Give the runtime providers a single guest identity for
      // both basename and System32 lookups, including transitive imports.
      const system='c:\\windows\\system32\\';
      const providers=packaged || options.systemDllPaths;
      const key=providers && name.startsWith(system) ? name.slice(system.length) : name;
      const index=builtinNames.indexOf(key);
      const preferred=!options.filesystemFirst?.includes(key);
      const systemPath=providers ? system+key : name;
      const embedded = () => mapBuiltin(index,systemPath,displayPath);
      if (index >= 0 && preferred) return embedded();
      // The browser broker looks in its in-memory DLL bundle before any host I/O.
      const library = readLibrary(name,importer ? guestString(importer,true) : undefined,false,optional===2 ? 0x1000 : optional&0x1f00,
        altered ? guestString(altered,true) : undefined,false,true);
      if (library) try {
        if (core.systemImagesOnly() && !library.bundled && library.bytes!==options.libraries?.[key]) return 0n;
        const image=load(library.bytes,library.path,true,false,library.verifiedFixture,0n,
          displayPath ?? (library.bundled ? bundledPath(library.path) : library.path),false,library.bundled,library.source);
        if (library.bundled || library.bytes===options.libraries?.[key] || library.path===key) bundledImages.add(image.va);
        if (library.warpVersion) core.enableGuestWarpKmt(library.warpVersion);
        return image.handle;
      } finally { library.source?.close(); }
      if (index >= 0) return embedded();
      const builtin = Object.hasOwn(options.libraries ?? {},key) ? options.libraries[key] : undefined;
      if (builtin) {
        const image=load(builtin,systemPath,true,false,0,0n,displayPath ?? bundledPath(systemPath),false,true);
        bundledImages.add(image.va);
        return image.handle;
      }
      // SEARCH_STARTUP follows eager imports through the desktop EXE's DLLs. Only
      // known system DLLs can be absent, with symbols checked individually.
      if (optional===4 ? options.getAMD64Imports?.().has(key) : optional) return 0n;
      throw Error('Missing dependency '+name);
    },
    registerClass(name,proc,ansi) {
      if (!options.surface || name<65536n) return 0;
      const text=guestString(name,true);
      const lower=text.toLowerCase();
      const expected=!ansi && (options.testUpDownFixture && lower==='msctls_updown32' ? 1 :
        options.testEditTextInput && lower==='edit' ? 2 :
        options.testModelessDialogFixture && lower==='executemodelessdialogfixture' ? 4 : 0);
      let attestedFixture=0;
      if (expected) {
        const peer=images.find(image=>(image.verifiedFixture&expected) && proc>=image.base && proc<image.end);
        if (peer) {
          try { core.guestSpan(peer.base,proc-peer.base,1n,4); attestedFixture=expected; }
          catch {}
        }
      }
      if (expected===4 && attestedFixture!==4) return 0;
      return options.surface.registerClass(text,proc,!!ansi,attestedFixture);
    },
    surfaceOpen(title,width,height,cls,menu,pointerSize,style,exStyle,owner,x,y,error) {
      // WS_CHILD uses the hMenu slot for a control ID on both ABIs.
      // It is not a pointer to the guest's menu list, even for id zero.
      const child=(style&0xc0000000)===0x40000000 && (owner>>>0)!==0xfffffffd;
      if (!options.surface || width<0 || height<0 || width>0xffff || height>0xffff) return 0;
      const opened=options.surface.open(title ? guestString(title,true) : '',width,height,cls<65536n ? Number(cls) : guestString(cls,true),
        child ? null : readMenu(menu,pointerSize),style>>>0,exStyle>>>0,owner>>>0,x,y,
        child ? BigInt.asUintN(pointerSize*8,menu) : null);
      if (!opened?.error) return opened;
      new DataView(core.memory.buffer).setUint32(Number(error),opened.error,true);
      return 0;
    },
    windowUserData(hwnd,action,candidate,out) {
      if (!options.request) return 0xc00000bb;
      const {status,values}=options.request({op:'windowUserData',hwnd:hwnd>>>0,action,
        candidate:BigInt.asUintN(64,candidate)});
      if (!status) {
        const data=new DataView(core.memory.buffer,Number(out),8);
        data.setUint32(0,values[0],true);
        data.setUint32(4,values[1],true);
      }
      return status;
    },
    guiRequest(hwnd,op,arg,reply) {
      if (op===GUI_DATA_PROTECTION) {
        if (!options.request || !reply) return 50;
        const length=Number(core.gather(reply,0n,4)),extra=Number(core.gather(reply,4n,4));
        const memory=!!(arg&2),decrypt=!!(arg&1);
        const size=memory ? length : length+(decrypt ? -DATA_PROTECTION_OVERHEAD : DATA_PROTECTION_OVERHEAD);
        if (length>DATA_PROTECTION_LIMIT || extra>DATA_PROTECTION_LIMIT || size<0 || size>DATA_PROTECTION_LIMIT)
          return 87;
        const input=new Uint8Array(length),entropy=new Uint8Array(extra),output=new SharedArrayBuffer(size);
        try {
          if (length) copyGuestBytes(core.gather(reply,8n,8),input);
          if (extra) copyGuestBytes(core.gather(reply,16n,8),entropy);
          const {status}=options.request({op:'dataProtection',decrypt,memory,audit:!!hwnd,input,entropy,output});
          if (!status) storeGuestBytes(core.gather(reply,24n,8),new Uint8Array(output));
          return status;
        } finally {
          input.fill(0);
          entropy.fill(0);
          new Uint8Array(output).fill(0);
        }
      }
      if (op===GUI_DISPLAY_OBJECT) {
        if (!options.request || !reply) return 50;
        const creating=arg===DISPLAY_CREATE_STATION || arg===DISPLAY_CREATE_DESKTOP;
        const access=Number(core.gather(reply,0n,4)),attrs=Number(core.gather(reply,4n,4));
        const length=Number(core.gather(reply,8n,4)),data=core.gather(reply,16n,8);
        if (length>DISPLAY_SECURITY_LIMIT) return 87;
        const name=creating ? guestString(core.gather(reply,24n,8),true,GUEST_USER_ATOM_NAME_MAX+1) : '';
        const buffer=new SharedArrayBuffer(length);
        if ((creating || arg===DISPLAY_SET_SECURITY) && length) copyGuestBytes(data,new Uint8Array(buffer));
        let token;
        if (creating) {
          const address=core.effectiveToken();
          if (!address) return 5;
          token=new Uint8Array(core.memory.buffer,Number(address),core.tokenDataSize()).slice();
        }
        const response=options.request({op:'displayObject',action:arg,handle:hwnd>>>0,access,attrs,name,buffer,token});
        if (response.status) return response.status;
        const result=response.values[0]>>>0;
        core.scatter(reply,12n,4,BigInt(result));
        if (!creating && result) {
          if (result>length) return 122;
          storeGuestBytes(data,new Uint8Array(buffer,0,result));
        }
        return 0;
      }
      if (op===GUI_REGISTER_RAW_INPUT) {
        if (!options.request || !reply) return 50;
        const word=i=>Number(core.gather(reply,BigInt(4*i),4))>>>0;
        return options.request({op:'registerRawInput',mouse:word(0),mouseFlags:word(1),
          keyboard:word(2),keyboardFlags:word(3)}).status;
      }
      if (op===GUI_GUEST_NETWORK) return guestNetwork(arg,reply);
      if (op===GUI_GAMEPAD) {
        const words=options.gamepadState;
        if (!words || !reply || (arg>>>0)>=4) return 0;
        if (!gamepadSnapshot) {
          if (options.request({op:'startGamepads'}).status) return 0;
          gamepadSnapshot=new Int32Array(4);
        }
        const base=arg*5;
        for (;;) {
          const sequence=Atomics.load(words,base);
          if (sequence&1) continue;
          for (let i=0;i<4;i++) gamepadSnapshot[i]=Atomics.load(words,base+1+i);
          if (sequence===Atomics.load(words,base)) break;
        }
        if (!gamepadSnapshot[0]) return 0;
        storeGuestBytes(reply,new Uint8Array(gamepadSnapshot.buffer));
        return 1;
      }
      if (op===GUI_GDIPLUS_TEXT) {
        if (arg!==0 && arg!==1 && arg!==2) return 0;
        if (typeof graphicsTextPacket==='undefined') importScripts('gdiplus-text.js');
        const packet=new Uint8Array(120);
        copyGuestBytes(reply,packet);
        if (!graphicsTextPacket(packet,readGuestWideText,storeGuestBytes,arg)) return 0;
        if (arg!==1) storeGuestBytes(reply+80n,packet.subarray(80));
        return 1;
      }
      if (op===GUI_POWER_REQUEST) {
        if (!options.request) return 0xc00000bb;
        if (arg)
          return options.request({op:'powerRequest',action:arg,handle:hwnd>>>0,
            type:Number(core.gather(reply,0n,4))}).status;
        const reason=core.gather(reply,0n,8);
        const substitutions=core.gather(reply,8n,8);
        const resource=Number(core.gather(reply,16n,4));
        const count=Number(core.gather(reply,20n,4));
        const flags=Number(core.gather(reply,24n,4));
        const invalid=0xc000000d;
        if (!reason || count>=32767 || (flags!==1 && flags!==2) || (flags===1 && count)) return invalid;
        let text;
        try {
          text=guestString(reason,true,32767)+'\0';
          for (let i=0;i<count;++i) {
            const pointer=core.gather(substitutions,BigInt(i*8),8);
            if (!pointer || text.length>=32767) return invalid;
            text+=guestString(pointer,true,32767-text.length)+'\0';
          }
        } catch { return invalid; }
        const answer=options.request({op:'powerRequest',action:0,flags,resource,count,text});
        if (!answer.status) core.scatter(reply,32n,8,BigInt(answer.values[0]));
        return answer.status;
      }
      if (op===GUI_REGISTRY_NOTIFY) {
        if (!options.registryProvider || !options.request) return 6;
        const handle=Number(core.gather(reply,0n,8)&0xffffffffn);
        const event=core.gather(reply,8n,8);
        const filter=Number(core.gather(reply,16n,4));
        const subtree=!!core.gather(reply,20n,4);
        const asynchronous=!!core.gather(reply,24n,4);
        if (event>0xffffffffn) return 6;
        return options.request({op:'registryNotify',handle:registryProviderKey(handle),
          event:Number(event),filter,subtree,asynchronous}).status;
      }
      if (op===GUI_DEBUG_STRING) {
        if (arg===DEBUG_STRING_CODEPATH) {
          const fields=[hwnd>>>0,Number(reply&0xffffffffn),Number(reply>>32n&0xffffffffn)]
            .map(value=>value.toString(16).padStart(8,'0'));
          console.debug("[Win32 debug]","RtlLogUnexpectedCodepath "+fields.join(" "));
          return 0;
        }
        if (reply) {
          // A valid debug message may exceed the path/string limit. Cap
          // console output without stopping the guest or scanning past it.
          const text=guestString(reply,!arg,32768,true);
          const output=arg ? new TextDecoder(options.encoding ?? 'shift_jis')
            .decode(Uint8Array.from(text,c=>c.charCodeAt(0))) : text;
          console.debug("[Win32 debug]",output);
        }
        return 0;
      }
      if (op===GUI_WAIT_PAIR) {
        if (!options.request) return 0xc00000bb;
        if (!arg && !reply) return 0;
        if (!reply) return 0xc000000d;
        return options.request(waitPair(arg,reply)).status;
      }
      if (op===GUI_VIDEO_CODEC) {
        // See wine/video-codec.h. An operation can block on the host device.
        // Never borrow guest memory across that wait or trust a second read
        // of the original descriptor after the mapping lease was released.
        if (!options.runtimeD3D11 || !options.request || hwnd || !reply ||
            (arg>>>0)>10 || !core.guestCanRead(reply,64n)) return 0;
        const word=off=>Number(core.gather(reply,BigInt(off),4));
        const q={op:'videoCodec',command:arg,handle:word(0),codec:word(4),width:word(8),height:word(12),
          profile:word(16),level:word(20),bitrate:word(24),rate:word(28),scale:word(32),flags:word(36),
          timestamp:Number(BigInt.asIntN(64,core.gather(reply,48n,8)))};
        const length=word(40),address=core.gather(reply,56n,8);
        if (!Number.isSafeInteger(q.timestamp)) return 0;
        if (arg===9) {
          q.resource=word(44);
          if (!q.resource || q.flags>1) return 0;
        } else if (arg===3 || arg===5 || arg===10) {
          if (arg===10) {
            q.resource=word(44);
            if (!q.resource || q.flags>1 || !q.width || !q.height || q.width>16384 || q.height>16384 ||
                (q.width|q.height)&1 || length!==64+(q.handle ? 0 : q.width*q.height*3/2)) return 0;
          }
          if (!length || !address || !core.guestCanRead(address,BigInt(length)) ||
              (arg===3 && !core.guestCanWrite(reply+36n,4n))) return 0;
          try { q.bytes=new Uint8Array(length); copyGuestBytes(address,q.bytes); }
          catch { return 0; }
        } else if (arg===4 || arg===6) {
          if (!length || !address || !core.guestCanWrite(address,BigInt(length))) return 0;
          try { q.buffer=new SharedArrayBuffer(length); } catch { return 0; }
        }
        const result=options.request(q);
        if (!result.status) return 0;
        if (arg===3) {
          if (!core.guestCanWrite(reply+36n,4n)) return 0;
          storeGuestBytes(reply+36n,new Uint8Array(Uint32Array.of(result.values[0]).buffer));
        } else if (q.buffer) {
          if (!core.guestCanWrite(address,BigInt(length))) return 0;
          storeGuestBytes(address,new Uint8Array(q.buffer));
        }
        return result.status;
      }
      if (op===GUI_WAIT_INPUT_IDLE) {
        if (!options.request) return 0xc00000bb;
        return options.request({op:'waitInputIdle',handle:hwnd>>>0,timeout:arg>>>0}).status;
      }
      if (op===GUI_WAIT_MESSAGE_OBJECTS) {
        if (!options.request) return 0xc00000bb;
        if (!reply || arg>=64) return 0xc000000d;
        const word=i=>Number(core.gather(reply,BigInt(i*4),4))>>>0;
        const handles=Array.from({length:arg},(_,i)=>word(i+3));
        return options.request({op:'waitMessageObjects',handles,timeout:word(0),mask:word(1),flags:word(2)}).status;
      }
      if (op===GUI_GET_WINDOW_REGION) {
        if (!options.request || !reply) return 50;
        const buffer=new SharedArrayBuffer(GUEST_WINDOW_REGION_LIMIT*16);
        const {status,values}=options.request({op:'getWindowRegion',hwnd:hwnd>>>0,buffer});
        if (!status) {
          core.scatter(reply,0n,4,BigInt(values[0]));
          if (values[0]) storeGuestBytes(reply+4n,new Uint8Array(buffer,0,16*values[0]));
        }
        return status;
      }
      if (op===GUI_SET_WINDOW_REGION) {
        if (!options.request || !reply) return 50;
        const count=Number(core.gather(reply,0n,4));
        if (count>GUEST_WINDOW_REGION_LIMIT) return 87;
        const rects=Array.from({length:count*4},(_,i)=>Number(core.gather(reply,BigInt((i+1)*4),4))|0);
        return options.request({op:'setWindowRegion',hwnd:hwnd>>>0,redraw:!!arg,rects}).status;
      }
      if (op===GUI_WINDOW_GESTURE) {
        if (!options.request || (arg!==GESTURE_CLOSE && !reply)) return 50;
        const flags=arg===GESTURE_CONFIGURE ? Number(core.gather(reply,0n,4)) : 0;
        const buffer=arg===GESTURE_READ ? new SharedArrayBuffer(24) : undefined;
        const result=options.request({op:'windowGesture',handle:hwnd>>>0,action:arg,flags,buffer});
        if (!result.status && arg===GESTURE_READ)
          new Uint32Array(buffer).forEach((word,i)=>core.scatter(reply,BigInt(i*4),4,BigInt(word)));
        return result.status;
      }
      if (op===GUI_PROCESS_HANDLE_COUNT || op===GUI_PROCESS_HANDLE_TABLE) {
        const handle=arg>>>0;
        const table=op===GUI_PROCESS_HANDLE_TABLE;
        const size=table ? Number(core.gather(reply,8n,4)) : 0;
        const buffer=table ? new SharedArrayBuffer(Math.min(size,0x4000000)&~3) : undefined;
        const {status,values}=options.request ? options.request({op:RPC_PROCESS_HANDLE_COUNT,handle,buffer}) :
          handle===0xffffffff ? {status:0,values:[0]} : {status:0xc0000008};
        if (!status && table) {
          storeGuestBytes(core.gather(reply,0n,8),new Uint8Array(buffer,0,4*values[0]));
          core.scatter(reply,8n,4,BigInt(4*values[0]));
        } else if (!status) core.scatter(reply,0n,4,BigInt(values[0]));
        else if (table && (status>>>0)===0xc0000004) core.scatter(reply,8n,4,BigInt(4*values[0]));
        return status;
      }
      if (op===GUI_PROCESS_DEBUG_PORT) {
        if (!reply || !options.request) return 0xc00000bb;
        const {status,values}=options.request({op:RPC_PROCESS_DEBUG_PORT,handle:arg>>>0});
        if (!status) core.scatter(reply,0n,4,BigInt(values[0]));
        return status;
      }
      if (op===GUI_OPEN_PROCESS || op===GUI_PROCESS_QUERY_ID) {
        if (!reply) return 0xc00000bb;
        const opening=op===GUI_OPEN_PROCESS;
        const request={op:opening ? (Number(core.gather(reply,4n,4)) ?
          RPC_OPEN_INHERITABLE_PROCESS : RPC_OPEN_PROCESS) : RPC_PROCESS_QUERY_ID,handle:arg>>>0,
          timeout:opening ? Number(core.gather(reply,0n,4)) : 0};
        // An isolated launch has no server-side parent or process handles.
        const {status,values}=options.request ? options.request(request) :
          !opening && request.handle===0xffffffff ? {status:0,values:[options.pid??32,0,8,259]} :
          {status:opening ? 0xc00000bb : 0xc0000008};
        if (!status) {
          if (opening) core.scatter(reply,8n,4,BigInt(values[0]));
          else for (let i=0;i<4;i++) core.scatter(reply,BigInt(4*i),4,BigInt(values[i]));
        }
        return status;
      }
      if (op===GUI_DLL_DIRECTORY) {
        if (!options.request) return 50;
        const path=arg ? undefined : guestString(core.gather(reply,0n,8),true);
        const result=options.request({op:'dllDirectory',cookie:arg>>>0,path});
        if (!arg && !result.status) core.scatter(reply,0n,8,BigInt(result.values[0]));
        return result.status;
      }
      if (op===GUI_SET_DEFAULT_DLL_DIRECTORIES)
        return options.request?.({op:'setDefaultDllDirectories',flags:arg>>>0}).status ?? 50;
      if (op===GUI_SET_DLL_DIRECTORY) {
        if (!arg) return options.request?.({op:'setDllDirectory',path:reply ? guestString(reply,true) : null}).status ?? 50;
        // Queries encode capacity plus one, reserving zero for the setter.
        if (arg<1 || arg>32768 || !options.request) return 0;
        const output=new Uint16Array(new SharedArrayBuffer((arg-1)*2));
        const result=options.request({op:'getDllDirectory',output});
        if (result.status) return 0;
        const need=result.values[0];
        if (reply && output.length) {
          const count=need<=output.length ? need : 1;
          for (let i=0;i<count;i++) core.scatter(reply,BigInt(i*2),2,BigInt(output[i]));
        }
        return need;
      }
      if (op===GUI_WOW64_FS_REDIRECTION) {
        const result=options.request?.({op:'wow64FsRedirection',disabled:!!arg});
        return result?.status===0 ? result.values[0] : -1;
      }
      if (op===GUI_QUERY_PROCESS_MACHINE) {
        const handle=hwnd>>>0;
        const {status,values}=options.request ? options.request({op:RPC_QUERY_PROCESS_MACHINE,handle,timeout:0}) :
          handle===0xffffffff ? {status:0,values:[isI386(file) ? 0x014c : 0,0x8664]} : {status:0xc0000008};
        if (!status) {
          core.scatter(reply,0n,2,BigInt(values[0]));
          core.scatter(reply,2n,2,BigInt(values[1]));
        }
        return status;
      }
      if (op===GUI_PROCESS_SNAPSHOT) {
        if (!options.request) return 0xc00000bb;
        // Only the returned size is trusted for larger allocations, never
        // the application's capacity. The server produces a single snapshot.
        const capacity=arg>>>0;
        let bytes=Math.min(capacity,65536);
        for (;;) {
          const buffer=new SharedArrayBuffer(bytes);
          const {status,values}=options.request({op:'processSnapshot',extended:hwnd,base:reply,buffer});
          const needed=values[0];
          if (status===0xc0000004 && needed>bytes) {
            if (needed>capacity) return needed;
            bytes=needed;
            continue;
          }
          if (status) return status;
          if (needed>bytes) return 0xc0000004;
          try {
            for (let i=0;i<needed;) {
              const n=Math.min(needed-i,PAGE-Number((reply+BigInt(i))%BigInt(PAGE)));
              const ptr=core.guestSpan(reply,BigInt(i),BigInt(n),2);
              new Uint8Array(core.memory.buffer,Number(ptr),n).set(new Uint8Array(buffer,i,n));
              i+=n;
            }
          } catch { return 0xc0000005; }
          return needed;
        }
      }
      if (op===GUI_PROCESS_IMAGE_NAME) {
        if (!options.request || !reply || !arg) return 0xc000000d;
        const size=Math.min(arg-1,32767)*2;
        const buffer=processImageNameBuffer ??= new SharedArrayBuffer(65534);
        const {status,values}=options.request({op:'processImageName',handle:hwnd>>>0,size,buffer});
        if (status) return status;
        const [length]=values, copied=Math.min(length,size);
        const source=new Uint8Array(buffer,0,copied);
        for (let offset=0;offset<copied;) {
          const count=Math.min(copied-offset,PAGE-Number((reply+BigInt(offset))%BigInt(PAGE)));
          const ptr=core.guestSpan(reply,BigInt(offset),BigInt(count),2);
          new Uint8Array(core.memory.buffer,Number(ptr),count).set(source.subarray(offset,offset+count));
          offset+=count;
        }
        core.scatter(reply,BigInt(copied),2,0n);
        return Math.min(length/2,arg);
      }
      if (op===GUI_VALIDATE_THREAD_POLICY_QUERY)
        return options.request?.({op:RPC_THREAD_QUERY_ID,handle:hwnd>>>0,timeout:0}).status ?? 0xc00000bb;
      if (op===GUI_THREAD_DESCRIPTION) {
        if (!options.request) return 0xc00000bb;
        const set=(arg>>>31)!==0, size=arg&0xffff;
        const buffer=threadDescriptionBuffer ??= new SharedArrayBuffer(65534);
        if (set) {
          const target=new Uint8Array(buffer,0,size);
          for (let offset=0;offset<size;) {
            const count=Math.min(size-offset,PAGE-Number((reply+BigInt(offset))%BigInt(PAGE)));
            const ptr=core.guestSpan(reply,BigInt(offset),BigInt(count),1);
            target.set(new Uint8Array(core.memory.buffer,Number(ptr),count),offset);
            offset+=count;
          }
        }
        const {status,values}=options.request({op:'threadDescription',handle:hwnd>>>0,set,size,buffer});
        if (status || set) return status;
        const [length]=values;
        if (length<=size) {
          const source=new Uint8Array(buffer,0,length);
          for (let offset=0;offset<length;) {
            const count=Math.min(length-offset,PAGE-Number((reply+BigInt(offset))%BigInt(PAGE)));
            const ptr=core.guestSpan(reply,BigInt(offset),BigInt(count),2);
            new Uint8Array(core.memory.buffer,Number(ptr),count).set(source.subarray(offset,offset+count));
            offset+=count;
          }
        }
        return length;
      }
      if (op===GUI_THREAD_TIMES) {
        if (!options.request || !reply) return 0xc00000bb;
        const buffer=threadTimesBuffer ??= new SharedArrayBuffer(32);
        const {status}=options.request({op:'threadTimes',handle:hwnd>>>0,mode:arg,buffer});
        if (!status) {
          const times=new BigUint64Array(buffer);
          if (arg===2 || arg===3) core.scatter(reply,0n,8,times[0]);
          else times.forEach((time,i)=>core.scatter(reply,BigInt(i*8),8,time));
        }
        return status;
      }
      if (op===GUI_EXECUTION_STATE) {
        if (!options.request || !reply) return 0xc00000bb;
        const {status,values}=options.request({op:RPC_EXECUTION_STATE,timeout:arg>>>0});
        if (!status) core.scatter(reply,0n,4,BigInt(values[0]>>>0));
        return status;
      }
      if (op===GUI_PROCESS_PRIORITY_CLASS || op===GUI_PROCESS_POWER) {
        if (!options.request || (!arg && !reply)) return 0xc00000bb;
        const {status,values}=options.request({op:op===GUI_PROCESS_POWER ? RPC_PROCESS_POWER : RPC_PROCESS_PRIORITY_CLASS,
          handle:hwnd>>>0,timeout:arg>>>0});
        if (!status && !arg) core.scatter(reply,0n,4,BigInt(values[0]));
        return status;
      }
      if (op===GUI_PROCESS_WORKING_SET) {
        if (!options.request || !reply) return 0xc00000bb;
        const {status,values}=options.request({op:'processWorkingSet',handle:hwnd>>>0,set:!!arg,
          min:arg ? core.gather(reply,0n,8) : 0n,max:arg ? core.gather(reply,8n,8) : 0n,
          flags:arg ? Number(core.gather(reply,16n,4)) : 0});
        if (!status && !arg)
          for (let i=0;i<4;i++) core.scatter(reply,BigInt(i*4),4,BigInt(values[i]));
        return status;
      }
      if (op===GUI_PROCESS_VM_USAGE) return core.queryGuestVmUsage(reply);
      if (op===GUI_SHELL_COUNTER) {
        if (!options.request || !reply) return 0;
        const {status,values}=options.request({op:RPC_SHELL_COUNTER,handle:hwnd>>>0,timeout:arg>>>0});
        if (status) return 0;
        core.scatter(reply,0n,4,BigInt(values[0]));
        return 1;
      }
      if (op===GUI_APPLICATION_RESTART) {
        if (!options.request) return 0x80004005;
        if (arg===APPLICATION_RESTART_REMOVE)
          return options.request({op:'applicationRestart',action:arg}).status;
        if (arg===APPLICATION_RESTART_SET) {
          let command;
          try {
            const pointer=core.gather(reply,0n,8);
            command=pointer ? guestString(pointer,true,APPLICATION_RESTART_COMMAND_LIMIT+1) : '';
          } catch { return 0x80070057; }
          const flags=Number(core.gather(reply,8n,4));
          return options.request({op:'applicationRestart',action:arg,command,flags}).status;
        }
        if (arg!==APPLICATION_RESTART_QUERY) return 0x80070057;
        const buffer=new SharedArrayBuffer(APPLICATION_RESTART_REPLY_BYTES);
        const handle=Number(core.gather(reply,0n,4));
        const {status}=options.request({op:'applicationRestart',action:arg,handle,buffer});
        if (status) return status;
        const result=new DataView(buffer);
        const length=result.getUint32(4,true);
        if (!length || length>APPLICATION_RESTART_COMMAND_LIMIT+1) return 0x80004005;
        core.scatter(reply,4n,4,BigInt(result.getUint32(0,true)));
        core.scatter(reply,8n,4,BigInt(length));
        for (let i=0;i<length;i++) core.scatter(reply,BigInt(12+i*2),2,BigInt(result.getUint16(8+i*2,true)));
        return 0;
      }
      if (op===GUI_DIALOG_TEMPLATE_READ) {
        if (hwnd || !arg || arg>65536 || !core.guestCanRead(reply,16n)) return 0;
        const source=core.gather(reply,0n,8), target=core.gather(reply,8n,8);
        if (!source || !target || (source&3n)) return 0;
        let copied=0;
        while (copied<arg) {
          const offset=BigInt(copied);
          const count=Math.min(arg-copied,4096-Number((source+offset)%4096n),
            4096-Number((target+offset)%4096n));
          try {
            const from=Number(core.guestSpan(source,offset,BigInt(count),1));
            const to=Number(core.guestSpan(target,offset,BigInt(count),2));
            const memory=new Uint8Array(core.memory.buffer);
            memory.copyWithin(to,from,from+count);
          } catch { break; }
          copied+=count;
        }
        return copied;
      }
      if (op===GUI_MESSAGE_BOX) {
        if (!options.request || !core.guestCanRead(reply,16n)) return 0;
        try {
          const text=core.gather(reply,0n,8), caption=core.gather(reply,8n,8);
          return options.request({op:'messageBox',owner:hwnd>>>0,type:arg>>>0,
            text:text ? guestString(text,true,32768) : '',
            title:caption ? guestString(caption,true,1024) : 'Error'}).status;
        } catch { return 0; }
      }
      if (op===GUI_TASK_DIALOG) {
        if (!options.request || !core.guestCanRead(reply,64n)) return 0;
        try {
          const value=(i,size)=>core.gather(reply,BigInt(i),size);
          const read=(ptr,limit)=>ptr ? guestString(ptr,true,limit) : '';
          const buttons=value(24,8), count=Number(value(32,4)), defaultIndex=Number(value(36,4));
          if (!count || count>18 || defaultIndex>=count ||
              !core.guestCanRead(buttons,BigInt(count*16))) return 0;
          const choices=Array.from({length:count},(_,i)=>[
            Number(core.gather(buttons,BigInt(i*16+8),4)),
            read(core.gather(buttons,BigInt(i*16),8),1024),
          ]);
          const flags=Number(value(52,4));
          const result=options.request({op:'taskDialog',owner:hwnd>>>0,choices,defaultIndex,
            cancel:Number(value(40,4)),type:Number(value(44,4)),
            width:Number(value(48,4)),rtl:!!(flags&0x2000),relative:!!(flags&0x1000),
            verification:read(value(56,8),4096),checked:!!(flags&0x100),
            title:read(value(0,8),1024),instruction:read(value(8,8),4096),text:read(value(16,8),32768)});
          // Only positive command IDs are admitted by the guest panel.
          return result.status && (result.status | (result.values[0] ? 0x80000000 : 0));
        } catch { return 0; }
      }
      if (op===GUI_WAVE_SOUND) {
        if (!options.audio) return 0;
        const id='wave-sound';
        if (arg===2) { options.audio({op:2,id}); return 1; }
        if ((arg!==1 && arg!==4) || !reply) return 0;
        const samples=core.gather(reply,0n,8);
        const word=offset=>Number(core.gather(reply,BigInt(offset),4))>>>0;
        const size=word(8),rate=word(12),channels=word(16),bits=word(20);
        if (!samples || !size || size>0x10000000 || rate<3000 || rate>192000 ||
            ![1,2].includes(channels) || ![8,16].includes(bits) || size%(channels*bits/8)) return 0;
        const bytes=new Uint8Array(size);
        copyGuestBytes(samples,bytes);
        options.audio({op:arg,id,bytes,rate,channels,bits,position:0,pan:0,volume:0});
        return 1;
      }
      if (op===GUI_MESSAGE_BEEP) {
        if (!options.audio) return 0;
        const frequency=hwnd>>>0,duration=arg>>>0;
        const id=frequency ? 'beep-'+options.tid : 'system-beep';
        if (frequency && !duration) {
          options.audio({op:2,id});
          return 1;
        }
        if (frequency && (frequency<37 || frequency>32767)) return 0;
        // A one-second integral number of cycles can loop for long Beeps
        // without allocating audio in proportion to the requested delay.
        const rate=frequency ? 65536 : 16000, loop=frequency && duration>1000;
        const length=frequency ? Math.ceil(rate*Math.min(duration,1000)/1000) : rate/10;
        const bytes=Uint8Array.from({length},(_,i)=>{
          const envelope=loop ? 1 : Math.min(1,i/(rate*.005),(length-1-i)/(rate*.025));
          return Math.round(128+30*envelope*Math.sin(2*Math.PI*(frequency||750)*i/rate));
        });
        options.audio({op:loop ? 4 : 1,id,bytes,rate,channels:1,bits:8,
          position:0,pan:0,volume:0});
        return 1;
      }
      if (op===GUI_WIN_EVENT) {
        if (!options.request) return 50;
        if (arg===GUEST_WIN_EVENT_INSTALLED)
          return options.request({op:'winEvent',action:arg,event:hwnd>>>0}).values[0];
        if (arg===GUEST_WIN_EVENT_UNREGISTER)
          return options.request({op:'winEvent',action:arg,hwnd:hwnd>>>0}).status;
        const count=arg===GUEST_WIN_EVENT_REGISTER ? 7 : arg===GUEST_WIN_EVENT_NOTIFY ? 3 : 0;
        if (!count || !core.guestCanRead(reply,BigInt(count*4))) return 87;
        const fields=Array.from({length:count},(_,index)=>Number(core.gather(reply,BigInt(4*index),4))>>>0);
        if (arg===GUEST_WIN_EVENT_REGISTER) {
          try { core.guestSpan(reply,0n,4n,2); } catch { return 998; }
        }
        const result=options.request({op:'winEvent',action:arg,hwnd:hwnd>>>0,fields});
        if (!result.status && arg===GUEST_WIN_EVENT_REGISTER)
          core.scatter(reply,0n,4,BigInt(result.values[0]));
        return result.status;
      }
      if (op===GUI_MENU_GEOMETRY) {
        if (!options.request || !core.guestCanRead(reply,12n)) return 0;
        const width=Number(core.gather(reply,0n,4));
        const result=options.request({op:'menuGeometry',hwnd:hwnd>>>0,index:arg>>>0,width});
        if (result.status) return 0;
        for (let i=0;i<3;i++) core.scatter(reply,BigInt(i*4),4,BigInt(result.values[i]));
        return 1;
      }
      if (op===GUI_SYSTEM_MENU) {
        if (!options.request || !hwnd || arg>2) return 0;
        let handle=0n,items;
        if (arg===1) {
          if (!core.guestCanRead(reply,8n)) return 0;
          handle=core.gather(reply,0n,8);
          items=readMenu(handle,main32 ? 4 : 8);
        }
        const response=options.request({op:'systemMenu',hwnd:hwnd>>>0,action:arg,handle,items});
        if (!response.status && !arg && reply) {
          const [low,high]=response.values;
          core.scatter(reply,0n,8,BigInt(low)|(BigInt(high)<<32n));
        }
        return !response.status;
      }
      if (op===GUI_SCROLL_STATE) {
        if (!options.request || arg>SCROLL_STATE_ENABLE || !core.guestCanRead(reply,28n)) return 87;
        const words=Array.from({length:7},(_,i)=>Number(core.gather(reply,BigInt(i*4),4))|0);
        try { for (let i=0;i<4;i++) core.guestSpan(reply,BigInt(i*4),4n,2); }
        catch { return 87; }
        const response=options.request({op:'scrollState',hwnd:hwnd>>>0,action:arg,words});
        if (!response.status) for (let i=0;i<4;i++)
          core.scatter(reply,BigInt(i*4),4,BigInt(response.values[i]));
        return response.status;
      }
      if (op===GUI_TSF_INPUT) {
        if (!options.request || arg>GUEST_TSF_SET_RECT) return 0;
        const request={op:"tsfInput",action:arg,hwnd:hwnd>>>0};
        if (arg===GUEST_TSF_SET_RECT) {
          if (!reply || !core.guestCanRead(reply,16n)) return 0;
          request.rect=[0n,4n,8n,12n].map(offset=>Number(core.gather(reply,offset,4))|0);
        }
        if (arg!==GUEST_TSF_TAKE) return options.request(request).status;
        if (!reply || !core.guestCanRead(reply,16n)) return 0;
        try {
          request.id=Number(core.gather(reply,0n,4))>>>0;
          const count=Number(core.gather(reply,4n,4))>>>0;
          if (count>GUEST_TSF_LIMIT) return 0;
          request.buffer=new SharedArrayBuffer(count*2);
          const bytes=new Uint8Array(request.buffer);
          const pages=[];
          for (let offset=0;offset<16+bytes.length;) {
            const n=Math.min(16+bytes.length-offset,4096-Number((reply+BigInt(offset))%4096n));
            pages.push({at:Number(core.guestSpan(reply,BigInt(offset),BigInt(n),2)),offset,n});
            offset+=n;
          }
          const response=options.request(request);
          if (!response.status) return 0;
          for (const {at,offset,n} of pages) {
            const skip=Math.max(0,16-offset);
            if (skip<n) new Uint8Array(core.memory.buffer,at+skip,n-skip)
              .set(bytes.subarray(offset+skip-16,offset+n-16));
          }
          core.scatter(reply,8n,4,BigInt(response.values[0]));
          core.scatter(reply,12n,4,BigInt(response.values[1]));
          return 1;
        } catch { return 0; }
      }
      if (op===GUI_OLE_TEXT_DROP) {
        if (!options.request || arg>GUEST_OLE_TEXT_DROP_TAKE) return 0;
        const request={op:'oleTextDrop',action:arg,hwnd:hwnd>>>0};
        if (arg!==GUEST_OLE_TEXT_DROP_TAKE) return options.request(request).status;
        if (!core.guestCanRead(reply,24n)) return 0;
        const pages=[];
        try {
          for (let i=0;i<4;++i) core.guestSpan(reply,BigInt(i*4),4n,2);
          request.id=Number(core.gather(reply,0n,4))>>>0;
          const address=core.gather(reply,16n,8);
          request.buffer=new SharedArrayBuffer(GUEST_OLE_TEXT_DROP_LIMIT*2);
          for (let offset=0;offset<request.buffer.byteLength;) {
            const n=Math.min(request.buffer.byteLength-offset,4096-Number((address+BigInt(offset))%4096n));
            const at=Number(core.guestSpan(address,BigInt(offset),BigInt(n),2));
            pages.push({at,offset,n});
            offset+=n;
          }
          const response=options.request(request);
          if (!response.status) return 0;
          for (const {at,offset,n} of pages)
            new Uint8Array(core.memory.buffer,at,n).set(new Uint8Array(request.buffer,offset,n));
          for (let i=0;i<4;++i) core.scatter(reply,BigInt(i*4),4,BigInt(response.values[i]));
          return 1;
        } catch { return 0; }
      }
      if (op===GUI_THREAD_HANDLE) {
        if (!options.request) return 0xc00000bb;
        const operation=Number(core.gather(reply,0n,4));
        if (operation<RPC_OPEN_THREAD || operation>RPC_GET_HANDLE_FLAGS) return 0xc000000d;
        if (operation===RPC_GET_HANDLE_FLAGS && (hwnd&0xf0000003)===0x40000001) {
          const {status,values}=options.request({op:'fileFlags',handle:hwnd>>>0,mask:arg&65535,flags:arg>>>16});
          if (!status) core.scatter(reply,4n,4,BigInt(values[0]));
          return status ? providerNtStatus(status) : 0;
        }
        const {status,values}=options.request({op:operation,handle:hwnd>>>0,timeout:arg>>>0});
        if (!status) core.scatter(reply,4n,4,BigInt(values[0]));
        return status;
      }
      if (op===GUI_WAITABLE_TIMER) {
        if (!options.request) return 0xc00000bb;
        const request={op:'waitableTimer',action:arg,handle:hwnd>>>0};
        if (arg===WAITABLE_TIMER_CREATE) {
          const name=core.gather(reply,0n,8);
          try { request.name=name ? guestString(name,true,32768) : ''; }
          catch { return 0xc000000d; }
          request.access=Number(core.gather(reply,8n,4))>>>0;
          request.inherit=Number(core.gather(reply,12n,4));
          request.manual=Number(core.gather(reply,16n,4));
        } else if (arg===WAITABLE_TIMER_SET) {
          request.expire=BigInt.asIntN(64,core.gather(reply,0n,8));
          request.period=Number(core.gather(reply,8n,4))>>>0;
        }
        const {status,values}=options.request(request);
        if (arg===WAITABLE_TIMER_CREATE && (status===0 || status===0x40000000))
          core.scatter(reply,20n,4,BigInt(values[0]));
        return status;
      }
      if (op===GUI_THREAD_QUERY_ID) {
        if (!options.request || !core.guestCanRead(reply,4n)) return 0xc0000008;
        const response=options.request({op:RPC_THREAD_QUERY_ID,handle:hwnd>>>0,timeout:0});
        if (!response.status) {
          try {
            core.guestSpan(reply,0n,4n,2);
            core.scatter(reply,0n,4,BigInt(response.values[0]));
          } catch { return 0xc0000005; }
        }
        return response.status;
      }
      if (op===GUI_CLIPBOARD) {
        if (!options.request || !core.guestCanRead(reply,20n)) return 87;
        const request={op:'clipboard',action:arg,hwnd:hwnd>>>0,
          format:Number(core.gather(reply,0n,4))>>>0,size:Number(core.gather(reply,4n,4))>>>0};
        const output=arg>=GUEST_CLIPBOARD_AVAILABLE;
        let pages,address;
        if (output) {
          try {
            core.guestSpan(reply,4n,4n,2);
            core.guestSpan(reply,16n,4n,2);
          } catch { return 87; }
        }
        if (arg===GUEST_CLIPBOARD_SET || arg===GUEST_CLIPBOARD_GET) {
          if (!request.size || request.size>GUEST_CLIPBOARD_LIMIT) return 87;
          try {
            address=core.gather(reply,8n,8);
            pages=[];
            for (let offset=0;offset<request.size;) {
              const n=Math.min(request.size-offset,4096-Number((address+BigInt(offset))%4096n));
              const at=core.guestSpan(address,BigInt(offset),BigInt(n),arg===GUEST_CLIPBOARD_SET ? 1 : 2);
              pages.push({at:Number(at),offset,n});
              offset+=n;
            }
          } catch { return 87; }
          if (arg===GUEST_CLIPBOARD_SET) {
            request.bytes=new Uint8Array(request.size);
            for (const {at,offset,n} of pages) request.bytes.set(new Uint8Array(core.memory.buffer,at,n),offset);
          } else request.buffer=new SharedArrayBuffer(request.size);
        }
        const response=options.request(request);
        if (response.status) return response.status;
        try {
          if (arg===GUEST_CLIPBOARD_GET) for (const {offset,n} of pages) {
            const at=Number(core.guestSpan(address,BigInt(offset),BigInt(n),2));
            new Uint8Array(core.memory.buffer,at,n).set(new Uint8Array(request.buffer,offset,n));
          }
          if (output) {
            core.scatter(reply,4n,4,BigInt(response.values[0]));
            core.scatter(reply,16n,4,BigInt(response.values[1]));
          }
        } catch { return 87; }
        return 0;
      }
      if (op===GUI_THREAD_DPI_CONTEXT)
        return options.request?.({op:'threadDpiContext',process:!!hwnd,context:arg>>>0}).values[0] ?? 0;
      if (op===GUI_DWM_ACCENT) {
        if (!options.request) return 50;
        if (!reply || !core.guestCanRead(reply,16n)) return 87;
        const policy=arg ? Array.from({length:4},(_,i)=>Number(core.gather(reply,BigInt(4*i),4))>>>0) : null;
        const response=options.request({op:'windowAccent',hwnd:hwnd>>>0,policy});
        if (!arg && !response.status) {
          for (let i=0;i<4;i++) core.scatter(reply,BigInt(4*i),4,BigInt(response.values[i]>>>0));
        }
        return response.status;
      }
      if (op===GUI_HOT_KEY) {
        if (!options.request) return 50;
        if (reply && !core.guestCanRead(reply,8n)) return 87;
        return options.request({op:'hotKey',hwnd,id:arg|0,add:!!reply,
          modifiers:reply ? Number(core.gather(reply,0n,4))>>>0 : 0,
          key:reply ? Number(core.gather(reply,4n,4))>>>0 : 0}).status;
      }
      if (op===GUI_CURSOR_POSITION && arg>=2 && arg<=5) {
        if (!options.request || (arg!==3 && !reply)) return 0;
        const input=arg===2 ? 4 : arg===5 ? 2 : 0;
        const coords=Array.from({length:input},(_,i)=>Number(core.gather(reply,BigInt(4*i),4))|0);
        const response=options.request({op:'cursorBounds',action:arg,coords});
        if (response.status) return 0;
        if (arg===4) for (let i=0;i<4;i++) core.scatter(reply,BigInt(4*i),4,BigInt(response.values[i]>>>0));
        return 1;
      }
      if (op===GUI_SHOW_CURSOR)
        return options.request?.({op:'showCursor',show:!!arg}).values[0] ?? 0;
      if (op===GUI_SET_CURSOR_SHAPE) {
        const response=options.request?.({op:'cursorShape',shape:arg>>>0});
        return response?.status ? 0xffffffff : response?.values[0] ?? 0;
      }
      if (op===GUI_CURSOR_IMAGE) {
        if (!options.request) return 0;
        if (arg) return options.request({op:'destroyCursor',id:arg>>>0}).values[0] ?? 0;
        if (!core.guestCanRead(reply,28n)) return 0;
        const u32=offset=>Number(core.gather(reply,BigInt(offset),4))>>>0;
        const address=core.gather(reply,0n,8),width=u32(8),height=u32(12),x=u32(16),y=u32(20),mono=!!u32(24);
        const mask=2*Math.ceil(width/16)*height;
        const size=mask+(mono ? mask : 4*width*height);
        if (x>=width || y>=height || !Number.isSafeInteger(size) || !core.guestCanRead(address,BigInt(size))) return 0;
        let pixels;
        try { pixels=new Uint8Array(size); } catch { return 0; }
        copyGuestBytes(address,pixels);
        return options.request({op:'cursorImage',width,height,x,y,mono,pixels}).values[0] ?? 0;
      }
      if (op===GUI_UNREGISTER_CLASS)
        return options.request?.({op:'unregisterClass',atom:arg}).status ?? 50;
      if (op===GUI_CLASS_CURSOR) {
        if (!options.request || !core.guestCanRead(reply,4n)) return 0;
        return !options.request({op:'classCursor',atom:arg,shape:Number(core.gather(reply,0n,4))}).status;
      }
      if (op===GUI_TRACK_MOUSE) {
        if (!options.request || !core.guestCanRead(reply,12n)) return 87;
        const query=arg===0x40000000;
        if (query) {
          try { for (let i=0;i<3;i++) core.guestSpan(reply,BigInt(i*4),4n,2); }
          catch { return 87; }
        }
        const response=options.request({op:'trackMouse',hwnd:hwnd>>>0,flags:arg>>>0,
          time:Number(core.gather(reply,8n,4))>>>0});
        if (!response.status && query) {
          for (let i=0;i<3;i++) core.scatter(reply,BigInt(i*4),4,BigInt(response.values[i]));
        }
        return response.status;
      }
      if (op===GUI_TRANSLATE_HOST_TEXT) {
        if (!options.request || !hwnd || !core.guestCanRead(reply,8n)) return 0;
        const word=i=>Number(core.gather(reply,BigInt(4*i),4))>>>0;
        return !options.request({op:'translateHostText',hwnd:hwnd>>>0,key:arg,lparam:word(0),time:word(1)}).status;
      }
      if (op===GUI_EDIT_PACKET_FIXTURE) {
        if (!options.testEditTextInput || !options.surface || !hwnd) return 0;
        return options.surface.call(hwnd>>>0,op,arg>>>0).status ? 0 : 1;
      }
      if (op===GUI_CHILD_POSITION_FIXTURE) {
        const target=hwnd>>>0;
        if (!options.testChildPositionFixture || !options.surface?.positionChildFixture || !target ||
            arg<CHILD_POSITION_QUERY || arg>CHILD_POSITION_COMMIT || !core.guestCanRead(reply,16n)) return 0;
        const offsets=[0n,4n,8n,12n];
        if (arg===CHILD_POSITION_QUERY) {
          try { for (const offset of offsets) core.guestSpan(reply,offset,4n,2); }
          catch { return 0; }
          const response=options.surface.positionChildFixture(target,arg);
          if (response.status) return 0;
          for (let i=0;i<4;i++) core.scatter(reply,offsets[i],4,BigInt(response.values[i]));
          return 1;
        }
        const position=offsets.map(offset=>Number(core.gather(reply,offset,4))|0);
        return options.surface.positionChildFixture(target,arg,position).status ? 0 : 1;
      }
      if (op===GUI_FILE_DIALOG_PICK) { // execute_file_picker_exchange in wine/file-dialog/picker-wire.h
        if (!options.request) return 0x80004001;
        if (arg===2 && !hwnd && !reply)
          return options.request({op:'fileDialogPick',query:true}).status===0 ? 1 : 0;
        const browse=arg===3,dialog=arg===4 || arg===5;
        if (!reply || (arg!==0 && arg!==1 && !browse && !dialog) ||
            !core.guestCanRead(reply,browse || dialog ? 96n : 84n)) return 0x80070057;
        try {
          const u32=offset=>Number(core.gather(reply,BigInt(offset),4))>>>0;
          const pointer=offset=>core.gather(reply,BigInt(offset),8);
          const field=offset=>{
            const address=pointer(offset);
            return address ? guestString(address,true,1024) : undefined;
          };
          const optionsMask=u32(0),count=u32(4),index=u32(8),capacity=u32(12);
          if (browse && (!(optionsMask&0x20) || (optionsMask&0x200) || count)) return 0x80070057;
          const multiple=(arg===0 || arg===4) && !!(optionsMask&0x200); // FOS_ALLOWMULTISELECT
          const entries=pointer(64),dst=pointer(72),filters=[];
          if (count>32 || index>count || !capacity || (!multiple && capacity!==260) || !dst || (dst&1n) ||
              (count && (!index || !entries || !core.guestCanRead(entries,BigInt(16*count)))))
            return 0x80070057;
          for (let i=0;i<count;i++) {
            const start=entries+BigInt(16*i);
            const name=core.gather(start,0n,8),pattern=core.gather(start,8n,8);
            if (!name || !pattern) return 0x80070057;
            filters.push({name:guestString(name,true,1024),pattern:guestString(pattern,true,1024)});
          }
          const picker={mode:arg===1 || arg===5 ? 'save' : 'open',owner:hwnd>>>0,options:optionsMask,
            ...(browse ? {root:field(88)} : {}),
            folder:field(16),filename:field(24),title:field(32),defaultExtension:field(40),
            okLabel:field(48),filenameLabel:field(56),filters,filterIndex:index};
          // Explorer callers supply nMaxFile. Allocate shared storage only
          // for the paths actually chosen, even for a large caller buffer.
          const output=multiple ? new SharedArrayBuffer(0,{maxByteLength:2*capacity}) :
            new SharedArrayBuffer(2*capacity);
          const response=options.request({op:'fileDialogPick',picker,output,
            ...(dialog ? {dialog:{id:reply,action:u32(88)}} : {})});
          if (response.status) {
            if (multiple && (response.status>>>0)===0x8007007a) // ERROR_INSUFFICIENT_BUFFER
              core.scatter(reply,12n,4,BigInt(response.values[0]>>>0));
            return response.status;
          }
          const [length,flags,selectedIndex=index,event=0]=response.values;
          if ((!length && event!==1 && event!==4) || event>(dialog ? 6 : 0) ||
              length>=capacity || length>=output.byteLength/2 || flags&~3 || !Number.isInteger(selectedIndex) ||
              selectedIndex<(count ? 1 : 0) || selectedIndex>count) return 0x80070057;
          const units=new Uint16Array(output);
          for (let i=0;i<=length;i++) core.scatter(dst,BigInt(2*i),2,BigInt(units[i]));
          core.scatter(reply,8n,4,BigInt(selectedIndex));
          if (multiple) core.scatter(reply,12n,4,BigInt(length+1));
          core.scatter(reply,80n,4,BigInt(flags));
          if (dialog) core.scatter(reply,92n,4,BigInt(event));
          return 0;
        } catch { return 0x80070057; }
      }
      if (op===GUI_DXGI_ADAPTER_KIND) {
        const kind=options.request?.({op:'dxgiAdapterKind'}).values[0] ?? 0;
        core.setBrowserAdapterKind?.(kind);
        return kind;
      }
      if (op===GUI_MODELESS_DIALOG_FIXTURE) {
        if (!options.testModelessDialogFixture || !options.request) return 120; // ERROR_CALL_NOT_IMPLEMENTED
        if (arg===MODELESS_DIALOG_ADMISSION) return hwnd || reply ? 87 : 0;
        if (arg===MODELESS_DIALOG_TEMPLATE_SNAPSHOT) {
          if (!images.some(image=>image.verifiedFixture&4)) return 120;
          if (hwnd || !core.guestCanRead(reply,24n)) return 87;
          try {
            const src=core.gather(reply,0n,8), dst=core.gather(reply,8n,8);
            const length=core.gather(reply,16n,8);
            if (src<=0n || src>=0x800000000000n || (src&3n) || dst<=0n || dst>=0x800000000000n ||
                length<=0n || length>BigInt(MODELESS_TEMPLATE_LIMIT))
              return 87;
            const bytes=new Uint8Array(Number(length));
            const output=[];
            for (let at=0n;at<length;) {
              const count=BigInt(Math.min(Number(length-at),PAGE-Number((src+at)%4096n),
                PAGE-Number((dst+at)%4096n)));
              const source=core.guestSpan(src,at,count,1);
              const target=core.guestSpan(dst,at,count,2);
              bytes.set(new Uint8Array(core.memory.buffer,Number(source),Number(count)),Number(at));
              output.push([target,Number(at),Number(count)]);
              at+=count;
            }
            for (const [target,start,count] of output)
              new Uint8Array(core.memory.buffer,Number(target),count).set(bytes.subarray(start,start+count));
            return 0;
          } catch { return 998; }
        }
        const target=hwnd>>>0;
        if (!target) return 1400;
        if (!core.guestCanRead(reply,16n)) return 998;
        try {
          core.guestSpan(reply,0n,8n,2);
          const value=BigInt.asUintN(64,core.gather(reply,0n,8));
          const offset=Number(core.gather(reply,8n,4))>>>0,size=Number(core.gather(reply,12n,4))>>>0;
          const executable=p=>{
            if (p<=0n || p>=0x800000000000n) throw Error("Invalid guest callback");
            core.guestSpan(p,0n,1n,4);
          };
          if (arg===MODELESS_DIALOG_INSTALL) executable(value);
          const response=options.request({op:'modelessDialogExtra',hwnd:target,action:arg,value,offset,size});
          if (response.status) return response.status;
          const old=BigInt(response.values[0])|(BigInt(response.values[1])<<32n);
          if (arg===MODELESS_DIALOG_CALLBACK) executable(old);
          core.scatter(reply,0n,8,old);
          return 0;
        } catch { return 998; }
      }
      if (op===GUI_OPEN_VISIBLE_CHILD_FIXTURE) {
        if (!options.testVisibleChildWindows || !options.surface?.openVisibleChild || !hwnd ||
            (arg!==0 && (arg!==MODELESS_TEMPLATE_CONTROL || !options.testModelessDialogFixture)) ||
            !core.guestCanRead(reply,48n)) return 0;
        const load=(offset)=>core.gather(reply,BigInt(offset),8);
        const word=(offset)=>Number(core.gather(reply,BigInt(offset),4))|0;
        const title=load(0), cls=load(8), id=BigInt.asUintN(64,load(16));
        return options.surface.openVisibleChild(hwnd>>>0,title ? guestString(title,true,GUEST_WINDOW_CAPTION_MAX+1) : '',
          cls<65536n ? Number(cls) : guestString(cls,true,256),id,word(24),word(28),word(32),word(36),word(40)>>>0,word(44)>>>0,arg);
      }
      function readGraphicsBytes(src,length,request) {
        // Validate pages before starting host work and reacquire write
        // permissions after yielding the guest execution/mapping lock.
        function writablePages() {
          if (src<=0n || src+BigInt(length)>0x800000000000n) return null;
          try {
            const pages=[];
            for (let i=0;i<length;) {
              const n=Math.min(length-i,PAGE-Number((src+BigInt(i))%BigInt(PAGE)));
              pages.push([Number(core.guestSpan(src,BigInt(i),BigInt(n),2)),i,n]);
              i+=n;
            }
            return pages;
          } catch { return null; }
        }
        if (!writablePages()) return 0xc0000005;
        const buffer=new SharedArrayBuffer(length);
        const response=options.request({...request,buffer});
        if (response.status) return response.status;
        const pages=writablePages();
        if (!pages) return 0xc0000005;
        for (const [target,at,n] of pages)
          new Uint8Array(core.memory.buffer,target,n).set(new Uint8Array(buffer,at,n));
        return 0;
      }
      function copyGraphicsBytes(src,length,bytes=new Uint8Array(length)) {
        copyGuestBytes(src,bytes.length===length ? bytes : bytes.subarray(0,length));
        return bytes;
      }
      if ((op>>>0)===0xffff0120) {
        if (!options.runtimeVulkan || !options.request) return 0;
        const packet={op:'vulkan',command:arg,hwnd:hwnd>>>0};
        if (arg===1) return options.request(packet).status;
        if (arg<2 || arg>4 || !core.guestCanRead(reply,32n)) return 0;
        const word=off=>Number(core.gather(reply,BigInt(off),4))>>>0;
        packet.handle=word(0);
        if (arg===4) return options.request(packet).status;
        packet.sequence=word(4);
        const length=word(8),binary=word(12),address=core.gather(reply,16n,8);
        if (!length) return 0;
        if (arg===2) {
          const binAddress=core.gather(reply,24n,8);
          const tail=8+Math.ceil(length/4)*4;
          if (tail+binary>0xffffffff || !core.guestCanRead(address,BigInt(length)) ||
              binary && !core.guestCanRead(binAddress,BigInt(binary))) return 0;
          let bytes;
          try { bytes=new Uint8Array(tail+binary); } catch { return 0; }
          const view=new DataView(bytes.buffer);
          view.setUint32(0,bytes.length-8,true);
          view.setUint32(4,length,true);
          copyGraphicsBytes(address,length,bytes.subarray(8));
          if (binary) copyGraphicsBytes(binAddress,binary,bytes.subarray(tail));
          return options.request({...packet,bytes}).status;
        }
        if (binary || !packet.sequence || !address || !core.guestCanWrite(address,BigInt(length))) return 0;
        let buffer;
        try { buffer=new SharedArrayBuffer(length); } catch { return 0; }
        if (options.request({...packet,buffer}).status!==1) return 0;
        // No guest spans survive the mapping lock being released for a request.
        try {
          for (let i=0;i<length;) {
            const n=Math.min(length-i,PAGE-Number((address+BigInt(i))%BigInt(PAGE)));
            const dst=core.guestSpan(address,BigInt(i),BigInt(n),2);
            new Uint8Array(core.memory.buffer,Number(dst),n).set(new Uint8Array(buffer,i,n));
            i+=n;
          }
        } catch { return 0; }
        return 1;
      }
      // Private, opt-in graphics transfer probe. This is not a Win32/D3D API.
      // A disabled or unassociated process must not dereference any guest VA.
      if ((op>>>0)===0xffff0101) {
        if (arg===7 && options.runtimeD3D9 && options.request && !hwnd && reply && core.loadDxtSurface)
          return core.loadDxtSurface(reply);
        if (arg===6 && options.runtimeD3D9 && options.request && !hwnd && !reply)
          return options.request({op:'d3d9TextureFilterLimit'}).status;
        if (!(options.testGraphicsTransfer || options.testD3D9Fixture && (arg===3 || arg===4)) || !options.request) return 0xc00000bb;
        if (arg===5 && options.testGraphicsTransfer && core.createBrowserAtlas) {
          if (!core.guestCanRead(reply,32n)) return 0;
          const word=off=>Number(core.gather(reply,BigInt(off),4));
          const address=core.gather(reply,24n,8);
          if (word(0)===1) return core.createBrowserAtlas(address,word(8),word(12),word(16));
          if (word(0)===2) { core.releaseBrowserAtlas(word(4),address); return 0; }
          if (word(0)===3) return core.presentBrowserAtlases(word(4));
          if (word(0)===4) return core.shareBrowserAtlas(word(4),address,word(8));
          if (word(0)===5) return core.resolveBrowserAtlas(word(4));
          return 0;
        }
        if (arg===4) {
          // Private D3D9 raster-state v4; no guest pointers in the payload.
          if (!options.testD3D9Fixture || !options.testD3D9ColorWriteFixture) return 0xc00000bb;
          if (!hwnd || !core.guestCanRead(reply,16n)) return !hwnd ? 0xc000000d : 0xc0000005;
          const word=offset=>Number(core.gather(reply,BigInt(offset),4));
          const mode=word(0),resource=word(4),mask=word(8);
          if ((mode!==1 && mode!==2) || !resource || resource>=0x40000000 ||
              mask>(mode===1 ? 0 : 15) || word(12)) return 0xc000000d;
          return options.request({op:'graphicsTestD3D9ColorWrite',mode,resource,hwnd:hwnd>>>0,mask}).status;
        }
        if (arg===3) {
          // Legacy fixture is granted separately; disabled processes do
          // not inspect the header, token or any guest address.
          if (!options.testD3D9Fixture) return 0xc00000bb;
          if (!hwnd || !core.guestCanRead(reply,32n)) return !hwnd ? 0xc000000d : 0xc0000005;
          const field=offset=>Number(core.gather(reply,BigInt(offset),4));
          const command=field(0),resource=field(4),width=field(8),height=field(12),color=field(16),length=field(20);
          const src=core.gather(reply,24n,8);
          const vbToken=value=>value>=0x40000000 && value<0x60000000;
          const ibToken=value=>value>=0x60000000 && value<=0x7fffffff;
          if ((command===14 && !options.testD3D9Index32Fixture) ||
              (command===15 && !options.testD3D9IndexStripFixture) ||
              (command===16 && !options.testD3D9ScissorFixture) ||
              (command===17 && !options.testD3D9ViewportFixture)) return 0xc00000bb;
          if (command<1 || command>(options.runtimeD3D9 ? 27 : 17) || resource>=0x40000000 || (command===1)===!!resource) return 0xc000000d;
          if (command<=7) {
            const limit=options.runtimeD3D9 ? 4096 : 128;
            if (((command===1 || command===7) ? (!width || !height || width>limit || height>limit || width*height>8388608) : !!(width||height)) ||
                (command!==2 && color && (!options.runtimeD3D9 || (command!==1 && command!==7) || color>22 || (color&3)===3)) ||
                (command===3 ? length!==60 : !!(length||src))) return 0xc000000d;
          } else if (command===8) {
            if (width!==length || width<60 || width>65536 || width%4 || (height && !vbToken(height)) || color)
              return 0xc000000d;
          } else if (command<=10) {
            if (!vbToken(width) || length || src || (command===10 ? !!(height||color) : height%4!==0))
              return 0xc000000d;
          } else if (command===11) {
            if (width!==length || width<6 || width>65536 || width%2 || (height && !ibToken(height)) || color)
              return 0xc000000d;
          } else if (command===14) {
            if (!width ? !!(height||color||length||src) :
                (width!==length || width<12 || width>65536 || width%4 || (height && !ibToken(height)) || color))
              return 0xc000000d;
          } else if (command===15) {
            if (!width ? !!(height||color||length||src) :
                (!vbToken(width) || !ibToken(height) || color || length!==24)) return 0xc000000d;
          } else if (command===16 || command===17) {
            const expected=command===16 ? 20 : 16;
            if (height || color || (!width ? !!(length||src) : width!==expected || length!==expected)) return 0xc000000d;
          } else if (command===18) {
            if ((width&~0xff07) || !(width&6) || height>0xffffff || length || src) return 0xc000000d;
          } else if (command===27) {
            if (width>0x7fffffff || height || color || length || src) return 0xc000000d;
          } else if (command===26) {
            if (!width || width>4096 || !height || height>4096 || length!==width*height*4) return 0xc000000d;
            return readGraphicsBytes(src,length,{op:'graphicsTestTransfer',legacy9:true,
              command,resource,hwnd,width,height,color});
          } else if (command===21) {
            if (!validFixedUpload(width,height,color,length)) return 0xc000000d;
          } else if (command===25) {
            if (!width || width>0x7fffffff || !length || height<1 || height>3 || color>67108864-length ||
                ((color|length)&(height===2 ? 1 : 3))) return 0xc000000d;
          } else if (command===22) {
            if (!width || width>0x7fffffff || height || color || length || src) return 0xc000000d;
          } else if (command===24) {
            const w=color&65535,h=color>>>16;
            if (length || src || width>0x7fffffff || (!width ? (height && height!==75) || color :
                (height!==21 && height!==22 && height!==75) || !w || !h || w>4096 || h>4096)) return 0xc000000d;
          } else if (command===23) {
            if (width || height || color || (length!==1808 && length!==1904)) return 0xc000000d;
          } else if (command===20) {
            if (width>1 || height>0x5ab || color || length || src) return 0xc000000d;
          } else if (command===19) {
            if (!width || width>1365 || (height!==0 && height!==1 && height!==3) ||
                color || length!==192+48*width) return 0xc000000d;
          } else if (command===12 ? (!vbToken(width) || !ibToken(height) || color || length!==20)
              : (!ibToken(width) || height || color || length || src)) return 0xc000000d;
          let bytes;
          if (command===3 || command===8 || command===11 || command===12 || command===19 || command===21 || command===23 || command===25 ||
              ((command===14 || command===15 || command===16 || command===17) && width)) {
            const scoped=options.request({op:'graphicsTestCheckTarget',resource,hwnd,legacy9:true,
              legacyCommand:command,width,height,color,length}).status;
            if (scoped) return scoped;
            if (command===19) {
              // After the broker checks ownership, snapshot both spans into one
              // transferable buffer. No guest address crosses the worker boundary.
              if (!core.guestCanRead(src,200n)) return 0xc0000005;
              const vertices=core.gather(src,0n,8);
              if (!core.guestCanRead(vertices,BigInt(length-192))) return 0xc0000005;
              bytes=new Uint8Array(length);
              copyGraphicsBytes(src+8n,192,bytes);
              copyGraphicsBytes(vertices,length-192,bytes.subarray(192));
            } else {
              if (!core.guestCanRead(src,BigInt(length))) return 0xc0000005;
              const slot=command===23 ? options.drawBytes?.subarray(0,length) : undefined;
              bytes=copyGraphicsBytes(src,length,slot);
            }
          }
          return options.request({op:'graphicsTestTransfer',legacy9:true,command,resource,hwnd,width,height,color,bytes}).status;
        }
        if (hwnd) {
          if (arg!==2) return 0xc000000d;
          // Preserve non-HWND v2 semantics for other opted-in diagnostics.
          // Only the new association opcode reports its separate disabled flag.
          if (!options.testDxgiHwndFixture)
            return core.guestCanRead(reply,32n) && core.gather(reply,0n,4)===21n ? 0xc00000bb : 0xc000000d;
          if (!core.guestCanRead(reply,32n)) return 0xc0000005;
          const word=i=>Number(core.gather(reply,BigInt(i),4));
          const command=word(0),resource=word(4),bind=word(8);
          const previous=word(12), replace=command===21 && bind===2;
          if ((command!==21 && command!==5) || !resource || resource>0x7fffffff ||
              (command===21 ? bind>(options.runtimeD3D11 ? 2 : 1) : bind>(options.runtimeD3D11 ? 4 : 0)) ||
              (replace ? !previous || previous===resource || previous>0x7fffffff : previous) || word(16) || word(20) ||
              core.gather(reply,24n,8)) return 0xc000000d;
          return options.request({op:'graphicsTestDxgiWindow',command,resource,hwnd:hwnd>>>0,bind,previous}).status;
        }
        if (arg!==1 && arg!==2) return 0xc000000d;
        if (!core.guestCanRead(reply,arg===1 ? 24n : 32n)) return 0xc0000005;
        const word=offset=>Number(core.gather(reply,BigInt(offset),4));
        const src=core.gather(reply,arg===1 ? 0n : 24n,8);
        const width=word(8),height=word(12),bytesPerRow=word(16),length=word(20);
        const command=arg===2 ? word(0) : 0, resource=arg===2 ? word(4) : 0;
        if (arg===2) {
          // Fixture v2: 9 allocates a render target, 10 carries exactly
          // four float32 RGBA components; 11 polls owning-device loss;
          // 12 creates an immutable vertex buffer; 13 and 14 validate or
          // create a shader stage or input layout; 15 validates the bound
          // shader/layout tuple, 16 submits its admitted triangle list, and
          // v2 command 17 copies a pair of issued render-target IDs (no VA),
          // and 18 takes the same IDs with one scoped 24-byte region.
          // Separate access to an issued GPU-backed read-only staging texture.
          if ((command===19 || command===20) && !options.testD3D11ReadbackFixture) return 0xc00000bb;
          if (command===36 && options.runtimeD3D11) {
            if (!resource || ![0,2,3].includes(width) || height<1 || height>3 || bytesPerRow ||
                (height===2 ? length!==8 : src || length)) return 0xc000000d;
            if (height===2 && !core.guestCanWrite(src,8n)) return 0xc0000005;
            const result=options.request({op:'graphicsTestTransfer',command,resource,width,height});
            if (height===2 && !result.status)
              storeGuestBytes(src,new Uint8Array(new Uint32Array(result.values.slice(0,2)).buffer));
            return result.status;
          }
          if (command<1 || command===21 || command>(options.runtimeD3D11 ? 35 : 26) || resource>0x7fffffff ||
              ([3,4,5,7,8,10,16,17,18,20,22,23,25,26,28,29,30,31,33,34,35].includes(command))!==!!resource)
            return 0xc000000d;
          if (command===35) {
            if (bytesPerRow || src || length || height<2 || width+height>12) return 0xc000000d;
            return options.request({op:'graphicsTestTransfer',command,resource,width:0,height:0,
              volume:{baseMipLevel:width,mipLevelCount:height}}).status;
          }
          if (command===34) {
            if (!width || width>0x7fffffff || height || bytesPerRow || length!==44) return 0xc000000d;
            if (!core.guestCanRead(src,44n)) return 0xc0000005;
            const bytes=copyGraphicsBytes(src,44);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytes}).status;
          }
          if (command===32 || command===33) {
            // A volume is one subresource per mip. Never send the pointer
            // embedded in the guest's upload descriptor to the broker.
            const volumeFormat=id=>({10:"rgba16float",28:"rgba8unorm",29:"rgba8unorm-srgb",34:"rg16float",49:"rg8unorm",
              54:"r16float",61:"r8unorm",65:"a8unorm",87:"bgra8unorm",91:"bgra8unorm-srgb"})[id] ?? dxgiBcFormat(id);
            if (command===32) {
              const depth=bytesPerRow&16383,mipLevelCount=bytesPerRow>>>16&255,format=volumeFormat(bytesPerRow>>>24);
              const renderTarget=!!(bytesPerRow&0x8000),autoMips=!!(bytesPerRow&0x4000);
              if (src || length || !format || !validVolume(width,height,depth,mipLevelCount,format)) return 0xc000000d;
              return options.request({op:'graphicsTestTransfer',command,resource,width,height,
                volume:{depth,mipLevelCount,format,...(renderTarget ? {renderTarget} : {}),...(autoMips ? {autoMips} : {})}}).status;
            }
            if (!core.guestCanRead(src,32n)) return 0xc0000005;
            const field=i=>Number(core.gather(src,BigInt(i),4));
            const meta=field(16),format=volumeFormat(meta>>>16),mipLevel=meta&65535;
            const volume={x:field(0),y:field(4),z:field(8),depth:field(12),mipLevel,format,bytesPerSlice:field(20)};
            if (!format || mipLevel>=12 || !length || volumeSpan(width,height,volume.depth,
                bytesPerRow,volume.bytesPerSlice,format)!==length) return 0xc000000d;
            const pixels=core.gather(src,24n,8);
            if (!core.guestCanRead(pixels,BigInt(length))) return 0xc0000005;
            const bytes=copyGraphicsBytes(pixels,length);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytesPerRow,bytes,volume}).status;
          }
          if (command===27 || command===28) {
            // D24S8 carries normalized 24-bit depth and optional stencil.
            // D32_FLOAT instead carries the exact bits of a float in [0,1].
            const ms=options.runtimeD3D11 && command===27 && (bytesPerRow&0x1000000);
            const selector=ms ? bytesPerRow&~0x1000000 : bytesPerRow;
            const fp=selector===40, withStencil=selector===20; // D32_FLOAT, D32_FLOAT_S8X24_UINT
            if (length || src || (selector && !fp && !withStencil) || (command===27 ?
                !width || !height || width>GRAPHICS_RENDER_TARGET_MAX_EDGE || height>GRAPHICS_RENDER_TARGET_MAX_EDGE :
                fp ? width!==1 || height>0x3f800000 : !(width&3) || (width&~0xff03) || height>(withStencil ? 0x3f800000 : 0xffffff))) return 0xc000000d;
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,
              ...(ms ? {sampleCount:4} : {}),
              ...(fp ? {format:"depth32float"} : withStencil ? {format:"depth32float-stencil8"} : {})}).status;
          }
          if (command===20) {
            // Volume readback carries a one-based mip index in width. The
            // server derives the complete byte length from the allocation.
            if (options.runtimeD3D11 && width) {
              if (width>12 || height || bytesPerRow || !length || length>67108864) return 0xc000000d;
              return readGraphicsBytes(src,length,{op:'graphicsTestReadback',resource,length,mipLevel:width-1});
            }
            const edge=options.runtimeD3D11 ? GRAPHICS_RENDER_TARGET_MAX_EDGE : 128;
            if (width || height || bytesPerRow || !length || length>edge*edge*4 || length%4)
              return 0xc000000d;
            return readGraphicsBytes(src,length,{op:'graphicsTestReadback',resource,length});
          }
          if (command===17 || command===18 || command===26) {
            // A texture draw (26) uses the same two scoped resources as
            // CopySubresourceRegion, with a fixed 48-byte draw descriptor.
            const descriptor=command===26 ? 48 : 24;
            if (!width || width>0x7fffffff || width===resource || height || bytesPerRow ||
                (command===17 ? !!(length||src) : length!==descriptor)) return 0xc000000d;
            if (command===17) return options.request({op:'graphicsTestTransfer',command,resource,width,height}).status;
            const scoped=options.request({op:'graphicsTestCheckTarget',resource,copySource:width,command}).status;
            if (scoped) return scoped;
            if (!core.guestCanRead(src,BigInt(descriptor))) return 0xc0000005;
            const bytes=copyGraphicsBytes(src,descriptor);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytes}).status;
          }
          const geometryHeader=command===30 || command===31 ? 96 : command===29 ? 48 : 0;
          if (command===10 || command===16 || command===22 || command===23 || command===25 || geometryHeader) {
            if (geometryHeader ? length<geometryHeader || length>(command===29 ? 80 : 96)+(15+16+1+2+1)*16+(command===30 ? 2 : 3)*65536 || length%16 :
                command>=22 && (length<(command===25 ? 20 : 32) || length>(command===25 ? 65536+16 : 65536))) return 0xc000000d;
            const size=command===10 ? 16 : command===16 ? 28 : length;
            const volume=options.runtimeD3D11 && height && (command===10 || geometryHeader)
              ? {firstSlice:width,sliceCount:height,mipLevel:bytesPerRow} : undefined;
            if ((!volume && (width || height || bytesPerRow)) || length!==size) return 0xc000000d;
            // Validate the destination before reading guest memory. Boxed
            // uploads can also target a shader-resource-only texture.
            const scoped=options.request({op:'graphicsTestCheckTarget',resource,command,volume}).status;
            if (scoped) return scoped;
            if (!core.guestCanRead(src,BigInt(size))) return 0xc0000005;
            const bytes=copyGraphicsBytes(src,size);
            return options.request({op:'graphicsTestTransfer',command,resource,width:0,height:0,bytesPerRow:0,bytes,
              ...(volume ? {volume} : {})}).status;
          }
          if (command===12) {
            // Stream kind 0 retains the small immutable fixture contract.
            // Dynamic vertex (1) and index (2) snapshots require the runtime.
            if (width>(options.runtimeD3D11 ? 2 : 0) || height || bytesPerRow || !length ||
                length%(width===2 ? 2 : 4) || length>(width ? 4194304 : 65536))
              return 0xc000000d;
            if (!core.guestCanRead(src,BigInt(length))) return 0xc0000005;
            const bytes=copyGraphicsBytes(src,length);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytesPerRow,bytes}).status;
          }
          if (command===13 || command===14) {
            if ((command===13 ? width!==1 && width!==2 : width && (!options.runtimeD3D11 || width<2 || width>32)) || height>1 ||
                bytesPerRow || !length) return 0xc000000d;
            let shader=src,layout;
            if (command===14) {
              // Snapshot the D3D11 input element descriptors and their
              // names. No guest pointer leaves this worker.
              if (!core.guestCanRead(src,16n)) return 0xc0000005;
              shader=core.gather(src,0n,8);
              const first=core.gather(src,8n,8), count=width || 1;
              if (!core.guestCanRead(first,BigInt(count*32))) return 0xc0000005;
              const elements=[];
              for (let j=0;j<count;j++) {
                const element=first+BigInt(32*j);
                const name=core.gather(element,0n,8);
                let semantic="";
                for (let i=0;i<=32;i++) {
                  const at=name+BigInt(i);
                  if (at>0xffffffffffffffffn || !core.guestCanRead(at,1n)) return 0xc0000005;
                  const c=Number(core.gather(at,0n,1));
                  if (!c) break;
                  if (i===32 || c>127) return 0xc000000d;
                  semantic+=String.fromCharCode(c);
                }
                const field=offset=>Number(core.gather(element,BigInt(offset),4));
                elements.push({semantic,index:field(8),format:field(12),slot:field(16),offset:field(20),
                  classification:field(24),stepRate:field(28)});
              }
              layout=width ? elements : elements[0];
            }
            if (!core.guestCanRead(shader,BigInt(length))) return 0xc0000005;
            const bytes=copyGraphicsBytes(shader,length);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytesPerRow,bytes,
              ...(layout ? {layout} : {})}).status;
          }
          if (command===15) {
            if (width || height || bytesPerRow || length!==12) return 0xc000000d;
            if (!core.guestCanRead(src,12n)) return 0xc0000005;
            const bytes=copyGraphicsBytes(src,12);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,bytesPerRow,bytes}).status;
          }
          if (command===7) {
            // Freeze bit 0 requests opaque composition; no VA or payload.
            if (width>1 || height || bytesPerRow || length || src) return 0xc000000d;
            return options.request({op:'graphicsTestTransfer',command,resource,width,height}).status;
          }
          if (command!==3) {
            const allocation=command===2 || command===9 || command===19;
            const sampled=options.runtimeD3D11 && command===2;
            const maxEdge=command===9 || sampled || (options.runtimeD3D11 && command===19) ? GRAPHICS_RENDER_TARGET_MAX_EDGE : 128;
            const ms=options.runtimeD3D11 && command===9 && (bytesPerRow&0x1000000);
            const selector=sampled ? bytesPerRow&255 : ms ? bytesPerRow&~0x1000000 : bytesPerRow;
            const typedColor=(sampled || command===9 || command===19) && selector===GRAPHICS_FORMAT_RGBA;
            const sampledFormat=sampled && ({29:"rgba8unorm-srgb",91:"bgra8unorm-srgb",61:"r8unorm",49:"rg8unorm"})[selector];
            const bc=sampled && dxgiBcFormat(selector);
            if (bc && ((width|height)&3)) return 0xc000000d;
            const mipLevelCount=((bytesPerRow>>>8)&255)+1, arrayLayerCount=(bytesPerRow>>>16)+1;
            if (sampled && (mipLevelCount>32-Math.clz32(Math.max(width,height)) ||
                arrayLayerCount>GRAPHICS_TEXTURE_MAX_LAYERS)) return 0xc000000d;
            if (src || length || (selector && !typedColor && !bc && !sampledFormat) || (!allocation && (width || height)) ||
                (allocation && (!width || !height || width>maxEdge || height>maxEdge)))
              return 0xc000000d;
            if (command===11 && options.d3d11Status) return Atomics.load(options.d3d11Status,0);
            return options.request({op:'graphicsTestTransfer',command,resource,width,height,
              ...(ms ? {sampleCount:4} : {}),
              ...(typedColor ? {format:"rgba8unorm"} : bc || sampledFormat ? {format:bc || sampledFormat} : {}),
              ...(sampled && bytesPerRow>255 ? {mipLevelCount,arrayLayerCount} : {})}).status;
          }
        }
        const subresource=options.runtimeD3D11 && command===3 ? width>>>16 : 0;
        const columns=subresource ? width&65535 : width;
        const sampled=options.runtimeD3D11 && command===3;
        const selector=sampled ? height>>>16 : 0,texels=selector ? height&65535 : height;
        const format=selector && (selector===61 ? "r8unorm" : selector===49 ? "rg8unorm" : dxgiBcFormat(selector));
        const {rowBytes,rows}=textureRows(format,columns,texels);
        const edge=sampled ? GRAPHICS_RENDER_TARGET_MAX_EDGE : 128;
        if ((selector && !format) || !columns || !texels || columns>edge || texels>edge || bytesPerRow<rowBytes ||
            length!==bytesPerRow*(rows-1)+rowBytes || length>edge*edge*4) return 0xc000000d;
        // Validate all source pages before copying. Guest VA never crosses
        // the worker boundary; only this independent exact span does.
        if (!core.guestCanRead(src,BigInt(length))) return 0xc0000005;
        const bytes=copyGraphicsBytes(src,length);
        return options.request({op:'graphicsTestTransfer',command,resource,width:columns,height:texels,bytesPerRow,bytes,
          ...(subresource ? {subresource} : {})}).status;

      }
      if (op===GUI_QUERY_WINDOW_RELATION &&
          (arg===WINDOW_QUERY_CONTROL_SIBLINGS || arg===WINDOW_QUERY_DESKTOP_WINDOWS || arg===WINDOW_QUERY_DESCENDANT_WINDOWS)) {
        if (!options.request) return 0xc00000bb;
        const dst=core.gather(reply,0n,8), slots=Number(core.gather(reply,8n,4));
        if (slots>GUEST_WINDOW_SIBLING_LIMIT) return 0xc000000d;
        const buffer=new SharedArrayBuffer(Math.max(0,slots-1)*4);
        const response=options.request({op:'getWindowSiblings',hwnd:hwnd>>>0,mode:arg,buffer});
        const status=response.status>>>0;
        if (status && status!==0xc0000023) return status;
        const required=response.values[0];
        if (!Number.isInteger(required) || required<1 || required>GUEST_WINDOW_SIBLING_LIMIT)
          return 0xc000000d;
        const size=core.guestSpan(reply,12n,4n,2);
        new DataView(core.memory.buffer).setUint32(Number(size),required,true);
        if (status || required>slots) return 0xc0000023;
        const raw=new Uint32Array(buffer), out=new Uint8Array(required*8), view=new DataView(out.buffer);
        for (let i=0;i<required-1;i++) view.setUint32(i*8,raw[i],true);
        view.setUint32((required-1)*8,1,true); // HWND_BOTTOM, not NULL
        for (let i=0;i<out.length;) {
          const n=Math.min(out.length-i,PAGE-Number((dst+BigInt(i))%BigInt(PAGE)));
          const at=core.guestSpan(dst,BigInt(i),BigInt(n),2);
          new Uint8Array(core.memory.buffer,Number(at),n).set(out.subarray(i,i+n));
          i+=n;
        }
        return 0;
      }
      if (op===GUI_UPDATE_RECT) {
        if (!options.request || !reply) return 0;
        const offsets=[0n,4n,8n,12n];
        const query=(arg&UPDATE_RECT_OPERATION_MASK)===UPDATE_RECT_QUERY;
        const rect=arg&UPDATE_RECT_HAS_RECT ? offsets.map(offset=>Number(core.gather(reply,offset,4))|0) : [0,0,0,0];
        if (query) {
          try { for (const offset of offsets) core.guestSpan(reply,offset,4n,2); }
          catch { return 0; }
        }
        const {status,values}=options.request({op:'updateRect',hwnd:hwnd>>>0,options:arg>>>0,rect});
        if (query && (status&UPDATE_RECT_OK)) {
          for (let i=0;i<offsets.length;i++) core.scatter(reply,offsets[i],4,BigInt(values[i]));
        }
        return status;
      }
      if (op===GUI_ATTACH_THREAD_INPUT) {
        if (!options.request) return 0xc00000bb;
        if (!core.guestCanRead(reply,8n)) return 0xc0000005;
        return options.request({op:'attachThreadInput',from:Number(core.gather(reply,0n,4))>>>0,
          to:Number(core.gather(reply,4n,4))>>>0,attach:!!arg}).status;
      }
      if (op===GUI_QUERY_THREAD_INFO) {
        if (!options.request) return 0xc00000bb;
        const buffer=new SharedArrayBuffer(GUEST_GUI_THREAD_INFO_WORDS*4);
        const response=options.request({op:'getGuiThreadInfo',threadId:arg>>>0,buffer});
        if (response.status) return response.status;
        const words=new Uint32Array(buffer);
        for (let i=0;i<words.length;i++) {
          const at=core.guestSpan(reply,BigInt(i*4),4n,2);
          new DataView(core.memory.buffer).setUint32(Number(at),words[i],true);
        }
        return 0;
      }
      if (op===GUI_CARET) {
        if (!options.request || !reply) return 0;
        const x=Number(core.gather(reply,0n,4))|0, y=Number(core.gather(reply,4n,4))|0;
        const {status,values}=options.request({op:'caret',hwnd:hwnd>>>0,action:arg>>>0,x,y});
        core.scatter(reply,0n,4,BigInt(status>>>0));
        if (!status && arg===CARET_GET_POSITION) {
          core.scatter(reply,4n,4,BigInt(values[0]>>>0));
          core.scatter(reply,8n,4,BigInt(values[1]>>>0));
        }
        return 1;
      }
      if (op===GUI_ALLOCATE_LUID) {
        if (!reply) return 0xc0000005;
        try { core.guestSpan(reply,0n,8n,2); }
        catch { return 0xc0000005; }
        if (!options.request) return 0xc00000bb;
        const {status,values}=options.request({op:'allocateLuid'});
        if (!status) {
          core.scatter(reply,0n,4,BigInt(values[0]>>>0));
          core.scatter(reply,4n,4,BigInt(values[1]>>>0));
        }
        return status;
      }
      if (op===GUI_ADD_ATOM || op===GUI_FIND_ATOM || op===GUI_DELETE_ATOM) {
        if (!options.request) return 0xc00000bb;
        const name=op===GUI_DELETE_ATOM ? '' : guestString(reply,true);
        const response=options.request({op:'processAtom',action:op,local:arg,atom:hwnd,name});
        return response.status || response.values[0];
      }
      if (op===GUI_REGISTER_USER_ATOM) {
        if (!options.request) return 0xc00000bb; // STATUS_NOT_SUPPORTED
        if (!arg || arg>GUEST_USER_ATOM_NAME_MAX) return 0xc000000d;
        const chars=[];
        for (let i=0;i<arg;++i) chars.push(Number(core.gather(reply,BigInt(i*2),2)));
        const response=options.request({op:'registerUserAtom',name:String.fromCharCode(...chars)});
        return response.status || response.values[0];
      }
      if (op===GUI_UPDOWN_FIXTURE_SEND) {
        if (!options.testUpDownFixture || !options.request) return 0xc00000bb;
        try {
          const source=core.gather(reply,0n,8),id=BigInt.asUintN(64,core.gather(reply,8n,8));
          const response=options.request({op:'upDownFixtureSend',action:arg,hwnd:hwnd>>>0,
            source:Number(source),id},true);
          if (response.status) return response.status;
          const [lo,hi]=response.values;
          core.scatter(reply,16n,8,BigInt(lo)|(BigInt(hi)<<32n));
          return 0;
        } catch { return 0xc0000001; } // Unwind the scoped Wasm mapping lease.
      }
      if (op===GUI_WINDOW_PROCEDURE) {
        if (!options.request) return 0xc00000bb;
        if (arg<WINDOW_PROCEDURE_GET || arg>WINDOW_PROCEDURE_CLASS_A) return 0xc000000d;
        try {
          const candidate=BigInt.asUintN(64,core.gather(reply,0n,8));
          const response=options.request({op:'windowProcedure',
            action:arg,hwnd:hwnd>>>0,candidate},true);
          if (response.status) return response.status;
          const [lo,hi]=response.values;
          core.scatter(reply,0n,8,BigInt(lo)|(BigInt(hi)<<32n));
          return 0;
        } catch {
          // Unwind through the Wasm caller to release its mapping lease even
          // if the browser mailbox failed before completing the request.
          return 0xc0000001;
        }
      }
      if (op===GUI_WINDOW_PROPERTY) {
        if (!options.request) return 0xc00000bb;
        if (arg>WINDOW_PROPERTY_REMOVE || !core.guestCanRead(reply,16n)) return 0xc000000d;
        const atom=Number(core.gather(reply,8n,4)), chars=Number(core.gather(reply,12n,4));
        if (atom>0xffff || (Boolean(atom)===Boolean(chars)) || chars>GUEST_USER_ATOM_NAME_MAX ||
            !core.guestCanRead(reply,16n+BigInt(chars*2))) return 0xc000000d;
        let name='';
        for (let i=0;i<chars;i++) name+=String.fromCharCode(Number(core.gather(reply,BigInt(16+i*2),2)));
        const value=arg===WINDOW_PROPERTY_SET ? BigInt.asUintN(64,core.gather(reply,0n,8)) : 0n;
        const response=options.request({op:'windowProperty',action:arg,hwnd:hwnd>>>0,atom,name,value});
        if (response.status) return response.status;
        if (arg!==WINDOW_PROPERTY_SET)
          core.scatter(reply,0n,8,BigInt(response.values[0])|(BigInt(response.values[1])<<32n));
        return 0;
      }
      if (op===GUI_WRITE_WINDOW_CAPTION) {
        if (!options.request) return 0xc00000bb;
        if (arg>GUEST_WINDOW_CAPTION_MAX) return 0xc000000d;
        let title='';
        for (let i=0;i<arg;i++) title+=String.fromCharCode(Number(core.gather(reply,BigInt(i*2),2)));
        return options.request({op:'setWindowCaption',hwnd:hwnd>>>0,title}).status;
      }
      const readsCaption=op===GUI_READ_WINDOW_CAPTION && arg!==0;
      if (op===GUI_GET_USER_ATOM_NAME || op===GUI_GET_WINDOW_CLASS_NAME || readsCaption) {
        if (!options.request) return 0xc00000bb;
        if (!arg || arg>(readsCaption ? GUEST_WINDOW_CAPTION_MAX : GUEST_USER_ATOM_NAME_MAX)+1) return 0xc000000d;
        const buffer=new SharedArrayBuffer(arg*2);
        const response=options.request(op===GUI_GET_USER_ATOM_NAME
          ? {op:'getUserAtomName',format:hwnd>>>0,buffer}
          : {op:readsCaption ? 'getWindowCaption' : 'getWindowClassName',hwnd:hwnd>>>0,buffer});
        if (response.status) return response.status;
        const copied=response.values[0];
        if (copied>=arg) return 0xc000000d;
        const bytes=(copied+1)*2;
        for (let off=0;off<bytes;) {
          const size=Math.min(bytes-off,PAGE-Number((reply+BigInt(off))%BigInt(PAGE)));
          const p=core.guestSpan(reply,BigInt(off),BigInt(size),2);
          new Uint8Array(core.memory.buffer,Number(p),size).set(new Uint8Array(buffer,off,size));
          off+=size;
        }
        return copied;
      }
      if (op===GUI_SHELL_RECENT) {
        if (!options.request) return 0x80004001;
        if (arg===0) return options.request({op:'shellRecent',path:null}).status;
        // Private opt-in diagnostics only. Copy the string and tag before
        // crossing the worker boundary; no guest pointer escapes.
        if (arg===2) {
          const path=guestString(core.gather(reply,0n,8),true,260);
          const mode=Number(core.gather(reply,8n,4));
          return options.request({op:'shellStorageRecent',path,mode}).status;
        }
        if (arg!==1) return 0x80070057;
        const path=guestString(core.gather(reply,0n,8),true,260);
        const id=core.gather(reply,8n,8);
        const request={op:'shellRecent',path};
        if (id) request.appId=guestString(id,true,129);
        return options.request(request).status;
      }
      if (op===GUI_SHELL_OPEN_URI) {
        const uri=guestString(reply,true,2049);
        return options.request?.({op:'shellOpenUri',uri}).status ?? 1155;
      }
      if (op===GUI_SHELL_REVEAL) {
        if (!options.request) return 0x80004001; // E_NOTIMPL
        const view=new DataView(core.memory.buffer);
        const pointer=offset=>view.getBigUint64(Number(core.guestSpan(reply,BigInt(offset),8n,1)),true);
        const folder=guestString(pointer(0),true,260), items=pointer(8);
        const flags=view.getUint32(Number(core.guestSpan(reply,16n,4n,1)),true);
        const paths=[];
        for (let i=0;i<arg;++i) paths.push(guestString(items+520n*BigInt(i),true,260));
        return options.request({op:'shellReveal',folder,items:paths,edit:!!(flags&1)}).status;
      }
      if (op===GUI_SHELL_RESTRICTED) {
        // Explorer entries from Wine shell32/shpolicy.c, scoped to the
        // restriction IDs exercised by Windows comdlg32.
        const names={
          0x00010000:'NoAddPrinter',
          0x08000000:'NoNetConnectDisconnect',
          0x4000004c:'NoViewOnDrive',
        };
        const name=names[arg>>>0];
        if (!name) return 0;
        const policies='Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer';
        // Honor an explicit machine value (including zero). Unreadable or
        // malformed policy is not the same as a missing value.
        let value=readShellRegistry(0x80000002,policies,name,4);
        if (value.status===2 || value.status===3)
          value=readShellRegistry(0x80000001,policies,name,4);
        return !value.status && value.values[0]===4 && value.values[1]===4
          ? new DataView(value.raw).getUint32(0,true) : 0;
      }
      if (op===GUI_SHELL_FOLDER_REGISTRY) {
        if (!options.registryProvider || !options.request) return 2; // No configured provider.
        const userFolders='Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders';
        const keys=[
          [0x80000001,userFolders],
          [0x80000002,userFolders],
          [0x80000001,'Volatile Environment'],
          [0x80000002,'Software\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList'],
          [0x80000002,'Software\\Microsoft\\Windows\\CurrentVersion'],
        ];
        if (!keys[arg]) return 87;
        const [hive,path]=keys[arg];
        const name=guestString(core.gather(reply,0n,8),true,260);
        const buffer=core.gather(reply,8n,8);
        const value=readShellRegistry(hive,path,name,520);
        if (value.status) return value.status;
        const [type,size]=value.values;
        if ((type!==1 && type!==2) || !size || size>520 || size%2) return 13;
        const view=new DataView(value.raw), length=size/2;
        const end=view.getUint16(size-2,true)===0 ? length-1 : length;
        if (!end || end>=260) return 13;
        for (let i=0;i<end;++i) if (!view.getUint16(i*2,true)) return 13;
        for (let i=0;i<end;++i) core.scatter(buffer,BigInt(i*2),2,BigInt(view.getUint16(i*2,true)));
        core.scatter(buffer,BigInt(end*2),2,0n);
        core.scatter(reply,16n,4,BigInt(type));
        return 0;
      }
      if (op===GUI_PACKAGE_CLASS_CATALOG) {
        const pkg=options.packageData;
        const bytes=pkg && pkg.executablePath.toLowerCase()===options.imagePath?.toLowerCase()
          ? pkg.winrtCatalog : undefined;
        if (!bytes || !arg) return bytes?.length ?? 0;
        if (arg!==bytes.length || !reply) return 0;
        for (let offset=0;offset<arg;) {
          const pageLeft=PAGE-Number((reply+BigInt(offset))%BigInt(PAGE));
          const n=Math.min(arg-offset,pageLeft);
          const ptr=core.guestSpan(reply,BigInt(offset),BigInt(n),2);
          new Uint8Array(core.memory.buffer,Number(ptr),n).set(bytes.subarray(offset,offset+n));
          offset+=n;
        }
        return arg;
      }
      if (op===GUI_PACKAGE_GRAPH) return queryPackageGraph(arg,reply);
      if (op===GUI_SHELL_PACKAGE_FOLDER) {
        const pkg=options.packageData?.executablePath.toLowerCase()===options.imagePath?.toLowerCase()
          ? options.packageData : undefined;
        if (arg===7 || arg===8) {
          if (!reply) return 87;
          const fullName=guestString(core.gather(reply,0n,8),true,260);
          const entry=pkg?.packageDirectories?.find(item=>item.fullName.toLowerCase()===fullName?.toLowerCase());
          if (arg===8) {
            if (!entry?.maxVersionTested) return 2; // ERROR_FILE_NOT_FOUND
            core.scatter(reply,8n,8,BigInt('0x'+entry.maxVersionTested));
            return 0;
          }
          const origin=entry?.origin;
          if (!Number.isInteger(origin) || origin<0 || origin>6) return 4400; // ERROR_APP_DATA_NOT_FOUND
          core.scatter(reply,8n,4,BigInt(origin));
          return 0;
        }
        if (arg===2 || arg===3 || arg===6) {
          const id=arg===2 ? pkg?.packageFullName : arg===3 ? pkg?.applicationUserModelId : pkg?.packageFamilyName;
          if (!id || id.length>=260) return arg===3 ? 15703 : 15700;
          for (let i=0;i<id.length;++i) core.scatter(reply,BigInt(i*2),2,BigInt(id.charCodeAt(i)));
          core.scatter(reply,BigInt(id.length*2),2,0n);
          return 0;
        }
        if (arg===4 || arg===5) {
          if (!reply) return 87;
          const fullName=arg===4 ? guestString(reply,true,260) : pkg?.packageFullName;
          if (arg===4 && !fullName) return 234;
          if (arg===4 && !/^[a-z0-9][a-z0-9.-]{2,49}_\d+\.\d+\.\d+\.\d+_[a-z0-9]+_[a-z0-9.~-]*_[a-z0-9]{13}$/i.test(fullName))
            return 87;
          const path=pkg?.packageDirectories?.find(entry=>entry.fullName.toLowerCase()===fullName?.toLowerCase())?.path;
          if (!path || path.length>=260) return arg===4 ? 1168 : 15700;
          for (let i=0;i<path.length;++i) core.scatter(reply,BigInt(i*2),2,BigInt(path.charCodeAt(i)));
          core.scatter(reply,BigInt(path.length*2),2,0n);
          return 0;
        }
        if (!pkg) return 0x80004001;
        const path=arg===0 ? pkg.localFolder : arg===1 ? pkg.roamingFolder : arg===9 ? pkg.temporaryFolder : undefined;
        if (!path || path.length>=260) return 0x80004001;
        for (let i=0;i<path.length;++i) core.scatter(reply,BigInt(i*2),2,BigInt(path.charCodeAt(i)));
        core.scatter(reply,BigInt(path.length*2),2,0n);
        return 0;
      }
      if (op===GUI_FIND_DIRECTORY_CHANGES) {
        if (!options.request) return 50;
        if (arg===1) return options.request({op:'directoryChangeNext',handle:hwnd>>>0}).status;
        if (arg===3 || arg===4) return options.request({op:'directoryReadCancel',handle:hwnd>>>0,
          own:arg===4,address:arg===3 ? core.gather(reply,0n,8) : 0n}).status;
        if (arg===2 && reply) {
          const count=Number(core.gather(reply,8n,4));
          const data=core.gather(reply,16n,8), overlapped=core.gather(reply,24n,8);
          if (!data || !overlapped || !count) return 87;
          const io=sharedIo(overlapped,data,count,core.gather(reply,32n,8),8);
          if (typeof io==='number') return io;
          return options.request({op:'directoryRead',handle:hwnd>>>0,io,count,
            filter:Number(core.gather(reply,0n,4)),recursive:!!core.gather(reply,4n,4)}).status;
        }
        if (arg!==0 || !reply) return 87;
        const filter=Number(core.gather(reply,0n,4))>>>0;
        const recursive=!!core.gather(reply,4n,4);
        const path=guestString(core.gather(reply,8n,8),true);
        return options.request({op:'directoryChangeOpen',handle:hwnd>>>0,path,filter,recursive}).status;
      }
      if (op===GUI_SHELL_WATCH) {
        if (!options.request) return 50; // ERROR_NOT_SUPPORTED
        if (!reply) return 87;
        const word=(offset)=>Number(core.gather(reply,BigInt(offset),4))>>>0;
        if (arg===SHELL_WATCH_OPEN) {
          // u32 message, mask, recursive, token; MAX_PATH UTF-16 units.
          const path=guestString(reply+16n,true,260), recursive=word(8);
          if (recursive>1) return 87;
          const response=options.request({op:'shellWatchOpen', hwnd:hwnd>>>0, path,
            recursive:!!recursive,message:word(0),mask:word(4)});
          if (!response.status) core.scatter(reply,12n,4,BigInt(response.values[0]));
          return response.status;
        }
        if (hwnd) return 87;
        if (arg===SHELL_WATCH_READY || arg===SHELL_WATCH_CLOSE)
          return options.request({op:arg===SHELL_WATCH_READY?'shellWatchReady':'shellWatchClose', id:word(0)}).status;
        if (arg===SHELL_WATCH_READ) {
          const buffer=new SharedArrayBuffer(1056); // u32 cookie/watch/event/folder + 2 x UTF-16[260]
          const response=options.request({op:'shellWatchRead',id:word(0),buffer});
          if (!response.status) {
            const data=new DataView(buffer);
            // The server writes the record as explicit LE fields; copy using
            // guest virtual-address checks, including pages crossed by it.
            for (let off=4; off<buffer.byteLength; off+=2)
              core.scatter(reply,BigInt(off),2,BigInt(data.getUint16(off,true)));
          }
          return response.status;
        }
        return 87;
      }
      if (op===GUI_GUEST_PRINT) {
        if (!options.request) return 1801; // ERROR_INVALID_PRINTER_NAME
        if (arg===GUEST_PRINT_PROFILE) {
          if (!reply) return 87;
          try { for (let i=0n; i<104n; i+=4n) core.guestSpan(reply,i,4n,2); }
          catch { return 87; }
          const buffer=new SharedArrayBuffer(104);
          const {status}=options.request({op:'guestPrint',action:arg,dc:0,buffer});
          if (!status)
            for (const [i,value] of new Uint8Array(buffer).entries()) core.scatter(reply,BigInt(i),1,BigInt(value));
          return status;
        }
        if (!hwnd || arg>GUEST_PRINT_ABORT) return 87;
        const request={op:'guestPrint',action:arg,dc:hwnd>>>0};
        if (arg===GUEST_PRINT_START) {
          try { request.title=reply ? guestString(reply,true,256) : ''; }
          catch { return 87; }
        }
        if (arg===GUEST_PRINT_PAGE) {
          if (!reply || !core.guestCanRead(reply,16n)) return 87;
          const size=Number(core.gather(reply,0n,4));
          const address=core.gather(reply,8n,8);
          if (!size || size>16_000_000 || !core.guestCanRead(address,BigInt(size))) return 87;
          request.bytes=new Uint8Array(size);
          for (let i=0;i<size;) {
            const offset=BigInt(i);
            const count=Math.min(size-i,4096-Number((address+offset)%4096n));
            const ptr=core.guestSpan(address,offset,BigInt(count),1);
            request.bytes.set(new Uint8Array(core.memory.buffer,Number(ptr),count),i);
            i+=count;
          }
        }
        return options.request(request).status;
      }
      if (op===GUI_PIPE) {
        if (!reply || !options.request) return 6;
        const word=offset=>Number(core.gather(reply,BigInt(offset),4));
        const handle=word(0);
        let q;
        if (arg===0) q={op:'pipePair',size:word(0),inherit:word(4)};
        else if (arg===1) q={op:'pipeFlags',handle,mask:word(4),flags:word(8)};
        else if (arg===2) {
          const count=word(4),inline=transferBuffer(count);
          if (!inline) return 8;
          q={op:'pipePeek',handle,count,inline};
        } else if (arg===3) q={op:'pipeCancel',handle,address:core.gather(reply,8n,8)};
        else if (arg===4) return options.request({op:'pipeCancelSync',tid:handle}).status;
        else if (arg===5) return options.request({op:'pipeDisconnect',handle}).status;
        else if (arg===6) return options.request({op:'pipeMode',handle,mode:word(4)}).status;
        else if (arg===7 || arg===8) {
          const op=arg===7 ? 'pipeConnect' : 'pipeTransact';
          const input=word(4),count=word(8);
          const bytes=transferBuffer(input,Uint8Array);
          if (!bytes) return 8;
          if (input) copyGuestBytes(core.gather(reply,16n,8),bytes);
          const dest=core.gather(reply,24n,8),io=core.gather(reply,32n,8);
          if (io) return pipeIo(handle,io,dest,count,0n,bytes,op,core.gather(reply,40n,8));
          const inline=transferBuffer(count);
          if (!inline) return 8;
          const {status,values}=options.request({op,handle,count,inline,bytes});
          if ((!status || status===234) && values[1]) {
            storeGuestBytes(dest,new Uint8Array(inline,0,values[1]));
            core.scatter(reply,12n,4,BigInt(values[1]));
          }
          return status;
        } else if (arg===9) {
          const name=guestString(core.gather(reply,8n,8),true);
          return options.request({op:'pipeWait',name,timeout:handle}).status;
        } else if (arg===10) return options.request({op:'pipeCancel',handle,own:true}).status;
        else if (arg===11)
          return options.request({op:'pipeBindPort',handle,port:word(4),key:core.gather(reply,8n,8)}).status;
        else if (arg===12) return options.request({op:'pipeCompletionModes',handle,flags:word(4)}).status;
        else if (arg===13) return options.request({op:'pipeClientContext',handle}).status;
        else if (arg===14) q={op:'pipeProcess',handle,server:!!word(4)};
        else return 87;
        const {status,values}=options.request(q);
        if (status) return status;
        if (arg===2 && values[0])
          storeGuestBytes(core.gather(reply,8n,8),new Uint8Array(q.inline,0,values[0]));
        core.scatter(reply,0n,4,BigInt(values[0]));
        core.scatter(reply,4n,4,BigInt(values[1]));
        if (arg===2) core.scatter(reply,16n,4,BigInt(values[2]));
        return 0;
      }
      if (op===GUI_GUEST_RANDOM) {
        if (hwnd || !reply || arg<1 || arg>65536) return 0;
        const spans=[];
        try {
          for (let i=0;i<arg;) {
            const offset=BigInt(i);
            const count=Math.min(arg-i,4096-Number((reply+offset)%4096n));
            spans.push([Number(core.guestSpan(reply,offset,BigInt(count),2)),count]);
            i+=count;
          }
          const bytes=crypto.getRandomValues(new Uint8Array(arg));
          let offset=0;
          for (const [address,count] of spans) {
            new Uint8Array(core.memory.buffer,address,count).set(bytes.subarray(offset,offset+count));
            offset+=count;
          }
          return 1;
        } catch { return 0; }
      }
      if (op===GUI_CREATE_DIRECTORY)
        return options.request?.({op:'fileCreateDirectory',path:guestString(reply,true)}).status ?? 5;
      if (op===GUI_FILE_DELETE)
        return options.request?.({op:'fileDelete',path:guestString(reply,true)}).status ?? 5;
      if (op===GUI_FILE_LINK)
        return options.request?.({op:'fileLink',path:guestString(core.gather(reply,0n,8),true),
          target:guestString(core.gather(reply,8n,8),true)}).status ?? 50;
      if (op===GUI_FILE_HARD_LINK)
        return options.request?.({op:'fileHardLink',path:guestString(core.gather(reply,0n,8),true),
          existing:guestString(core.gather(reply,8n,8),true)}).status ?? 50;
      if (op===GUI_FILE_MOVE)
        return options.request?.({op:'fileMove',source:guestString(core.gather(reply,0n,8),true),
          destination:guestString(core.gather(reply,8n,8),true),replaceExisting:!!arg}).status ?? 50;
      if (op===GUI_REMOVE_DIRECTORY)
        return options.request?.({op:'fileRemoveDirectory',path:guestString(reply,true)}).status ?? 50;
      if (op===GUI_DCOMP_PRESENT_SURFACE) {
        const matrix=[];
        if (arg) {
          if (!reply) return 0xc000000d;
          const value=new DataView(new ArrayBuffer(4));
          for (let i=0;i<6;i++) {
            value.setUint32(0,Number(core.gather(reply,BigInt(i*4),4)),true);
            matrix.push(value.getFloat32(0,true));
          }
          if (!matrix.every(Number.isFinite)) return 0xc000000d;
        }
        return options.request?.({op:'compositionFrame',handle:hwnd>>>0,snapshot:arg>>>0,matrix})?.status ?? 0xc00000bb;
      }
      if (op===GUI_DCOMP_CREATE_SURFACE) {
        if (!reply || !options.request) return 0xc000000d;
        const {status,values}=options.request({op:RPC_COMPOSITION_SURFACE_CREATE,handle:arg>>>0,timeout:0});
        if (!status) core.scatter(reply,0n,8,BigInt(values[0]>>>0));
        return status;
      }
      if (op===GUI_CONDRV) return consoleIo(hwnd>>>0,arg>>>0,reply);
      if (op===GUI_CONSOLE_ATTACH) {
        if (!options.request) return 50;
        const {status,values}=options.request(arg===2 ? {op:'consoleAttach',target:hwnd>>>0} :
          {op:arg ? 'consoleAllocate' : 'consoleFree'});
        if (!status && arg)
          for (let i=0;i<4;i++) core.scatter(reply,BigInt(8*i),8,BigInt(values[i]>>>0));
        return status;
      }
      if (op===GUI_CONSOLE_OUTPUT) {
        const result=options.request?.({op:'consoleAccess',handle:arg>>>0,write:!!hwnd});
        if (reply && result && !result.status) core.scatter(reply,0n,4,BigInt(result.values[0]));
        return result?.status ?? 6;
      }
      if (op===GUI_FILE_FLUSH)
        return options.request?.({op:'fileFlush',handle:arg>>>0}).status ?? 6;
      if (op===GUI_FILE_SET_METADATA) {
        if (!options.request) return 50;
        try {
          const value=Number(core.gather(reply,0n,4));
          if (arg===1) {
            const path=guestString(core.gather(reply,8n,8),true);
            return options.request({op:'fileSetAttributes',path,attributes:value}).status;
          }
          if (arg===2) {
            const times={creationTime:core.gather(reply,8n,8),lastAccessTime:core.gather(reply,16n,8),
              lastWriteTime:core.gather(reply,24n,8)};
            return options.request({op:'fileSetTimes',handle:value,times}).status;
          }
          return 87;
        } catch { return 998; }
      }
      if (op===GUI_PRECISE_SYSTEM_TIME) {
        // Add the fractional relative ticks separately to keep FILETIME precision.
        const origin = Math.trunc(performance.timeOrigin);
        const ticks = arg===1 ? BigInt(Math.floor(uptime()*10000)) :
          116444736000000000n + BigInt(origin)*10000n +
          BigInt(Math.trunc((performance.timeOrigin-origin+performance.now())*10000));
        core.guestSpan(reply,0n,8n,2);
        core.scatter(reply,0n,8,ticks);
        return 1;
      }
      if (op===GUI_FILE_RANGE_LOCK) {
        if (!options.request || !reply) return 6;
        const start=BigInt.asUintN(64,core.gather(reply,0n,8));
        const length=BigInt.asUintN(64,core.gather(reply,8n,8));
        const flags=Number(core.gather(reply,16n,4));
        return options.request({op:'fileRangeLock',handle:arg>>>0,start,length,unlock:!!(flags&1),
          shared:!!(flags&2),wait:!!(flags&4)}).status;
      }
      if (op===GUI_FILE_HANDLE_STAT) {
        if (!options.request || !reply) return 6;
        const buffer=new SharedArrayBuffer(52);
        const {status}=options.request({op:'fileHandleStat',handle:arg>>>0,buffer});
        if (status) return status;
        const data=new DataView(buffer);
        try {
          for (let off=0;off<52;off+=4) core.guestSpan(reply,BigInt(off),4n,2);
          for (let off=0;off<52;off+=4) core.scatter(reply,BigInt(off),4,BigInt(data.getUint32(off,true)));
        } catch { return 998; }
        return 0;
      }
      if (op===GUI_FILE_FINAL_PATH) {
        if (!options.request) return 6;
        try {
          const output=core.gather(reply,0n,8);
          const capacity=Number(core.gather(reply,8n,4));
          const flags=Number(core.gather(reply,12n,4));
          const buffer=new SharedArrayBuffer(32767*2);
          const {status,values}=options.request({op:'fileFinalPath',handle:arg>>>0,opened:!!(flags&8),buffer});
          if (status) return status;
          const length=values[0], path=new Uint16Array(buffer);
          if (!Number.isInteger(length) || length<3 || length>path.length || path[1]!==58 || path[2]!==92)
            return 31;
          const skip=flags&4 ? 2 : 0;
          const prefix=skip ? [] : [92,92,63,92];
          const required=prefix.length+length-skip+1;
          if (capacity>=required) {
            const name=new Uint16Array(required);
            name.set(prefix);
            name.set(path.subarray(skip,length),prefix.length);
            const bytes=new Uint8Array(name.buffer);
            const chunks=[];
            for (let i=0;i<bytes.length;) {
              const size=Math.min(bytes.length-i,PAGE-Number((output+BigInt(i))%4096n));
              chunks.push([i,Number(core.guestSpan(output,BigInt(i),BigInt(size),2)),size]);
              i+=size;
            }
            for (const [offset,address,size] of chunks)
              new Uint8Array(core.memory.buffer,address,size).set(bytes.subarray(offset,offset+size));
          }
          core.scatter(reply,16n,4,BigInt(required));
          return 0;
        } catch { return 998; }
      }
      if (op===GUI_DISK_SPACE) {
        if (!options.request) return 50;
        const path=guestString(core.gather(reply,0n,8),true);
        const buffer=new SharedArrayBuffer(24);
        const {status}=options.request({op:'fileDiskSpace',path,buffer});
        if (!status) {
          const view=new DataView(buffer);
          for (let i=0;i<3;i++) core.scatter(reply,BigInt(8+i*8),8,view.getBigUint64(i*8,true));
        }
        return status;
      }
      if (op===GUI_SHELL_STAT) {
        if (arg===4 || arg===5 || arg===7) {
          const shellItem=arg===7;
          if (!options.request) return shellItem ? 0x80004001 : 0x80070032;
          const extended=arg!==4;
          const path=guestString(extended ? core.gather(reply,0n,8) : reply,true);
          const output=extended ? core.gather(reply,8n,8) : 0n;
          const buffer=extended ? new SharedArrayBuffer(32) : undefined;
          const response=options.request(shellItem ? {op:'guestStat',path,classify:true,buffer} :
            {op:'fileAttributes',path,buffer});
          let result=response.status;
          if (shellItem && !(result&0x80000000)) {
            // Direct run() providers may return only the original classifier.
            if (result!==0 && result!==1) return 0x80004005;
            result=response.values?.[0] || (result ? 0x80 : 0x10);
          }
          if (extended && !(result & 0x80000000)) {
            const fields=new DataView(buffer);
            core.scatter(output,0n,4,BigInt(result));
            for (let index=0;index<3;++index)
              core.scatter(output,BigInt(4+index*8),8,fields.getBigUint64(index*8,true));
            core.scatter(output,28n,4,BigInt(fields.getUint32(28,true)));
            core.scatter(output,32n,4,BigInt(fields.getUint32(24,true)));
          }
          return result;
        }
        if (arg===3) {
          const path=guestString(reply,true,4);
          if (!options.request || !/^[A-Z]:\\$/.test(path)) return 0; // DRIVE_UNKNOWN
          return options.request({op:'guestStat',path,driveType:true}).status;
        }
        if (!options.request) return 0x80004001; // E_NOTIMPL
        if (arg===6) {
          const path=guestString(reply,true,260);
          return options.request({op:'guestStat',path,securityZone:true}).status;
        }
        if (arg>2) return 0x80070057;
        const path=guestString(reply,true,260);
        return options.request(arg===2 ? {op:'guestStat',path,temporary:true} :
          arg===1 ? {op:'guestStat',path,classify:true} : {op:'guestStat',path}).status;
      }
      if (op===GUI_GUEST_MESSAGE) {
        if (!reply) return arg>=GUEST_MESSAGE_POST ? 87 : 0;
        if (!options.request) {
          if (arg>=GUEST_MESSAGE_POST) return 50;
          if (!options.surface || hwnd || core.gather(reply,0n,4) || core.gather(reply,4n,4)!==0xffffffffn) return 0;
          const response=options.surface.call(0,arg===GUEST_MESSAGE_GET ? GUI_GET_MESSAGE : GUI_PEEK_MESSAGE,
            Number(core.gather(reply,8n,4)));
          if (response.status) return 0;
          for (let i=0;i<9;i++) core.scatter(reply,BigInt(i*4),4,
            BigInt(i<4 ? response.values[i]>>>0 : i===5 && (response.values[3]|0)<0 ? 0xffffffff : 0));
          return 1;
        }
        const word=i=>Number(core.gather(reply,BigInt(4*i),4))>>>0;
        if (arg===GUEST_MESSAGE_REPLY)
          return options.request({op:'replyGuestWindow',value:BigInt(word(0)) | BigInt(word(1))<<32n}).status;
        if (arg===GUEST_MESSAGE_SEND || arg===GUEST_MESSAGE_RESULT) {
          const response=options.request(arg===GUEST_MESSAGE_SEND ?
            {op:'sendGuestWindow',hwnd:hwnd>>>0,message:word(0),wparam:BigInt(word(1)) | BigInt(word(2))<<32n,
             lparam:BigInt(word(3)) | BigInt(word(4))<<32n,timeout:word(5)} : {op:'guestWindowResult'});
          if (!response.status)
            for (let i=0;i<2;i++) core.scatter(reply,BigInt(i*4),4,BigInt(response.values[i]>>>0));
          return response.status;
        }
        if (arg===GUEST_MESSAGE_POST || arg===GUEST_MESSAGE_NOTIFY || arg===GUEST_MESSAGE_POST_THREAD) {
          const message={message:word(0),wparam:BigInt(word(1)) | BigInt(word(2))<<32n,
            lparam:BigInt(word(3)) | BigInt(word(4))<<32n};
          return options.request(arg===GUEST_MESSAGE_POST_THREAD ? {...message,op:'postGuestThreadMessage',targetTid:hwnd>>>0} :
            {...message,op:arg===GUEST_MESSAGE_POST ? 'postGuestMessage' : 'notifyGuestWindow',hwnd:hwnd>>>0}).status;
        }
        if (arg===GUEST_MESSAGE_SET_TIMER || arg===GUEST_MESSAGE_KILL_TIMER) {
          const result=options.request({op:'guestTimer',hwnd:hwnd>>>0,set:arg===GUEST_MESSAGE_SET_TIMER,
            id:BigInt(word(0)) | BigInt(word(1))<<32n,rate:word(2),callback:BigInt(word(3)) | BigInt(word(4))<<32n});
          if (!result.status && arg===GUEST_MESSAGE_SET_TIMER)
            for (let i=0;i<2;i++) core.scatter(reply,BigInt(i*4),4,BigInt(result.values[i]>>>0));
          return result.status;
        }
        // A thread can have only one synchronous message read in flight.
        messageReply ??= new Uint32Array(new SharedArrayBuffer(64));
        const response=options.request({op:'readGuestMessage',hwnd:hwnd>>>0,wait:arg===GUEST_MESSAGE_GET,
          first:word(0),last:word(1),flags:word(2),buffer:messageReply.buffer});
        if (response.status===1400) return response.status;
        if (response.status && response.status!==2 && response.status!==3 && response.status!==4 && response.status!==5 &&
            response.status!==6 && response.status!==7) return 0;
        for (let i=0;i<(response.status===7 ? 16 : 9);i++) core.scatter(reply,BigInt(i*4),4,BigInt(messageReply[i]));
        return response.status || 1;
      }
      if (op===GUI_SCREEN_DIMENSION) {
        if (!options.screenSize || hwnd) return 0;
        if (arg===SCREEN_DIMENSION_GENERATION)
          return options.screenSize.length>1 ? Number(BigInt.asUintN(32,Atomics.load(options.screenSize,1))) : 1;
        const work=arg===SCREEN_DIMENSION_WORK;
        const packed=BigInt.asUintN(64,Atomics.load(options.screenSize,work && options.screenSize.length>2 ? 2 : 0));
        const width=packed&0xffffffffn, height=packed>>32n;
        if (arg===SCREEN_DIMENSION_WIDTH) return Number(width);
        if (arg===SCREEN_DIMENSION_HEIGHT) return Number(height);
        if ((!work && arg!==SCREEN_DIMENSION_SNAPSHOT) || !reply || !width || !height) return 0;
        core.scatter(reply,0n,4,width);
        core.scatter(reply,4n,4,height);
        return 1;
      }
      if (op===GUI_MENU_ITEM_STATE) {
        if (hwnd) options.surface?.menuState(reply,0,readMenu(reply,main32 ? 4 : 8),hwnd>>>0);
        else if ((arg>>>0)===0x80000000) options.surface?.menuState(reply,0,readMenu(reply,main32 ? 4 : 8,true));
        else options.surface?.menuState(reply,arg);
        return 1;
      }
      if (op===GUI_ICON_DESTROY) {
        if (!options.request || !core.guestCanRead(reply,8n)) return 0;
        const key=[0n,4n].map(offset=>Number(core.gather(reply,offset,4))>>>0).join('/');
        return options.request({op:'destroyIcon',handle:key}).values[0];
      }
      if (op===GUI_TRAY_NOTIFY || op===GUI_TRACK_POPUP || op===GUI_ICON_RESOURCE || op===GUI_CLASS_ICON) {
        const word=i=>new DataView(core.memory.buffer).getUint32(Number(core.guestSpan(reply,BigInt(i*4),4n,1)),true);
        if (op===GUI_CLASS_ICON) return options.request({op:'classIcon',atom:arg,
          small:[word(0),word(1)].join('/'),large:[word(2),word(3)].join('/')}).values[0];
        if (op===GUI_ICON_RESOURCE) {
          const size=word(4), address=(BigInt(word(3))<<32n)|BigInt(word(2));
          if (!size || !core.guestCanRead(address,BigInt(size))) return 0;
          let ico;
          try { ico=new Uint8Array(22+size); } catch { return 0; }
          const view=new DataView(ico.buffer);
          view.setUint16(2,1,true);view.setUint16(4,1,true);view.setUint32(6,word(5),true);
          view.setUint32(10,word(6),true);view.setUint32(14,size,true);view.setUint32(18,22,true);
          copyGuestBytes(address,ico.subarray(22));
          return options.request({op:'iconImage',handle:[word(0),word(1)].join('/'),ico,owned:!!arg}).values[0];
        }
        if (op===GUI_TRAY_NOTIFY) return options.request({op:'tray',action:arg,hwnd,id:word(0),
          flags:word(1),callback:word(2),version:word(3),handle:[word(4),word(5)].join('/'),tip:guestString(reply+24n,true)}).values[0];
        const menu=BigInt(word(0)) | (BigInt(word(1))<<32n);
        return options.request({op:'popup',hwnd,handle:menu,items:readMenu(menu,arg),flags:word(2),x:word(3)|0,y:word(4)|0}).values[0];
      }
      if(op===GUI_DIALOG_CONTROL && options.surface) {
        const fields=Array.from({length:7},(_,i)=>{
          const p=core.guestSpan(BigInt(arg>>>0),BigInt(4*i),4n,1);
          return new DataView(core.memory.buffer).getInt32(Number(p),true);
        });
        const [x,y,w,h,kind,id,label]=fields;
        options.surface.control(hwnd,{x,y,w,h,button:!!(kind&1),edit:!!(kind&2),disabled:!!(kind&4),
          hidden:!!(kind&8),checkbox:!!(kind&16),checked:!!(kind&32),border:!!(kind&64),
          readOnly:!!(kind&128),primary:!!(kind&256),id,text:label ? guestString(BigInt(label>>>0),true) : ''});
        return 1;
      }
      if (op===GUI_KEYBOARD_STATE && arg!==0) {
        if (!options.request) return 0xc00000bb;
        if (arg>=GUEST_ASYNC_KEYBOARD_BASE && arg<GUEST_ASYNC_KEYBOARD_BASE+256) {
          const info=options.request({op:'getAsyncKeyboardState',key:arg-GUEST_ASYNC_KEYBOARD_BASE});
          return info.status || (info.values[0]&0xc0);
        }
        if (arg>=1 && arg<=256) {
          const info=options.request({op:'getKeyboardState',key:arg-1});
          return info.status || (info.values[0]&0x81);
        }
        if (arg===GUEST_SET_KEYBOARD_SNAPSHOT) {
          if (!core.guestCanRead(reply,256n)) return 0xc0000005;
          const bytes=new Uint8Array(256);
          copyGuestBytes(reply,bytes);
          return options.request({op:'setKeyboardState',bytes}).status;
        }
        if (arg!==GUEST_KEYBOARD_SNAPSHOT) return 0xc000000d;
        if (!core.guestCanWrite(reply,256n)) return 0xc0000005;
        const buffer=new SharedArrayBuffer(256);
        const info=options.request({op:'getKeyboardState',buffer});
        if (info.status) return info.status;
        for (let i=0;i<256;) {
          const n=Math.min(256-i,PAGE-Number((reply+BigInt(i))%BigInt(PAGE)));
          const at=core.guestSpan(reply,BigInt(i),BigInt(n),2);
          new Uint8Array(core.memory.buffer,Number(at),n).set(new Uint8Array(buffer,i,n));
          i+=n;
        }
        return 0;
      }
      if(options.keyState && op===GUI_KEYBOARD_STATE) {
        for(let i=0;i<256;) {
          const n=Math.min(256-i,4096-Number((reply+BigInt(i))%4096n));
          const at=core.guestSpan(reply,BigInt(i),BigInt(n),2);
          new Uint8Array(core.memory.buffer,Number(at),n).set(options.keyState.subarray(i,i+n));
          i+=n;
        }
        return 1;
      }
      if (!options.surface) return 0;
      if (op===GUI_WINDOW_POSITION) {
        const length=arg===WINDOW_POSITION_VALIDATE_FRAME || arg===WINDOW_POSITION_COMMIT_FRAME ? 8 : 4;
        if (!options.surface.positionWindow || !core.guestCanRead(reply,BigInt(length*4))) return 0;
        try {
          for (let i=0;i<4;i++) core.guestSpan(reply,BigInt(i*4),4n,2);
        } catch { return 0; }
        const position=Array.from({length},(_,i)=>Number(core.gather(reply,BigInt(i*4),4))|0);
        const response=options.surface.positionWindow(hwnd,arg,position);
        if (response.status) return 0;
        for (let i=0;i<4;i++) core.scatter(reply,BigInt(i*4),4,BigInt(response.values[i]));
        return 1;
      }
      if (op===GUI_DWM_EXTEND_FRAME) {
        if (!reply) return 0;
        const margins=Array.from({length:4},(_,i)=>Number(core.gather(reply,BigInt(4*i),4))|0);
        return !options.surface.call(hwnd,op,0,margins).status ? 1 : 0;
      }
      const response=options.surface.call(hwnd,op,arg);
      if (response.status) return 0;
      if (op===GUI_CURSOR_POSITION && reply) {
        core.scatter(reply,0n,4,BigInt(response.values[0]>>>0));
        core.scatter(reply,4n,4,BigInt(response.values[1]>>>0));
        if (arg===1) {
          core.scatter(reply,8n,4,BigInt(response.values[2]>>>0));
          core.scatter(reply,12n,4,BigInt(response.values[3]>>>0));
        }
        return 1;
      }
      if (reply) for (let i=0;i<4;i++) {
        const ptr=core.guestSpan(reply,BigInt(i*4),4n,2);
        new DataView(core.memory.buffer).setUint32(Number(ptr),response.values[i],true);
      }
      return 1;
    },
    compositionCommit(records,count,snapshot) {
      const native=snapshot ? new DataView(core.memory.buffer,Number(snapshot),count*16) : null;
      if (!options.surface?.commitComposition || count<=0 || count>DCOMP_MAX_RECORDS+DCOMP_MAX_PIXEL_SLOTS) return 0;
      let commands=0,pixelSlots=0;
      const layers=[];
      let item,pendingClip=null,pendingMatrix=null,filterDepth=0;
      const scopes=[];
      const float=new DataView(new ArrayBuffer(4));
      function readFloat(value) {
        float.setUint32(0,value,true);
        return float.getFloat32(0,true);
      }
      function copyPixels(start,bytes) {
        const pixels=new Uint8Array(bytes);
        if (native) pixels.set(new Uint8Array(native.buffer,native.byteOffset+Number(start),bytes));
        else for (let off=0;off<bytes;) {
          const chunk=Math.min(bytes-off,4096-Number((records+start+BigInt(off))%4096n));
          const ptr=core.guestSpan(records,start+BigInt(off),BigInt(chunk),1);
          pixels.set(new Uint8Array(core.memory.buffer,Number(ptr),chunk),off);
          off+=chunk;
        }
        return pixels;
      }
      for (let i=0;i<count;++i) {
        if (++commands>DCOMP_MAX_RECORDS) return 0;
        const base=16*i;
        const read=(at)=>native ? native.getUint32(base+at,true) : Number(core.gather(records,BigInt(base+at),4));
        const handle=read(0);
        const kind=read(12);
        if (kind>DCOMP_SOURCE_SURFACE || (pendingClip && kind!==pendingClip.next) ||
            (pendingMatrix && kind!==(pendingMatrix.length===2 ? DCOMP_MATRIX_ROW_TWO : DCOMP_MATRIX_ROW_THREE))) return 0;
        if (kind>=DCOMP_BEGIN_TRANSLATION && kind<=DCOMP_MATRIX_ROW_THREE) {
          const x=readFloat(read(4)), y=readFloat(read(8));
          if (handle || !item || !Number.isFinite(x) || !Number.isFinite(y)) return 0;
          if (kind===DCOMP_BEGIN_TRANSLATION) {
            item.visuals.push({matrix:[1,0,0,1,x,y]});
            scopes.push(DCOMP_END_TRANSFORM);
          } else if (kind===DCOMP_BEGIN_MATRIX) pendingMatrix=[x,y];
          else if (!pendingMatrix) return 0;
          else {
            pendingMatrix.push(x,y);
            if (kind===DCOMP_MATRIX_ROW_THREE) {
              item.visuals.push({matrix:pendingMatrix});
              scopes.push(DCOMP_END_TRANSFORM);
              pendingMatrix=null;
            }
          }
        } else if (kind===DCOMP_BEGIN_INTERPOLATION || kind===DCOMP_BEGIN_BORDER) {
          const mode=readFloat(read(4));
          if (handle || !item || (mode!==0 && mode!==1)) return 0;
          const border=kind===DCOMP_BEGIN_BORDER;
          scopes.push(border ? DCOMP_END_BORDER : DCOMP_END_INTERPOLATION);
          item.visuals.push(border ? {border:mode} : {interpolation:mode});
        } else if (kind===DCOMP_BEGIN_OPACITY) {
          const opacity=readFloat(read(4)), opacityMode=readFloat(read(8));
          if (handle || !item || !Number.isFinite(opacity) || opacity<0 || opacity>1 ||
              ![0,1,2].includes(opacityMode) || filterDepth>=16) return 0;
          scopes.push(DCOMP_END_OPACITY);
          ++filterDepth;
          item.visuals.push({opacity,opacityMode});
        } else if (kind===DCOMP_BEGIN_BLUR) {
          const blur=readFloat(read(4));
          if (handle || !item || !Number.isFinite(blur) || blur<=0 || blur>250 || filterDepth>=16) return 0;
          scopes.push(DCOMP_END_BLUR);
          ++filterDepth;
          item.visuals.push({blur});
        } else if (kind===DCOMP_BEGIN_CLIP || kind===DCOMP_BEGIN_ROUNDED_CLIP) {
          const left=readFloat(read(4)), top=readFloat(read(8));
          if (handle || !item || !Number.isFinite(left) || !Number.isFinite(top) || filterDepth>=16) return 0;
          pendingClip={bounds:{left,top},radii:kind===DCOMP_BEGIN_ROUNDED_CLIP ? [] : null,next:DCOMP_CLIP_BOUNDS};
        } else if (kind===DCOMP_CLIP_BOUNDS) {
          const right=readFloat(read(4)), bottom=readFloat(read(8));
          if (handle || !pendingClip || !Number.isFinite(right) || !Number.isFinite(bottom)) return 0;
          pendingClip.bounds.right=right;
          pendingClip.bounds.bottom=bottom;
          if (pendingClip.radii) pendingClip.next=DCOMP_CLIP_RADIUS_TL;
          else {
            item.visuals.push({clip:pendingClip.bounds});
            scopes.push(DCOMP_END_CLIP);
            ++filterDepth;
            pendingClip=null;
          }
        } else if (kind>=DCOMP_CLIP_RADIUS_TL && kind<=DCOMP_CLIP_RADIUS_BL) {
          const rx=readFloat(read(4)), ry=readFloat(read(8));
          if (handle || !pendingClip?.radii || !Number.isFinite(rx) || !Number.isFinite(ry) ||
              rx<0 || ry<0 || rx>2097152 || ry>2097152) return 0;
          pendingClip.radii.push([rx,ry]);
          ++pendingClip.next;
          if (kind===DCOMP_CLIP_RADIUS_BL) {
            item.visuals.push({clip:{...pendingClip.bounds,radii:pendingClip.radii}});
            scopes.push(DCOMP_END_CLIP);
            ++filterDepth;
            pendingClip=null;
          }
        } else if (kind===DCOMP_END_BLUR || kind===DCOMP_END_CLIP ||
                   kind===DCOMP_END_TRANSFORM || kind===DCOMP_END_OPACITY ||
                   kind===DCOMP_END_INTERPOLATION || kind===DCOMP_END_BORDER) {
          if (handle || !item || scopes.pop()!==kind) return 0;
          if (kind!==DCOMP_END_TRANSFORM && kind!==DCOMP_END_INTERPOLATION && kind!==DCOMP_END_BORDER) --filterDepth;
          item.visuals.push(kind===DCOMP_END_BLUR ? {endBlur:true} :
                           kind===DCOMP_END_CLIP ? {endClip:true} :
                           kind===DCOMP_END_TRANSFORM ? {endTransform:true} :
                           kind===DCOMP_END_OPACITY ? {endOpacity:true} :
                           kind===DCOMP_END_BORDER ? {endBorder:true} : {endInterpolation:true});
        } else if (kind===DCOMP_SOURCE_RASTER || kind===DCOMP_SOURCE_EFFECT) {
          const width=handle, height=readFloat(read(4)), opaque=readFloat(read(8));
          if (!item || !width || width>DCOMP_INLINE_RASTER_MAX_EDGE || !Number.isInteger(height) ||
              height<1 || height>DCOMP_INLINE_RASTER_MAX_EDGE || (opaque!==0 && opaque!==1)) return 0;
          const bytes=width*height*4, slots=Math.ceil(bytes/16);
          if (i+slots>=count || (pixelSlots+=slots)>DCOMP_MAX_PIXEL_SLOTS) return 0;
          const bgra=copyPixels(BigInt((i+1)*16),bytes);
          const raster={width,height,opaque:!!opaque,bgra};
          item.visuals.push({raster});
          i+=slots;
          if (kind===DCOMP_SOURCE_EFFECT) {
            if (i+1>=count) return 0;
            // Every attachment is bounded by the same budget as inline pixels.
            const take=n=>{
              if (i+n>=count || (pixelSlots+=n)>DCOMP_MAX_PIXEL_SLOTS) return null;
              const view=native ? new DataView(native.buffer,native.byteOffset+(i+1)*16,n*16) :
                new DataView(copyPixels(BigInt((i+1)*16),n*16).buffer);
              i+=n;
              return view;
            };
            const header=take(1);
            if (!header) return 0;
            const length=header.getUint32(0,true), sources=header.getFloat32(4,true), colors=header.getFloat32(8,true);
            if (!length || length>65536 || !Number.isInteger(sources) || sources<1 || sources>8 ||
                !Number.isInteger(colors) || colors<0 || colors>64) return 0;
            const bytes=take(Math.ceil(length/16));
            if (!bytes) return 0;
            const effect={program:new Uint8Array(bytes.buffer,bytes.byteOffset,length).slice(),colors:[],inputs:[]};
            for (let n=0;n<colors;n++) {
              const prop=take(2);
              if (!prop || prop.getUint32(0,true)>=32) return 0;
              effect.colors[prop.getUint32(0,true)]=Array.from({length:4},(_,j)=>prop.getFloat32(16+j*4,true));
            }
            for (let n=0;n<sources;n++) {
              const input=take(1);
              if (!input) return 0;
              const type=input.getUint32(12,true);
              if (type===9) { effect.inputs.push({backdrop:true}); continue; }
              const w=input.getUint32(0,true), h=input.getFloat32(4,true);
              if ((type!==28 && type!==87) || !w || w>DCOMP_INLINE_RASTER_MAX_EDGE ||
                  !Number.isInteger(h) || h<1 || h>DCOMP_INLINE_RASTER_MAX_EDGE) return 0;
              const pixels=take(Math.ceil(w*h/4));
              if (!pixels) return 0;
              effect.inputs.push({width:w,height:h,bgra:new Uint8Array(pixels.buffer,pixels.byteOffset,w*h*4).slice()});
            }
            raster.effect=effect;
          }
        } else if (kind===DCOMP_SOURCE_COVERAGE) {
          const width=handle,height=readFloat(read(4));
          if (!item || i+3>=count || !width || width>DCOMP_INLINE_RASTER_MAX_EDGE ||
              !Number.isInteger(height) || height<1 || height>DCOMP_INLINE_RASTER_MAX_EDGE) return 0;
          const color=Array.from({length:4},(_,j)=>readFloat(read(16+j*4)));
          const sw=read(32),sh=read(36),lt=read(40),rb=read(44);
          const insets=[lt&65535,lt>>>16,rb&65535,rb>>>16];
          const slots=2+Math.ceil(sw*sh/16);
          if (!color.every(c=>c>=0 && c<=1) || !sw || !sh || sw>width || sh>height ||
              insets[0]+insets[2]>=sw || insets[1]+insets[3]>=sh || i+slots>=count ||
              (pixelSlots+=Math.max(slots,Math.ceil(width*height/4)))>DCOMP_MAX_PIXEL_SLOTS) return 0;
          const coverage=copyPixels(BigInt(base+48),sw*sh);
          item.visuals.push({raster:{width,height,coverage,sw,sh,insets,color}});
          i+=slots;
        } else if (kind===DCOMP_SOURCE_PATH) {
          const width=Math.ceil(readFloat(read(4))), height=Math.ceil(readFloat(read(8)));
          const slots=3+Math.ceil(handle/16);
          if (!item || !handle || handle%8 || handle>65536 || i+slots>=count ||
              !(width>0 && width<=DCOMP_INLINE_RASTER_MAX_EDGE && height>0 && height<=DCOMP_INLINE_RASTER_MAX_EDGE) ||
              (pixelSlots+=slots+Math.ceil(width*height/4))>DCOMP_MAX_PIXEL_SLOTS) return 0;
          const color=Array.from({length:4},(_,j)=>readFloat(read(16+j*4)));
          const matrix=Array.from({length:6},(_,j)=>readFloat(read(32+j*4)));
          const path=new Uint32Array(copyPixels(BigInt(base+64),handle).buffer);
          const raster={width,height,color,matrix,path};
          // The projection can attach a vector mask to a visual surface.
          const clipBytes=native ? 0 : read(56);
          if (clipBytes) {
            const extra=4+Math.ceil(clipBytes/16), start=16*(slots+1);
            if (clipBytes%8 || clipBytes>65536 || i+slots+extra>=count ||
                (pixelSlots+=extra)>DCOMP_MAX_PIXEL_SLOTS) return 0;
            const clipMatrix=Array.from({length:6},(_,j)=>readFloat(read(start+j*4)));
            const sigma=readFloat(read(60));
            if (!clipMatrix.every(Number.isFinite) || !(sigma>=0 && sigma<=250)) return 0;
            const extent=[readFloat(read(start+32)),readFloat(read(start+36))];
            const insets=Array.from({length:4},(_,j)=>readFloat(read(start+48+j*4)));
            if (!extent.every(v=>v>0 && v<=DCOMP_INLINE_RASTER_MAX_EDGE) ||
                !insets.every(v=>v>=0 && v<=DCOMP_INLINE_RASTER_MAX_EDGE) ||
                (pixelSlots+=Math.ceil(Math.ceil(extent[0])*Math.ceil(extent[1])/4))>DCOMP_MAX_PIXEL_SLOTS) return 0;
            raster.mask={matrix:clipMatrix,path:new Uint32Array(copyPixels(BigInt(base+start+64),clipBytes).buffer),
              sigma,extent,insets};
            i+=extra;
          }
          if (matrix.every(Number.isFinite) && color.every(v=>v>=0 && v<=1))
            item.visuals.push({raster});
          i+=slots;
        } else if (kind===DCOMP_SOURCE_SURFACE) {
          if (!options.testGraphicsSnapshots || !item || !handle || read(4) || read(8)) return 0;
          item.visuals.push({surfaceHandle:handle});
        } else if (kind===DCOMP_SOURCE_BROWSER_SNAPSHOT) {
          if (!options.testGraphicsSnapshots || !item || !handle || read(4) || read(8)) return 0;
          item.visuals.push({snapshot:handle});
        } else if (kind===DCOMP_SOURCE_HWND || kind===DCOMP_SOURCE_SHARE) {
          if (!handle) return 0;
          const x=readFloat(read(4)), y=readFloat(read(8));
          if (!item || !Number.isFinite(x) || !Number.isFinite(y)) return 0;
          item.visuals.push(kind===DCOMP_SOURCE_SHARE ? {share:handle,x,y} : {hwnd:handle,x,y});
        } else {
          if (!handle || scopes.length) return 0;
          item=kind===DCOMP_TARGET_SHARE ? {share:handle,visuals:[]}
                                        : {hwnd:handle,plane:kind,visuals:[]};
          layers.push(item);
        }
      }
      return !pendingClip && !pendingMatrix && !scopes.length && !options.surface.commitComposition(layers).status ? 1 : 0;
    },
    surfacePresent(hwnd,va,size) {
      hwnd>>>=0;
      const surface=options.surface;
      let expected=surface?.sizes.get(hwnd);
      let overlay=false;
      if (expected===undefined && surface?.call) {
        // Revalidate at presentation, independent of the earlier GetDC.
        const {status,values}=surface.call(hwnd,GUI_CLIENT_RECT,1);
        if (status || (values[2]&0x200000)) return;
        expected=values[0]*values[1]*4;
        overlay=!!(values[3]&0x80000000);
        if (overlay && size!==BigInt(expected)) return;
      }
      // Empty clients retain a placeholder DC until they have a size.
      if (expected===0) return;
      if (expected===undefined || size!==BigInt(expected)) throw Error('Invalid paint buffer');
      // A no-redirection HWND can host DirectComposition or just take input.
      // A GDI paint must not put an opaque backing over the visuals beneath it.
      if (surface.unredirected?.has(hwnd)) return;
      const pixels=new Uint8ClampedArray(Number(size));
      copyGuestBytes(va,pixels);
      options.surface.present(hwnd >>> 0,pixels,overlay);
    },
    consoleWrite(ptr, length) { write(new Uint8Array(core.memory.buffer, Number(ptr), length)); },
    loadLocaleNls() {
      if (!localeDataPath) return 0n;
      const file = readLibrary(localeDataPath);
      if (!file) return 0n;
      const {bytes} = file;
      const header = new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
      check(bytes.length >= 32 && [0,16,20,24,28].every(offset => {
        const field = header.getUint32(offset,true);
        return field >= 32 && field < bytes.length;
      }), 'Invalid Windows locale.nls header');
      return installNlsFile(bytes);
    },
    loadCodePageNls(codePage, size) {
      const entry=codePageNls(codePage);
      if (!entry) return 0n;
      new DataView(core.memory.buffer).setUint32(Number(size),entry.size,true);
      return entry.base;
    },
    dllAttachFailed(pc, code, unsupportedCsr = 0) {
      attachFailure = location(pc) + ' (Win32 error ' + code + ')';
      if (unsupportedCsr === 3) attachFailure +=
        '; initializer requested a Windows USER session (CsrClientConnectToServer), not yet supported by the guest';
    },
    callbackFault(event, callback, pc) {
      throw Error('Guest callback ' + location(callback) + ' stopped: ' + cpuName + ' event ' + event + ' at ' + location(pc));
    },
    fault(addr, access, status) {
      if ((status>>>0)===0xc00000fd)
        throw Object.assign(Error('Guest stack overflow at ' + location(core.pc())),{ntstatus:0xc00000fd});
      const stopped=deferred32.get(addr) ?? (directory32 && addr>=0xf000n && addr<=0xffffn &&
        withModules32(()=>deferred32.get(addr)));
      if (stopped && core.pc()===addr)
        throw Object.assign(Error(stopped),{ntstatus:0xc0000139});
      const entry = core.deferred_import_at?.(addr);
      if (entry) {
        const ptr = core.guestSpan(entry,0n,32n,1);
        throw missingExport(...new BigUint64Array(core.memory.buffer,Number(ptr),4));
      }
      const fault = Error('Guest access violation at 0x' + addr.toString(16) + ' (access ' + access + ') at ' + location(core.pc()));
      fault.ntstatus = 0xc0000005;
      throw fault;
    }
  }}).exports;
  if (options.jit && core.jitSlots) core.jitTable.grow(core.jitSlots());
  options.execution?.attach(core);
  options.timing?.bindCycles(core.threadCycles);
  let imageFile;
  function initImage(base,entry,path,reserve=0n,commit=0n) {
    // Let AMD64 startup paths collect more executions before compiling.
    // This avoids building many short-lived modules during script and
    // shader compilation. Keep the earlier warm-up for WoW64 loops.
    if (options.jit) core.setSharedJitThreshold?.(isI386(file) ? 32768 : 131072);
    const status=core.init(base,base+BigInt(entry),options.pid ?? 32,options.tid ?? 36,reserve,commit);
    if (status) {
      const error=Error('Could not allocate the guest startup stack');
      error.ntstatus=status>>>0;
      throw error;
    }
    const commandLine=options.commandLine ?? (/\s/.test(path) ? `"${path}"` : path);
    wide(core.commandBuffer(commandLine.length+1),commandLine,commandLine.length+1);
    if (options.cwd !== undefined) wide(core.cwdBuffer(), options.cwd, 260);
  }
  // i386 modules share Wine's address space, but can only import other
  // PE32 images. Keep their entry points, handles and exports separate.
  const modules32=new Map(), handles32=new Map(), order32=[];
  // Like Wine's allocate_stub, delay failure for recognized Windows functions
  // on otherwise unused paths. The first 64 KiB are unavailable to PE images.
  // These are IAT entries only, never exports visible to GetProcAddress.
  const deferred32=new Map();
  let main32, loading32, deferredByName32;
  const basename32=path=>path.split(/[\\/]/).at(-1).toLowerCase();
  // Use the v6 namespace supplied by the host when available. Hash entries
  // identify the contract up to the final revision and can override the
  // provider for a specific importer. Workers inherit the decoded map.
  let contracts32=options.thread?.wow64?.contracts;
  function guestContracts32() {
    if (!contracts32 && options.apiSetSchema) {
      const bytes=prepareApiSetSchema(options.apiSetSchema),view=new DataView(bytes.buffer,bytes.byteOffset,bytes.length);
      const u32=p=>view.getUint32(p,true),decoder=new TextDecoder('utf-16le',{ignoreBOM:true});
      const text=(p,length=u32(p+4))=>decoder.decode(bytes.subarray(u32(p),u32(p)+length)).toLowerCase();
      contracts32=new Map();
      for (let i=0;i<u32(12);i++) {
        const e=u32(16)+24*i,values=new Map();
        for (let j=0;j<u32(e+20);j++) {
          const v=u32(e+16)+20*j;
          values.set(text(v+4),text(v+12));
        }
        contracts32.set(text(e+4,u32(e+12)),{name:text(e+4),values});
      }
    }
    return contracts32;
  }
  // Mirror Wine's get_apiset_entry and ApiSetQueryApiSetPresenceEx.
  // A hash-prefix match resolves imports. Only the extended query checks
  // the final version and distinguishes an empty host from a missing entry.
  function queryContract32(buffer,units,extended) {
    const contracts=guestContracts32();
    if (!contracts) return 0; // Delegate to the native Wine namespace.
    const name=readGuestWideText(BigInt(buffer),units).toLowerCase();
    if (extended && (name.includes('.') || !/^(api|ext)-./.test(name))) return 4;
    const stem=name.split('.',1)[0];
    const entry=contracts.get(stem.slice(0,stem.lastIndexOf('-')));
    if (!entry || (extended && name!==entry.name)) return 1;
    return entry.values.get('') ? 3 : 2;
  }
  function apiTarget32(path,importer) {
    if (!/^(?:api|ext)-[^\\/:]+-\d+(?:\.dll)?$/i.test(path)) return path;
    const key=path.toLowerCase().replace(/-\d+(?:\.dll)?$/,'');
    const hosts=guestContracts32()?.get(key)?.values;
    const target=hosts ? hosts.get(basename32(importer ?? '')) ?? hosts.get('') :
      options.getI386Imports?.().apiSets?.get(key);
    if (!target || /[\\/:]/.test(target)) return path;
    // The PE32 front ends combine the corresponding Win32 and Wine
    // implementations. Never load the AMD64 provider for a PE32 contract.
    if (target==='kernelbase.dll') {
      if (/^api-ms-win-core-commandlinetoargv-/.test(key)) return 'shell32.dll';
      return /^api-ms-win-(?:core-registry|eventing-provider|security-base)-/.test(key) ? 'advapi32.dll' : 'kernel32.dll';
    }
    if (target==='sechost.dll') return 'advapi32.dll';
    if (target==='ucrtbase.dll') return 'msvcrt.dll';
    return target;
  }
  function library32(path,importer,load,tableImport=false) {
    if (!path) return;
    path=apiTarget32(path,importer);
    let name=basename32(path);
    if (!name.includes('.')) { name+='.dll'; path+='.dll'; }
    const present=modules32.get(name);
    if (present && !forgetReleased32(present)) return present;
    if (!load) return;
    // Apply the system search to imports too. The file broker resolves
    // the logical directory using the calling thread's redirection state.
    if (loading32?.system && !/[\\/:]/.test(path)) path='C:\\Windows\\System32\\'+path;
    const file=readLibrary(path,importer,true,loading32?.searchFlags,loading32?.altered,tableImport,true);
    try {
      if (file && core.systemImagesOnly() && !file.bundled && file.bytes!==options.libraries?.['i386-'+name]) return;
      const bytes=file?.bytes ?? options.libraries?.['i386-'+name];
      if (!(bytes instanceof Uint8Array)) return;
      const actual=file?.path && /[\\/]/.test(file.path) ? file.path : 'C:\\Windows\\SysWOW64\\'+name;
      const info=loadI386(bytes,actual,true,bytes===options.libraries?.['i386-'+name] || file?.path===name,file?.source);
      if (file?.d3dxSurface) info.d3dxSurface=true;
      return info;
    } finally { file?.source?.close(); }
  }
  // A PE forwarder points inside the export directory. Do not resolve
  // unused exports at load time: a facade can expose hundreds of targets.
  // Keep the resolved DLL in the forwarder's dependency graph, including
  // when GetProcAddress (rather than an IAT) triggers the first lookup.
  function export32(mod,symbol) {
    let value=mod?.exports.get(symbol);
    if (typeof value!=='string') return value;
    const seen=new Set();
    while (typeof value==='string') {
      if (seen.has(value) || seen.size>=32) return;
      seen.add(value);
      const dot=value.lastIndexOf('.');
      if (dot<=0 || dot===value.length-1 || /[\\/:]/.test(value)) return;
      const name=value.slice(0,dot),target=value.slice(dot+1);
      if (target[0]==='#' && (!/^#\d+$/.test(target) || +target.slice(1)>65535)) return;
      const next=library32(name,mod.path,true);
      if (!next) return;
      if (next!==mod && !mod.dependencies.includes(next)) {
        mod.dependencies.push(next);
        dirty32=true;
        if (loading32) (loading32.links??=[]).push([mod,next]);
      }
      mod=next;
      value=mod.exports.get(target[0]==='#' ? +target.slice(1) : target);
    }
    return value;
  }
  function rollbackLoad32() {
    for (const [mod,target] of loading32.links ?? []) {
      const index=mod.dependencies.indexOf(target);
      if (index>=0) mod.dependencies.splice(index,1);
    }
    for (const va of loading32.images.reverse()) {
      const mapped=handles32.get(Number(va));
      if (mapped) release32(mapped);
      else core.release_mapped_image(va);
    }
  }
  function dependencies32(mod,seen=new Set()) {
    if (mod && !seen.has(mod)) {
      seen.add(mod);
      for (const dep of mod.dependencies) dependencies32(dep,seen);
    }
    return seen;
  }
  // Worker snapshots alone miss modules loaded after thread creation. Store
  // one directory per PE32 process. The lock covers a single loader operation,
  // never an application callback. Readers import new records only when the
  // graph changes. Reference counts and attach flags are updated in place.
  const pending32=1, attached32=2, silent32=4;
  let directory32=options.thread?.wow64?.directory, revision32=0, dirty32=false;
  // Header words are lock, revision, main base, count, last module id,
  // and trailing deferred-error byte length. A record holds base, id, refs,
  // flags, metadata size and dependency count before the dependency handles
  // and UTF-8 metadata. Reusing a base never reuses an unloaded module's id.
  const records32=new WeakMap();
  function shareModules32() {
    if (!directory32) {
      const buffer=SharedArrayBuffer.prototype.grow
        ? new SharedArrayBuffer(65536,{maxByteLength:0x10000000})
        : new SharedArrayBuffer(16*1024*1024);
      directory32=new Int32Array(buffer,0,6);
      publishModules32();
    }
    return {directory:directory32,contracts:guestContracts32()};
  }
  function publishModules32() {
    const header=directory32,buffer=header.buffer,encoder=new TextEncoder();
    const encode=data=>encoder.encode(JSON.stringify(data));
    const errors=deferred32.size ? encode([...deferred32.values()]) : null;
    let words=header.length;
    const entries=order32.map(m=>{
      let data=records32.get(m);
      if (!data) {
        const exports=Array.from(m.exports,([k,v])=>[k,typeof v==='bigint' ? Number(v) : v]);
        const tls=m.tls && [[...m.tls.directory],m.tls.callbacks];
        const bytes=encode([m.path,Number(m.end),m.bundled,m.entry,m.d3dxSurface,tls,exports]);
        records32.set(m,data={id:++header[4],bytes});
      }
      const pos=words;
      words+=6+m.dependencies.length+Math.ceil(data.bytes.length/4);
      // Save these before compacting records over holes left by FreeLibrary.
      return {m,data,pos,refs:m.refs[0],flags:m.refs[1]};
    });
    const size=words*4+(errors?.length ?? 0);
    if (size>buffer.byteLength) {
      if (!buffer.grow || size>buffer.maxByteLength) throw Error("PE32 loader directory too large");
      buffer.grow(Math.ceil(size/65536)*65536);
    }
    const table=new Uint32Array(buffer),bytes=new Uint8Array(buffer);
    for (const {m,data,pos,refs,flags} of entries) {
      table[pos]=Number(m.base);
      table[pos+1]=data.id;
      m.refs=new Int32Array(buffer,(pos+2)*4,2);
      m.refs[0]=refs;
      m.refs[1]=flags;
      table[pos+4]=data.bytes.length;
      table[pos+5]=m.dependencies.length;
      let i=pos+6;
      for (const dep of m.dependencies) table[i++]=Number(dep.base);
      // Appending DLLs leaves existing serialized exports in place.
      if (data.offset!==i*4) bytes.set(data.bytes,i*4);
      data.offset=i*4;
    }
    if (errors) bytes.set(errors,words*4);
    header[2]=Number(main32.base);
    header[3]=entries.length;
    header[5]=errors?.length ?? 0;
    revision32=++header[1];
    dirty32=false;
  }
  function refreshModules32() {
    const header=directory32;
    if (revision32===header[1]) return;
    const table=new Uint32Array(header.buffer),decoder=new TextDecoder();
    const decode=bytes=>JSON.parse(decoder.decode(bytes));
    const prior=new Set(order32),edges=[];
    order32.length=0;
    let pos=header.length;
    for (let n=0;n<header[3];n++) {
      const handle=table[pos],id=table[pos+1],length=table[pos+4],end=pos+6+table[pos+5];
      let m=handles32.get(handle);
      if (!m || records32.get(m)?.id!==id) {
        const bytes=new Uint8Array(header.buffer,end*4,length).slice();
        const [path,limit,bundled,entry,d3dxSurface,tls,exports]=decode(bytes);
        m={base:BigInt(handle),end:BigInt(limit),name:basename32(path),path,bundled,entry,d3dxSurface,
          exports:new Map(exports.map(([k,v])=>[k,typeof v==='number' ? BigInt(v) : v]))};
        if (tls) m.tls={directory:Uint32Array.from(tls[0]),callbacks:tls[1]};
        records32.set(m,{id,bytes});
        images.push(m);
      }
      records32.get(m).offset=end*4;
      m.refs=new Int32Array(header.buffer,(pos+2)*4,2);
      prior.delete(m);
      modules32.set(m.name,m);
      handles32.set(handle,m);
      order32.push(m);
      edges.push(table.subarray(pos+6,end));
      pos=end+Math.ceil(length/4);
    }
    for (const m of prior) removeModule32(m);
    for (let i=0;i<order32.length;i++)
      order32[i].dependencies=Array.from(edges[i],h=>handles32.get(h));
    main32=handles32.get(header[2]>>>0);
    if (header[5]) {
      const errors=decode(new Uint8Array(header.buffer,pos*4,header[5]).slice());
      for (let i=deferred32.size;i<errors.length;i++) deferred32.set(0xf000n+BigInt(i),errors[i]);
      deferredByName32=undefined;
    }
    revision32=header[1];
  }
  function withModules32(fn) {
    const header=directory32;
    if (!header) return fn();
    while (Atomics.compareExchange(header,0,0,1)) {
      // The owner may need this worker to yield its memory mapping lease.
      options.execution?.release();
      try { Atomics.wait(header,0,1); }
      finally { options.execution?.acquire(); }
    }
    try {
      refreshModules32();
      return fn?.();
    } finally {
      try { if (dirty32) publishModules32(); }
      finally { Atomics.store(header,0,0); Atomics.notify(header,0,1); }
    }
  }
  const detaching32=-1, released32=-2;
  function forgetReleased32(mod) {
    if (Atomics.load(mod.refs,0)!==released32) return false;
    removeModule32(mod);
    return true;
  }
  function removeModule32(mod) {
    if (modules32.get(mod.name)===mod) modules32.delete(mod.name);
    if (handles32.get(Number(mod.base))===mod) handles32.delete(Number(mod.base));
    const index=order32.indexOf(mod);
    if (index>=0) order32.splice(index,1);
    const image=images.indexOf(mod);
    if (image>=0) images.splice(image,1);
  }
  function release32(mod) {
    core.release_mapped_image(mod.base);
    Atomics.store(mod.refs,0,released32);
    dirty32=true;
    forgetReleased32(mod);
  }
  const pinned32=0x7fffffff;
  function reference32(mod,delta,pin=false) {
    for (;;) {
      const n=Atomics.load(mod.refs,0);
      if (n===pinned32 || (!n && delta<0)) return true;
      if (n<0 || (!pin && n+delta>=pinned32)) return false;
      if (Atomics.compareExchange(mod.refs,0,n,pin ? pinned32 : n+delta)===n) return true;
    }
  }
  function writePath32(mod,dest,capacity) {
    const name=mod?.path;
    if (!name) return 0;
    if (!capacity && !dest) return name.length;
    if (!capacity || !dest) return 0;
    const text=new Uint16Array(Math.min(capacity,name.length+1));
    for (let i=0;i<text.length-1;i++) text[i]=name.charCodeAt(i);
    storeGuestBytes(dest,new Uint8Array(text.buffer));
    return Math.min(name.length,capacity);
  }
  function wow64ModulePath(handle,dest,capacity) {
    return withModules32(()=>writePath32(handles32.get(Number(handle)),dest,capacity>>>0));
  }
  // Keep the operation numbers in sync with wine/wow64/module-requests.h.
  function wow64Module(op,handle,value,capacity) {
    return withModules32(()=>moduleRequest32(op,handle,value,capacity));
  }
  function moduleRequest32(op,handle,value,capacity) {
    handle>>>=0; value>>>=0; capacity>>>=0;
    if (op===21) return queryContract32(handle,value,capacity);
    const mod=handles32.get(handle);
    if (mod && forgetReleased32(mod)) return 0;
    switch (op) {
      case 0: case 1: {
        if (!value || !main32) return 0;
        const name=guestString(BigInt(value),true).replace(/ +$/,'');
        if (op===0) return Number(library32(name,main32.path,false)?.base ?? 0);
        // A failed LoadLibrary must not leave partially bound images in the
        // handle table. Only unwind mappings created by this request.
        // For WOW_MODULE_LOAD the handle slot carries LoadLibraryEx flags.
        loading32={images:[],system:handle===0x800,searchFlags:handle&0x1f00};
        try {
          if ((handle===8 || (handle&0x100)) && /[\\/:]/.test(name)) {
            if (!/^[a-z]:[\\/]/i.test(name))
              throw Object.assign(Error('Relative DLL search directory'),{win32LoadError:50});
            loading32.altered=name.replaceAll('/','\\');
          }
          const library=library32(name,main32.path,true);
          if (library && !reference32(library,1)) {
            if (capacity) storeGuestBytes(BigInt(capacity),new Uint8Array(Uint32Array.of(1114).buffer));
            return 0;
          }
          return Number(library?.base ?? 0);
        } catch (error) {
          rollbackLoad32();
          if (!error.win32LoadError) throw error;
          if (capacity) storeGuestBytes(BigInt(capacity),new Uint8Array(Uint32Array.of(error.win32LoadError).buffer));
          return 0;
        } finally { loading32=undefined; }
      }
      case 2: {
        if (!mod || !value) return 0;
        const key=value<65536 ? value : guestString(BigInt(value),false);
        const direct=mod.exports.get(key);
        if (typeof direct!=='string') return Number(direct ?? 0);
        loading32={images:[]};
        try {
          const proc=export32(mod,key);
          if (!proc) rollbackLoad32();
          else if (capacity && loading32.images.length) core.scatter(BigInt(capacity),0n,4,1n);
          return Number(proc ?? 0);
        } catch (error) {
          rollbackLoad32();
          if (!error.win32LoadError) throw error;
          return 0;
        } finally { loading32=undefined; }
      }
      case 3: return capacity && value ? writePath32(handle ? mod : main32,BigInt(value),capacity) : 0;
      case 4: return +(!!mod && reference32(mod,-1));
      case 5:
        if (!mod || mod.tls) return 0;
        mod.refs[1]|=silent32;
        return 1;
      case 6:
        if (!order32.some(m=>(m.refs[1]&pending32) || m.tls) && !modules32.has('kernel32.dll')) return 0;
        const init=modules32.get('kernel32.dll')?.exports.get('ExecuteInitializeModules');
        check(init,'Missing i386 initialization helper');
        return Number(init);
      case 7: {
        // A nested LoadLibrary in DllMain may only initialize the new
        // dependency tree, never the caller's remaining siblings.
        const tree=dependencies32(mod);
        // A forwarder may be mapped before a target first referenced by
        // the importer's IAT. Visit its dependencies before its DllMain.
        let next=order32.find(m=>(m.refs[1]&pending32) && tree.has(m));
        const visited=new Set();
        while (next && !visited.has(next)) {
          visited.add(next);
          const dep=next.dependencies.find(m=>(m.refs[1]&pending32) && !visited.has(m));
          if (!dep) break;
          next=dep;
        }
        if (!next) return 0;
        next.refs[1]&=~pending32;
        return Number(next.base);
      }
      case 8: return mod?.entry ?? 0;
      case 9:
        if (mod) mod.refs[1]|=attached32;
        return +!!mod;
      case 10: {
        // Keep cyclic dependencies alive exactly as long as a reachable
        // module imports them. Detach importers before their dependencies.
        const live=dependencies32(main32);
        for (const m of order32) {
          const n=Atomics.load(m.refs,0);
          if (n>0 || n===detaching32) dependencies32(m,live);
        }
        const drop=order32.findLast(m=>!live.has(m) &&
          Atomics.compareExchange(m.refs,0,0,detaching32)===0);
        if (!drop) return 0;
        return Number(drop.base);
      }
      case 11:
        if (mod && mod.refs[0]===detaching32) release32(mod);
        return 0;
      case 12: return mod && (mod.refs[1]&attached32) ? mod.entry : 0;
      case 13: {
        const delta=value===2 ? 1 : -1; // DLL_THREAD_ATTACH, DLL_THREAD_DETACH
        let i=mod ? order32.indexOf(mod)+delta : delta===1 ? 0 : order32.length-1;
        for (;i>=0 && i<order32.length;i+=delta) {
          const dll=order32[i];
          if (((dll.refs[1]&attached32) || (dll===main32 && dll.tls)) &&
              !(dll.refs[1]&silent32) && dll.refs[0]>=0) return Number(dll.base);
        }
        return 0;
      }
      case 14: {
        // GetModuleHandleEx never loads an absent image. FROM_ADDRESS
        // accepts any address in the mapped image, including its headers.
        const flags=handle;
        const found=!value ? main32 : flags&4
          ? Array.from(handles32.values()).find(m=>BigInt(value)>=m.base && BigInt(value)<m.end)
          : library32(guestString(BigInt(value),true),main32.path,false);
        if (!found || forgetReleased32(found) ||
            (!(flags&2) && !reference32(found,1,!!(flags&1)))) return 0;
        return Number(found.base);
      }
      case 15: {
        // Register the templates before any module initializer runs. Threads
        // created later get their own copies from the shared PE32 loader.
        for (let i=mod ? order32.indexOf(mod)+1 : 0;i<order32.length;i++) {
          const dll=order32[i];
          if (!dll.tls || Atomics.load(dll.refs,0)<0) continue;
          storeGuestBytes(BigInt(value),new Uint8Array(dll.tls.directory.buffer));
          return Number(dll.base);
        }
        return 0;
      }
      case 16: return mod?.tls?.callbacks[value] ?? 0;
      case 17: return +!!(mod && (mod.refs[1]&attached32));
      case 18: { // EnumProcessModules reports bytes required even on a short buffer.
        const count=Math.min(order32.length,Math.floor(capacity/4));
        if (count) {
          const handles=new Uint32Array(count);
          handles[0]=Number(main32.base);
          let i=1;
          for (const dll of order32) {
            if (i>=count) break;
            if (dll!==main32) handles[i++]=Number(dll.base);
          }
          storeGuestBytes(BigInt(value),new Uint8Array(handles.buffer));
        }
        return order32.length*4;
      }
      case 19: {
        const dll=handle ? mod : main32;
        if (!dll || capacity<12 || !value) return 0;
        const data=Uint32Array.of(Number(dll.base),Number(dll.end-dll.base),dll.entry);
        storeGuestBytes(BigInt(value),new Uint8Array(data.buffer));
        return 1;
      }
      case 20: {
        const dll=handle ? mod : main32;
        if (!dll || !value || !capacity) return 0;
        const name=dll.path.split(/[\\/]/).at(-1);
        const text=new Uint16Array(Math.min(capacity,name.length+1));
        for (let i=0;i<Math.min(text.length,name.length);i++) text[i]=name.charCodeAt(i);
        storeGuestBytes(BigInt(value),new Uint8Array(text.buffer));
        return Math.min(name.length,capacity);
      }
      case 22: { // Toolhelp copies the complete PE32 list under the module lock.
        const count=order32.length;
        if (!value || capacity<count) return count;
        // struct toolhelp_module32 in kernelbase-toolhelp.h.
        const records=new Uint16Array(count*520),words=new Uint32Array(records.buffer);
        let pos=0;
        function put(dll) {
          const path=dll.path,name=path.split(/[\\/]/).at(-1);
          words[pos/2]=Number(dll.base);
          words[pos/2+1]=Number(dll.end-dll.base);
          for (let i=0;i<name.length && i<255;i++) records[pos+4+i]=name.charCodeAt(i);
          for (let i=0;i<path.length && i<259;i++) records[pos+260+i]=path.charCodeAt(i);
          pos+=520;
        }
        put(main32);
        for (const dll of order32) if (dll!==main32) put(dll);
        storeGuestBytes(BigInt(value),new Uint8Array(records.buffer));
        return count;
      }
      default: return 0;
    }
  }
  // SectionAlignment controls RVA placement. It can span several protection
  // pages, for example 8 KiB in images emitted by managed compilers.
  function validImageSections(view,nt,table,size,headers) {
    const alignment=view.getUint32(nt+24+32,true), count=view.getUint16(nt+6,true);
    if (alignment<PAGE || (alignment & (alignment-1)) || !size || size%alignment ||
        headers>Math.min(size,view.byteLength) || table+40*count>headers) return false;
    for (let i=0;i<count;i++) {
      const rva=view.getUint32(table+40*i+12,true);
      if (rva%alignment) return false;
    }
    return true;
  }
  function loadI386(bytes,path,dll=false,bundled=false,source) {
    function check(ok,message,code=193 /* ERROR_BAD_EXE_FORMAT */) {
      if (!ok) throw Object.assign(Error(message),{win32LoadError:code});
    }
    check(bytes.length>=64,'Missing i386 DOS header: '+path);
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const w=p=>view.getUint16(p,true), d=p=>view.getUint32(p,true);
    const nt=d(60), opt=nt+24;
    check(opt+96<=bytes.length,'Truncated i386 PE: '+path);
    const table=opt+w(nt+20);
    check(w(0)===0x5a4d && d(nt)===0x4550 && w(nt+4)===0x14c && w(opt)===0x10b &&
      !!(w(nt+22)&0x2000)===dll && (dll || [2,3].includes(w(opt+68))), 'Invalid i386 PE');
    const preferred=BigInt(d(opt+28)), entry=d(opt+16), size=d(opt+56),headers=d(opt+60),dirs=d(opt+92);
    check(preferred>=65536n && preferred%65536n===0n && preferred+BigInt(size)<=0x100000000n &&
      entry<size && (dll || entry) && table>=opt+96+8*dirs &&
      validImageSections(view,nt,table,size,headers),
      'Unsupported i386 PE layout: '+path);
    function range(r,n) {check(r>0 && n>=0 && r+n<=size,'Invalid i386 RVA in '+path);return r;}
    function directory(i) {
      if(i>=dirs) return [0,0];
      const r=d(opt+96+8*i), n=d(opt+100+8*i);
      if(r || n) range(r,n);
      return [r,n];
    }
    const [tls,tlsSize]=directory(9);
    if (tls) check(tlsSize>=24,'Incomplete i386 TLS directory in '+path);
    // The linker delay helper resolves these through LoadLibrary/GetProcAddress
    // on first use. Do not load optional DLLs while binding eager imports.
    const [delay,delaySize]=directory(13);
    if (delay) check(delaySize>=32,'Invalid i386 delay import directory');
    if(!dll) initImage(preferred,entry,path);
    let va;
    const [relocations,relocSize]=directory(5);
    imageFile={bytes,source};
    try {
      va=core.mapImage(preferred,size,headers,source?.size ?? bytes.length,source?.pages);
      // As in Wine perform_relocations, a zero-sized relocation table is
      // valid. Resource-only DLLs often share a preferred address and have
      // no absolute fixups. IMAGE_FILE_RELOCS_STRIPPED still pins the image.
      if (!va && dll && !(w(nt+22)&1))
        va=core.mapImage(0n,size,headers,source?.size ?? bytes.length,source?.pages);
    } finally { imageFile=null; }
    if (va) loading32?.images.push(va);
    check(va && va+BigInt(size)<=0x100000000n,'Cannot map i386 image: '+path);
    const read=(r,n)=>Number(core.gather(va,BigInt(range(r,n)),n));
    if (va!==preferred) {
      check(dll && (!relocSize || relocations) && !(w(nt+22)&1),'Missing i386 relocations: '+path);
      const delta=Number(va-preferred);
      for (let p=relocations;p<relocations+relocSize;) {
        check(p+8<=relocations+relocSize,'Incomplete i386 relocation block');
        const page=read(p,4),block=read(p+4,4);
        check(block>=8 && !(block%2) && p+block<=relocations+relocSize,'Invalid i386 relocation block');
        for (let j=p+8;j<p+block;j+=2) {
          const item=read(j,2),type=item>>>12;
          if (!type) continue;
          check(type===3,'Unsupported i386 relocation');
          const rva=range(page+(item&4095),4);
          core.bindI386Slot(va+BigInt(rva),(read(rva,4)+delta)>>>0);
        }
        p+=block;
      }
    }
    function ascii(r) {
      let str='';
      for(let i=0;i<65536;++i) {
        const ch=read(r+i,1);
        if(!ch) return str;
        str+=String.fromCharCode(ch);
      }
      throw Error('Unterminated i386 import name');
    }
    const exports=new Map();
    const info={base:va,end:va+BigInt(size),name:basename32(path),path,exports,bundled,
      refs:new Int32Array(2),dependencies:[],entry:entry ? Number(va)+entry : 0};
    if (dll && (entry || tls)) info.refs[1]=pending32;
    if (tls) {
      // PE32 TLS uses relocated absolute addresses, including a null-terminated
      // vector of callback VAs. Snapshot the validated addresses for all workers.
      const base=Number(va),limit=base+size;
      const start=read(tls,4),end=read(tls+4,4),index=read(tls+8,4);
      const vector=read(tls+12,4),zeros=read(tls+16,4),flags=read(tls+20,4);
      const callbacks=[];
      const valid=(p,n)=>p>=base && p+n<=limit;
      check(end>=start && end-start+zeros<=0xffffffff &&
        (!(start || end) || (valid(start,end-start) &&
          (end===start || core.guestCanRead(BigInt(start),BigInt(end-start))))) &&
        valid(index,4),'Invalid i386 TLS data in '+path);
      core.guestSpan(va,BigInt(index-base),4n,2);
      if (vector) for (let p=vector;;p+=4) {
        check(valid(p,4),'Invalid i386 TLS callback list in '+path);
        const callback=read(p-base,4);
        if (!callback) break;
        check(valid(callback,1),'Invalid i386 TLS callback in '+path);
        core.guestSpan(va,BigInt(callback-base),1n,4);
        callbacks.push(callback);
      }
      info.tls={directory:Uint32Array.of(start,end,index,0,zeros,flags),callbacks};
    }
    modules32.set(info.name,info);
    handles32.set(Number(va),info);
    images.push(info);
    if (!dll) {
      main32=info;
      options.jit?.pages?.image(va,size);
    } else if (!bundled && source?.pages) options.jit?.pages?.image(va,size,source.handle);
    const [exp,expSize]=directory(0);
    if(exp) {
      range(exp,40);
      const count=read(exp+20,4), names=read(exp+24,4), base=read(exp+16,4);
      const funcs=range(read(exp+28,4),count*4);
      for(let i=0;i<count;++i) {
        const r=read(funcs+4*i,4);
        if(!r) continue;
        if (r>=exp && r<exp+expSize) {
          const forward=ascii(r);
          check(r+forward.length<exp+expSize,'Unterminated i386 forwarded export');
          exports.set(base+i,forward);
        } else exports.set(base+i,va+BigInt(range(r,1)));
      }
      if(names) {
        const nameTable=range(read(exp+32,4),names*4), ord=range(read(exp+36,4),names*2);
        for(let i=0;i<names;++i) {
          const ordinal=read(ord+2*i,2);
          check(ordinal<count,'Invalid i386 export ordinal');
          exports.set(ascii(read(nameTable+4*i,4)),exports.get(base+ordinal));
        }
      }
    }
    const [imp,len]=directory(1);
    let surfaceLoads;
    for(let desc=imp;imp;desc+=20) {
      check(desc+20<=imp+len,'Unterminated i386 import directory');
      if(!read(desc+12,4)) break;
      const lib=ascii(read(desc+12,4)).toLowerCase();
      const dependency=library32(lib,path,true,true);
      // A DLL's imports of known system functions get the same Wine-style
      // IAT entries whether it arrived at startup or via LoadLibrary. A
      // missing explicit module or export from a private DLL still fails.
      function known(symbol) {
        if (dependency && !dependency.bundled) return false;
        const imports=options.getI386Imports?.();
        if (imports?.get(dependency?.name ?? lib)?.has(symbol)) return true;
        if (!dependency || dependency.name===lib) return false;
        const provider=dependency.name==='msvcrt.dll' ? 'ucrtbase.dll' :
          dependency.name==='kernel32.dll' ? 'kernelbase.dll' : lib;
        return imports?.get(provider)?.has(symbol);
      }
      check(dependency || options.getI386Imports?.().has(lib),'Missing i386 dependency '+lib+', imported by '+path,126);
      if (dependency) info.dependencies.push(dependency);
      let slot=read(desc+16,4), lookup=read(desc,4)||slot;
      for(;;lookup+=4,slot+=4) {
        const hint=read(lookup,4);
        if(!hint) break;
        const symbol=hint>=0x80000000 ? hint&65535 : ascii(hint+2);
        let value=export32(dependency,symbol);
        if (!value && known(symbol)) {
          const name=typeof symbol==='number' ? '#'+symbol : symbol;
          const message='Missing i386 export '+lib+'!'+name+', imported by '+path;
          // Repeated LoadLibrary/FreeLibrary cycles must not exhaust the
          // finite address range reserved for unimplemented IAT entries.
          deferredByName32??=new Map(Array.from(deferred32,([va,text])=>[text,va]));
          value=deferredByName32.get(message);
          if (!value && deferred32.size<4096) {
            value=0xf000n+BigInt(deferred32.size);
            deferred32.set(value,message);
            dirty32=true;
            deferredByName32.set(message,value);
          }
        }
        check(value,'Missing i386 export '+lib+'!'+symbol,127);
        const address=va+BigInt(range(slot,4));
        if (dependency?.d3dxSurface && dependency.name===lib && symbol==='D3DXLoadSurfaceFromMemory')
          (surfaceLoads??=[]).push([address,lib.slice('d3dx9_'.length,-4)]);
        core.bindI386Slot(address,Number(value));
      }
    }
    // Resolve after walking all descriptors so DLL import order does not
    // matter. Keep the original module and its exports for GetProcAddress.
    if (surfaceLoads) {
      const device=info.dependencies.find(m=>m.name==='d3d9.dll' && m.bundled);
      for (const [slot,sdk] of surfaceLoads) {
        const load=device?.exports.get('ExecuteLoadDxt'+sdk);
        if (load) core.bindI386Slot(slot,Number(load));
      }
    }
    if (!dll && [...order32,info].some(m=>m.tls) && !modules32.has('kernel32.dll')) {
      const helper=library32('kernel32.dll',path,true);
      check(helper,'Missing i386 loader for TLS');
      info.dependencies.push(helper);
    }
    order32.push(info);
    dirty32=true;
    return info;
  }
  // Keep the broker's lookup key distinct from the name visible through
  // the loader lists and GetModuleFileName. Private DLL paths never pass here.
  function bundledPath(path) {
    const name=path.replace(/^c:\\windows\\system32\\/i,'');
    if (/[\\/:]/.test(name)) return path;
    const leaf=name==='kernel32.dll' ? 'KERNEL32.DLL' : name==='kernelbase.dll' ? 'KERNELBASE.dll' : name;
    return 'C:\\Windows\\System32\\'+leaf;
  }
  function mapBuiltin(index,path,displayPath) {
    const bytes=new Uint8Array(core.memory.buffer,Number(core.builtinImage(index)),core.builtinSize(index)).slice();
    const ntdll=builtinNames[index]==='ntdll.dll';
    // This system image is shared at one guest VA across the process group.
    // Private mappings still give each process its own copy-on-write code.
    const image=load(bytes,path,true,false,0,ntdll && options.execution ? 0x7ffb00000000n : 0n,
      displayPath ?? bundledPath(path),true);
    bundledImages.add(image.va);
    if (options.jit) core.bindBuiltinLeaves(index,image.va);
    if (ntdll) core.bindSoftwareRaiseBuiltinNtdll(image.va);
    return image.handle;
  }
  function load(bytes, path, dll, initialized=false, verifiedFixture=0, dllAddress=0n, displayPath=path, embedded=false, bundled=embedded, source) {
    const pe = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const word = p => pe.getUint16(p, true), dword = p => pe.getUint32(p, true);
    check(bytes.length >= 64 && word(0) === 0x5a4d, 'Missing DOS header');
    const nt = dword(60), opt = nt + 24, table = opt + word(nt + 20);
    check(dword(nt) === 0x4550 && word(nt+4) === 0x8664 && word(opt) === 0x20b &&
      Boolean(word(nt+22) & 0x2000) === dll && (dll || [2,3].includes(word(opt+68))), 'Expected AMD64 Windows EXE or DLL');
    const preferred = pe.getBigUint64(opt+24, true), size = dword(opt+56), entry = dword(opt+16);
    const headers = dword(opt+60), dirs = dword(opt+108);
    check(entry < size && (entry || dll) && table >= opt+112+dirs*8 &&
      validImageSections(pe,nt,table,size,headers), 'Unsupported image layout');

    if (!dll && !initialized)
      initImage(preferred,entry,path,pe.getBigUint64(opt+72,true),pe.getBigUint64(opt+80,true));
    let va;
    imageFile={bytes,source};
    try {
      const length=source?.size ?? bytes.length;
      va=core.mapImage(dll ? dllAddress : preferred,size,headers,length,source?.pages);
      if (!va && dll && dllAddress) va=core.mapImage(0n,size,headers,length,source?.pages);
    } finally { imageFile=null; }
    check(va, 'Invalid or unsupported image sections');
    function span(r, len) { check(r > 0 && r+len <= size, 'Invalid image RVA'); return r; }
    const read = (r,width) => core.gather(va,BigInt(span(r,width)),width);
    const u32 = r => Number(read(r,4)), u16 = r => Number(read(r,2));
    function name(r) {
      span(r,1);
      while (r<size) {
        const len = Math.min(PAGE-r%PAGE,size-r);
        const ptr = Number(core.guestSpan(va,BigInt(r),BigInt(len),1));
        if (new Uint8Array(core.memory.buffer,ptr,len).includes(0)) return;
        r+=len;
      }
      throw Error('Unterminated image name');
    }
    function dir(i) {
      if (i >= dirs) return [0,0];
      const pos = opt+112+i*8, r = dword(pos), len = dword(pos+4);
      if (r || len) { check(len, 'Empty image directory'); span(r,len); }
      return [r,len];
    }
    const [tls,tlsSize]=dir(9);
    if (tls) check(tlsSize>=40, 'Incomplete AMD64 TLS directory in '+path);
    if (va !== preferred) {
      const [r,len] = dir(5);
      // Most relocation directories occupy a single contiguous mapping.
      // Keep all RVA checks and the fragmented-image fallback.
      const ptr=len ? core.linearRead?.(va+BigInt(r),BigInt(len)) : 0n;
      const reloc=ptr ? new DataView(core.memory.buffer,Number(ptr),len) : null;
      for (let p=r; p<r+len;) {
        check(p+8<=r+len, 'Incomplete relocation block');
        const page=u32(p), block=u32(p+4);
        check(block>=8 && !(block%2) && p+block<=r+len, 'Invalid relocation block');
        for (let j=p+8;j<p+block;j+=2) {
          const item=reloc ? reloc.getUint16(j-r,true) : u16(j), type=item>>>12;
          if (!type) continue;
          check(type===10, 'Unsupported AMD64 relocation');
          span(page+(item&4095),8);
        }
        p+=block;
      }
    }
    // Check file-derived vector bounds before Wine reads the mapped image.
    const [exp, exportSize]=dir(0);
    if (exp) {
      check(exportSize>=40,'Incomplete export directory');
      const funcs=u32(exp+20), names=u32(exp+24);
      // Managed assemblies can carry an export directory with no
      // entries and a null AddressOfFunctions. No vector is read then.
      const ft=funcs ? span(u32(exp+28),funcs*4) : 0;
      const nativeNtdll = dll && path.split(/[\\/]/).at(-1).toLowerCase()==='ntdll.dll';
      // Only Wine's exact AMD64 stub ABI carries its private HWND selectors.
      // In particular, a native Windows win32u.dll is not a Wine service source.
      const win32u = dll && path.split(/[\\/]/).at(-1).toLowerCase()==='win32u.dll';
      const warpServices = win32u && core.bindWarpKmtPC ? [
        'NtGdiDdDDIEnumAdapters2','NtGdiDdDDIOpenAdapterFromLuid','NtGdiDdDDICloseAdapter',
        'NtGdiDdDDIQueryAdapterInfo','NtGdiDdDDICreateDevice','NtGdiDdDDIDestroyDevice',
        'NtGdiDdDDICreateContextVirtual','NtGdiDdDDIDestroyContext',
        'NtGdiDdDDIOpenAdapterFromDeviceName','NtGdiDdDDIGetDisplayModeList',
        'NtGdiDdDDISetVidPnSourceOwner','NtGdiDdDDISetDisplayMode','NtGdiDdDDISetGammaRamp',
        'NtGdiDdDDIGetDeviceState','NtGdiDdDDIWaitForVerticalBlankEvent',
        'NtGdiDdDDIEscape',
        'NtGdiDdDDICreatePagingQueue','NtGdiDdDDIDestroyPagingQueue',
        'NtGdiDdDDICreateAllocation','NtGdiDdDDILock','NtGdiDdDDIUnlock','NtGdiDdDDIDestroyAllocation2',
        'NtGdiDdDDICreateSynchronizationObject','NtGdiDdDDIDestroySynchronizationObject',
        'NtGdiDdDDIWaitForSynchronizationObjectFromCpu','NtGdiDdDDISignalSynchronizationObjectFromGpu2',
        'NtGdiDdDDISubmitCommand',
        'NtGdiDdDDIShareObjects','NtGdiDdDDIQueryResourceInfoFromNtHandle','NtGdiDdDDIOpenResourceFromNtHandle',
        'NtGdiDdDDISetQueuedLimit',
        'NtGdiDdDDISetContextInProcessSchedulingPriority','NtGdiDdDDIGetContextInProcessSchedulingPriority',
        'NtGdiDdDDIConfigureSharedResource','NtGdiDdDDIPresent',
      ] : undefined;
      const wineWin32u = win32u &&
        nt>=0x51 && bytes.subarray(0x40,0x50).every((byte,i)=>byte==='Wine builtin DLL'.charCodeAt(i)) &&
        bytes[0x50]===0;
      const wineServices = wineWin32u && new Map([
        ['NtUserCallHwnd', [0, WINE_NTUSER_CALL_HWND_SERVICE]],
        ['NtUserCallHwndParam', [1, WINE_NTUSER_CALL_HWND_PARAM_SERVICE]],
        ['NtUserSetWindowLong', [2, WINE_NTUSER_SET_WINDOW_LONG_SERVICE]],
        ['NtUserSetWindowLongPtr', [3, WINE_NTUSER_SET_WINDOW_LONG_PTR_SERVICE]],
        ['NtUserRegisterWindowMessage', [4, WINE_REGISTER_WINDOW_MESSAGE_SERVICE]],
        ['NtUserGetClipboardFormatName', [5, WINE_GET_CLIPBOARD_FORMAT_NAME_SERVICE]],
        ['NtUserGetProcessDpiAwarenessContext', [6, WINE_GET_PROCESS_DPI_CONTEXT_SERVICE]],
        ['NtUserGetClassName', [7, WINE_GET_CLASS_NAME_SERVICE]],
        ['NtUserGetForegroundWindow', [8, WINE_GET_FOREGROUND_WINDOW_SERVICE]],
        ['NtUserGetThreadState', [9, WINE_GET_THREAD_STATE_SERVICE]],
        ['NtUserInternalGetWindowText', [10, WINE_GET_WINDOW_TEXT_SERVICE]],
        ['NtUserMessageCall', [11, WINE_MESSAGE_CALL_SERVICE]],
        ['NtUserGetAncestor', [12, WINE_GET_WINDOW_ANCESTOR_SERVICE]],
        ['NtUserGetGUIThreadInfo', [13, WINE_GET_GUI_THREAD_INFO_SERVICE]],
        ['NtUserCallNoParam', [14, WINE_CALL_NO_PARAM_SERVICE]],
        ['NtUserGetKeyboardState', [15, WINE_GET_KEYBOARD_STATE_SERVICE]],
        ['NtUserGetKeyState', [16, WINE_GET_KEY_STATE_SERVICE]],
        ['NtUserSetFocus', [17, WINE_SET_FOCUS_SERVICE]],
        ['NtUserBuildHwndList', [18, WINE_BUILD_HWND_LIST_SERVICE]],
        ['NtUserQueryWindow', [19, WINE_QUERY_WINDOW_SERVICE]],
        ['NtUserGetAsyncKeyState', [20, WINE_GET_ASYNC_KEY_STATE_SERVICE]],
        ['NtUserGetCursorPos', [21, WINE_GET_CURSOR_POS_SERVICE]],
        ['NtUserGetProp', [22, WINE_GET_PROP_SERVICE]],
        ['NtUserSetProp', [23, WINE_SET_PROP_SERVICE]],
        ['NtUserRemoveProp', [24, WINE_REMOVE_PROP_SERVICE]],
        ['NtUserCallTwoParam', [25, WINE_CALL_TWO_PARAM_SERVICE]],
        ...(options.wineGdiMemoryNamespace !== undefined ? [
          ['NtGdiCreateCompatibleDC', [26, WINE_GDI_CREATE_COMPATIBLE_DC_SERVICE]],
          ['NtGdiDeleteObjectApp', [27, WINE_GDI_DELETE_OBJECT_APP_SERVICE]],
          ['NtGdiCreateDIBSection', [28, WINE_GDI_CREATE_DIB_SECTION_SERVICE]],
          ['NtGdiSelectBitmap', [29, WINE_GDI_SELECT_BITMAP_SERVICE]],
          ['NtGdiGetDCDword', [30, WINE_GDI_GET_DC_DWORD_SERVICE]],
          ['NtGdiExtGetObjectW', [31, WINE_GDI_GET_OBJECT_SERVICE]],
          ['NtGdiGetDCObject', [32, WINE_GDI_GET_DC_OBJECT_SERVICE]],
          ['NtGdiAddFontMemResourceEx', [33, WINE_GDI_ADD_MEM_FONT_SERVICE]],
          ['NtGdiRemoveFontMemResourceEx', [34, WINE_GDI_REMOVE_MEM_FONT_SERVICE]],
          ['NtGdiHfontCreate', [35, WINE_GDI_CREATE_FONT_SERVICE]],
          ['NtGdiSelectFont', [36, WINE_GDI_SELECT_FONT_SERVICE]],
          ['NtGdiGetTextMetricsW', [37, WINE_GDI_GET_TEXT_METRICS_SERVICE]],
          ['NtGdiGetFontData', [38, WINE_GDI_GET_FONT_DATA_SERVICE]],
          ['NtGdiGetGlyphIndicesW', [39, WINE_GDI_GET_GLYPH_INDICES_SERVICE]],
          ['NtGdiGetGlyphOutline', [40, WINE_GDI_GET_GLYPH_OUTLINE_SERVICE]],
          ['NtGdiGetTextFaceW', [41, WINE_GDI_GET_TEXT_FACE_SERVICE]],
          ['NtGdiGetTextExtentExW', [42, WINE_GDI_GET_TEXT_EXTENT_SERVICE]],
          ['NtGdiExtTextOutW', [43, WINE_GDI_EXT_TEXT_OUT_SERVICE]],
          ['NtGdiGetAndSetDCDword', [44, WINE_GDI_GET_AND_SET_DC_DWORD_SERVICE]],
          ['NtGdiBitBlt', [45, WINE_GDI_BITBLT_SERVICE]],
          ['NtGdiAlphaBlend', [46, WINE_GDI_ALPHA_BLEND_SERVICE]],
        ] : []),
      ]);
      const nativeSyscalls = new Map();
      const serviceNames = ['NtQueryInformationProcess','NtInitializeNlsFiles','NtGetNlsSectionPtr','NtQueryInformationToken','NtQueryWnfStateData','NtOpenProcessToken','NtOpenKey','NtQueryValueKey','NtClose','NtQueryPerformanceCounter','NtProtectVirtualMemory','NtQueryLicenseValue','NtQueryVirtualMemory','NtSetInformationProcess','NtCreateEvent','NtSetEvent','NtResetEvent','NtClearEvent','NtWaitForSingleObject','NtCreateSection','NtMapViewOfSection','NtUnmapViewOfSection','NtDuplicateObject','NtQueryInformationThread','NtQueryWnfStateNameInformation','NtTraceEvent','NtOpenKeyEx','NtOpenDirectoryObject','NtCreateMutant','NtReleaseMutant','NtOpenSemaphore','NtCreateSemaphore','NtReleaseSemaphore','NtUpdateWnfStateData','NtQuerySystemInformationEx','NtSetValueKey','NtQueryObject','NtEnumerateKey','NtQuerySystemInformation','NtOpenSection','NtUnmapViewOfSectionEx'];
      if (names) {
        const nt=span(u32(exp+32),names*4), ot=span(u32(exp+36),names*2);
        for (let i=0;i<names;++i) {
          const symbol=u32(nt+i*4), ord=u16(ot+i*2);
          name(symbol);
          check(ord<funcs,'Invalid export ordinal');
          const wineService = wineServices && wineServices.get(guestString(va+BigInt(symbol),false));
          if (wineService) {
            const [index, number] = wineService;
            const target=u32(ft+ord*4);
            if (target && target+32<=size && (target<exp || target>=exp+exportSize) &&
                read(target,4)===0xb8d18b4cn && u32(target+4)===number) {
              const tail=[0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03,0x0f,0x05,
                0xc3,0xeb,0x01,0xc3,0xff,0x14,0x25,0x00,0x10,0xfe,0x7f,0xc3];
              if (tail.every((byte,i)=>read(target+8+i,1)===BigInt(byte)))
                core.bindWineWin32uPC(index, va+BigInt(target+20));
            }
          }
          const label=guestString(va+BigInt(symbol),false);
          const warpOp=warpServices?.indexOf(label) ?? -1;
          const inputOp=win32u && core.bindCompositionInputPC ?
            ['NtCreateCompositionInputSink','NtCloseCompositionInputSink'].indexOf(label) : -1;
          const compositionOp=win32u && core.bindCompositionPC ?
            ['NtDCompositionGetFrameStatistics','NtDCompositionCreateChannel','NtDCompositionDestroyChannel',
             'NtDCompositionSetChannelConnectionId','NtDCompositionCommitChannel',
             'NtDCompositionProcessChannelBatchBuffer','NtDCompositionGetBatchId',
             'NtDCompositionReleaseAllResources','NtDCompositionWaitForChannel',
             'NtCreateCompositionSurfaceHandle','NtBindCompositionSurface',
             'NtDCompositionCreateAndBindSharedSection','NtDCompositionSetChannelCommitCompletionEvent',
             'NtDCompositionSynchronize','NtTokenManagerCreateCompositionTokenHandle',
             'NtUnBindCompositionSurface','NtDCompositionTelemetrySetApplicationId',
             'NtDCompositionGetFrameIdFromBatchId','NtDCompositionGetFrameId',
             'NtDCompositionCreateSharedResourceHandle','NtDCompositionWaitForCompositorClock'].indexOf(label) : -1;
          if (win32u && !wineWin32u && (compositionOp>=0 || label==='NtDxgkIsFeatureEnabled' || label==='NtDxgkEnumAdapters3' || warpOp>=0 || inputOp>=0)) {
            const target=u32(ft+ord*4);
            const tail=[0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03,0x0f,0x05,0xc3,0xcd,0x2e,0xc3];
            if (target && target+24<=size && (target<exp || target>=exp+exportSize) &&
                read(target,4)===0xb8d18b4cn && tail.every((byte,i)=>read(target+8+i,1)===BigInt(byte))) {
              const pc=va+BigInt(target+20);
              if (label==='NtDxgkIsFeatureEnabled') core.bindNativeDxgkFeaturePC(pc);
              else if (warpOp>=0) core.bindWarpKmtPC(warpOp,pc);
              else if (inputOp>=0) core.bindCompositionInputPC(inputOp,pc);
              else if (compositionOp>=0) core.bindCompositionPC(compositionOp,pc);
              else core.bindNativeDxgkEnumAdaptersPC(pc);
            }
          }
          if (nativeNtdll) {
            const service=serviceNames.indexOf(label);
            const target=u32(ft+ord*4);
            if (service>=0) nativeSyscalls.set(service,target);
            if (target && target<size && (target<exp || target>=exp+exportSize)) {
              if (label==='RtlInitNlsTables') nativeNlsInit=va+BigInt(target);
              if (label==='RtlResetRtlTranslations') nativeNlsReset=va+BigInt(target);
            }
          }
        }
      }
      // Native ntdll can call its own NT entry directly, without a PE import.
      // Recognize this named export's supported instruction shapes only. The
      // immediate Windows service number is deliberately ignored.
      for (const [service,rva] of nativeSyscalls) {
        if (!rva || rva+11>size || (rva>=exp && rva<exp+exportSize) ||
            ![0xb8d18b4cn,0xb8ca8949n].includes(read(rva,4))) continue;
        const direct=[0x0f,0x05,0xc3];
        const guarded=[0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03,...direct];
        for (const suffix of [direct,guarded]) {
          const start=rva+8;
          if (start+suffix.length<=size && suffix.every((byte,i)=>read(start+i,1)===BigInt(byte))) {
            if (service===1 && /^[a-z]:[\\/]/i.test(path)) localeDataPath=path.replace(/ntdll\.dll$/i,'locale.nls');
            core.bindNativeSyscallPC(service,va+BigInt(start+suffix.length-1));
            break;
          }
        }
      }
      for (let i=0;i<funcs;++i) {
        const r=u32(ft+i*4);
        if (r) span(r,1);
        if (r>=exp && r<exp+exportSize) name(r);
      }
    }
    const [imp,len]=dir(1);
    if (imp) {
      for (let d=imp;;d+=20) {
        check(d+20<=imp+len,'Unterminated import directory');
        if (!u32(d+12)) break;
        name(u32(d+12));
        let slot=u32(d+16), lookup=u32(d)||slot;
        for (;;lookup+=8,slot+=8) {
          const hint=read(lookup,8);
          span(slot,8);
          if (!hint) break;
          if (hint>>63n) continue;
          check(hint+2n<BigInt(size),'Invalid import RVA');
          name(Number(hint)+2);
        }
      }
    }
    const [delay,delaySize]=dir(13);
    if (delay) {
      for (let d=delay;;d+=32) {
        check(d+32<=delay+delaySize,'Unterminated delay import directory');
        const flags=u32(d), dllName=u32(d+4), moduleHandle=u32(d+8);
        const iat=u32(d+12), lookup=u32(d+16), bound=u32(d+20), unload=u32(d+24);
        if (!(flags || dllName || moduleHandle || iat || lookup || bound || unload || u32(d+28))) break;
        check(flags===1,'Unsupported delay import descriptor attributes');
        name(dllName);
        span(moduleHandle,8);
        check(lookup && iat, 'Missing delay import thunk table');
        for (let i=0;;i+=8) {
          const hint=read(lookup+i,8);
          span(iat+i,8);
          if (bound) span(bound+i,8);
          if (unload) span(unload+i,8);
          if (!hint) break;
          if (hint>>63n) continue;
          check(hint+2n<BigInt(size),'Invalid delay import RVA');
          name(Number(hint)+2);
        }
      }
    }
    const imageName=initialized && !dll ? options.imagePath ?? path : displayPath;
    wide(core.imageName(imageName.length+1),imageName,imageName.length+1);
    if (!dll) {
      // The WoW64 host retains the default table. A native child started by
      // either architecture receives the original process-group override.
      const schema = !initialized && options.apiSetSchema !== undefined
        ? prepareApiSetSchema(options.apiSetSchema) : undefined;
      let schemaVA = 0n;
      if (schema) {
        schemaVA = core.mapApiSetSchema(schema.length);
        check(schemaVA, 'Could not map API set schema');
        for (let offset = 0; offset < schema.length; offset += PAGE) {
          const chunk = schema.subarray(offset, offset + PAGE);
          const ptr = core.guestSpan(schemaVA, BigInt(offset), BigInt(chunk.length), 1);
          new Uint8Array(core.memory.buffer, Number(ptr), chunk.length).set(chunk);
        }
      }
      let startupVA=0n;
      if (options.childLaunch && !initialized) {
        const {std,console:consoleHandle,environment}=options.childLaunch;
        const startup=new Uint8Array(32+(environment?.length ?? 0)+4);
        new BigUint64Array(startup.buffer,0,4).set([...std,consoleHandle].map(BigInt));
        if (environment) startup.set(environment,32);
        startupVA=core.mapStartupBlock(startup.length);
        check(startupVA,'Could not map child startup data');
        for (let offset=0;offset<startup.length;offset+=PAGE) {
          const chunk=startup.subarray(offset,offset+PAGE);
          const ptr=core.guestSpan(startupVA,BigInt(offset),BigInt(chunk.length),1);
          new Uint8Array(core.memory.buffer,Number(ptr),chunk.length).set(chunk);
        }
      }
      const cookie = new Uint32Array(1);
      do { crypto.getRandomValues(cookie); } while (!cookie[0]);
      // Linear memory grows on demand. Keep total RAM stable as allocations
      // change. Use the browser's coarse estimate, capped at the VM limit,
      // or use the VM limit alone when the estimate is unavailable.
      const gib=globalThis.navigator?.deviceMemory;
      const physicalBytes=Number.isFinite(gib) && gib>0 ? Math.min(memoryLimit,gib*2**30) : memoryLimit;
      const processors=options.execution ? Math.min(navigator.hardwareConcurrency || 1,64) : 1;
      check(core.begin(processors,
        schemaVA,cookie[0],startupVA,Math.floor(physicalBytes/4096),
        options.regionalSettings?.user,options.regionalSettings?.system,options.regionalSettings?.ui),'Wine process startup failed');
      if (!startupVA) initializeEnvironment(processors);
      for (const [handle,flags] of options.childLaunch?.sections ?? []) {
        const status=core.inheritSection(handle,flags);
        check(!status,'Could not inherit section '+handle.toString(16)+' ('+(status>>>0).toString(16)+')');
      }
      if (options.wineGdiMemoryNamespace !== undefined) {
        // Diagnostic-only provider: one AMD64 initial Worker, never other threads or native DCs.
        const ns=options.wineGdiMemoryNamespace;
        const backing=options.wineGdiMemoryFixtureBacking ?? [0,0,0,0];
        check(!isI386(file) && !options.thread && (!options.execution || options.testWineGdiMemory === true) && Number.isSafeInteger(ns) && ns>0 && ns<=255 &&
          backing.length===4 && backing.every(n=>Number.isInteger(n) && n>=0 && n<=32) &&
          core.prepareWineGdiMemory(ns,...backing), 'Cannot initialize the opt-in Wine GDI memory provider');
      }
      guestReady=true;
      refreshClock();
    }
    check(!core.relocate_image(va),'Wine image relocation failed');
    if (tls) {
      // TLS directory fields are absolute VAs, rebased by the Wine relocation
      // pass. Validate them before the Wine loader dereferences them.
      function inImage(address, length, access) {
        check(address>=va && address+length<=va+BigInt(size), 'TLS address outside image in '+path);
        for (let left=length; left;) {
          const available=BigInt(PAGE) - (address % BigInt(PAGE));
          const chunk=left<available ? left : available;
          core.guestSpan(va,address-va,chunk,access);
          address+=chunk;
          left-=chunk;
        }
      }
      const templateStart=read(tls,8), templateEnd=read(tls+8,8);
      const index=read(tls+16,8), callbacks=read(tls+24,8);
      const zeroFill=BigInt(u32(tls+32));
      check(templateEnd>=templateStart && templateEnd-templateStart+zeroFill<=0xffffffffn,
        'Invalid TLS template size in '+path);
      if (templateStart || templateEnd) inImage(templateStart,templateEnd-templateStart,1);
      if (templateEnd!==templateStart || zeroFill || callbacks) inImage(index,4n,2);
      if (callbacks) {
        for (let slot=callbacks;;slot+=8n) {
          inImage(slot,8n,1);
          const thunk=core.gather(va,slot-va,8);
          if (!thunk) break;
          inImage(thunk,1n,4);
        }
      }
    }
    // Late system providers (including resource and graphics libraries) form
    // part of the packaged dependency graph just like eager system imports.
    const imagePath = path.toLowerCase();
    const packageImage = packaged && (/^c:\\windows\\system32\\[^\\/]+\.dll$/.test(imagePath) ||
      options.packageData.packageDirectories?.some(entry => imagePath.startsWith(entry.path.toLowerCase()+'\\')));
    const handle=core.register_image(va,core.imageNameVA(),!!packageImage,embedded);
    check(handle,'Cannot register '+path);
    if (!dll && !initialized) options.jit?.pages?.image(va,size);
    else if (dll && !bundled && source?.pages) options.jit?.pages?.image(va,size,source.handle);
    if (options.jit?.pulmu && !initialized && (bundled || !options.jit.pulmu.builtinsOnly)) {
      // The profile key is just a scheduling hint. Re-read the mapped
      // instructions after relocation and check them again before running.
      options.jit.pulmu.image(core, {
        base:va, entry, size, main:!dll, bundled,
        ...(options.jit.pulmu.trace && {name:path.split(/[\\/]/).at(-1)}),
        key:pulmuImageKey(bytes),
        unwind:dirs>3 ? dword(opt+136) : 0,
        unwindSize:dirs>3 ? dword(opt+140) : 0,
      });
    }
    images.push({base:va,end:va+BigInt(size),name:path.split(/[\\/]/).at(-1),verifiedFixture});
    return {va,entry,handle};
  }
  const stopped = Symbol('process exit'), threadStopped = Symbol('thread exit');
  const step=options.workerWait && core.stepWorker ? core.stepWorker : core.step;
  let exitCode;
  try {
    if (options.thread) {
      const thread = options.thread;
      if (thread.wow64) withModules32();
      core.__stack_pointer.value = thread.nativeStack;
      core.wineStackPointer.value = thread.wineStack;
      core.wineDataBase.value = thread.wineDataBase;
      core.threadState.value = thread.state;
      guestReady=true;
      refreshClock();
      if (options.waitResult) {
        // The Windows thread is still attached, including its TEB and TLS.
        core.finishWorkerWait(options.waitResult.kind,options.waitResult.status);
      } else {
        if (options.request({op:RPC_THREAD_START}).status) throw Error('Could not start thread');
        check(!core.attach_guest_thread(),'Wine thread TLS initialization failed');
      }
    } else {
      core.initializeProcessMemory?.();
      const primary=options.childLaunch?.primaryToken;
      if (primary) {
        check(primary instanceof Uint8Array && primary.length===core.tokenDataSize(),'Invalid process token');
        new Uint8Array(core.memory.buffer,Number(core.launchToken(0n)),primary.length).set(primary);
      }
      let exe;
      try {
        const path=options.imagePath ?? 'C:\\hello.exe';
        if(isI386(file)) {
          const host=options.libraries?.['wow64host.exe'];
          check(host instanceof Uint8Array,'Missing native WoW64 host');
          loadI386(file,path);
          exe=load(host,'wow64host.exe',false,true);
        } else {
          exe=load(file,path,false);
          // Windows maps ntdll immediately after the image, before binding
          // its imports. A suspended child also needs the mapping at ready().
          if (!options.filesystemFirst?.includes('ntdll.dll'))
            mapBuiltin(builtinNames.indexOf('ntdll.dll'),
              packaged || options.systemDllPaths ? 'c:\\windows\\system32\\ntdll.dll' : 'ntdll.dll');
        }
      } catch (error) {
        // A file rejected before init_process_done is a failed CreateProcessW.
        error.ntstatus ??= 0xc000007b; // STATUS_INVALID_IMAGE_FORMAT
        throw error;
      }
      options.ready?.((operation,size)=>{
        check(options.startupMemory && size>=CHILD_MEMORY_HEADER && size<=options.startupMemory.byteLength,
          'Invalid child memory request');
        const bytes=new Uint8Array(options.startupMemory,0,size);
        const offset=Number(core.childMemoryBuffer());
        new Uint8Array(core.memory.buffer,offset,size).set(bytes);
        const status=core.serviceChildMemory(operation,size);
        if (!status) bytes.set(new Uint8Array(core.memory.buffer,offset,size));
        return status;
      });
      if (options.initialToken) {
        const level=Atomics.load(new Uint32Array(options.initialToken,0,1),0);
        if (level) {
          const address=core.initialThreadToken(level);
          check(address,'Could not attach startup impersonation token');
          const bytes=core.tokenDataSize();
          new Uint8Array(core.memory.buffer,Number(address),bytes).set(new Uint8Array(options.initialToken,4,bytes));
        }
      }
      const status=core.bind_image(exe.handle,packaged);
      if (status && core.missing_dll()) {
        throw missingExport(core.missing_dll(),core.missing_symbol(),core.missing_importer(),core.missing_target());
      }
      check(!status,'Wine import binding failed');
      bootstrapNativeNls();
      const attached=core.attach_dependencies(exe.handle);
      if (attached) throw Error('DLL_PROCESS_ATTACH failed' +
        (attachFailure ? ' in ' + attachFailure : '') + ' (NTSTATUS 0x' + (attached>>>0).toString(16) + ')');
      core.enter(exe.va+BigInt(exe.entry),exe.va,0);
    }
    if (options.jit) return driveWorker();
    driveSlice(Infinity);
  } catch (error) { return finish(error); }

  function driveSlice(deadline) {
    // The previous slice may have ended in a blocking server call.
    refreshClock();
    do {
      const result=step();
      if (options.workerWait && (result===STEP_WAIT_PAIR || result===STEP_WAIT_SINGLE)) {
        const handle=core.workerWaitHandle(result)>>>0,arg=core.workerWaitArg(result);
        const wait=result===STEP_WAIT_PAIR ? waitPair(handle,arg) : {op:RPC_OBJECT_WAIT,handle,timeout:Number(arg)};
        // Only a clean outer native stack and entirely reconstructible
        // worker-local state can move to a fresh Wasm instance.
        const t=options.thread;
        const canRelease=core.threadState.value===t.state && core.__stack_pointer.value===t.nativeStack &&
          core.wineStackPointer.value===t.wineStack && core.wineDataBase.value===t.wineDataBase &&
          !images.length && !bundledImages.size && !localeDataPath && !codePages.size &&
          !readWindow && !seekPosition && !sectionLease && !fileViewReleases.length;
        core.finishWorkerWait(result,options.workerWait(wait,canRelease ? result : 0));
        continue;
      }
      if (result===2 || result===3) {
        const code = core.exitCode();
        if ((!options.thread && result===2) || !options.request) core.RtlExitUserProcess(code);
        core.RtlExitUserThread(code);
      }
      if (result !== 0) throw Error(cpuName+' event '+(-result)+' at '+location(core.pc()));
      // One quantum has committed all registers and released its stripes.
      // A promotion can arrive from another worker without a local job.
      // Yield to its message before starting another quantum in Tier 1.
      if ((options.jit?.pages?.promotions || options.jit?.baseline?.pending?.()) &&
          options.jit.hasNotifications()) return;
    } while (!options.jit || performance.now()<deadline);
  }
  async function driveWorker() {
    try {
      if (options.jit.pulmu?.trace || options.jit.traceCpu) core.tracePulmu();
      for (;;) {
        const deadline = options.jit.pulmu && !options.jit.pulmu.builtinsOnly ? performance.now()+4 : undefined;
        options.jit.install(core, deadline);
        options.timing?.resume();
        try { driveSlice(deadline ?? performance.now()+4); }
        finally { options.timing?.pause(); }
        pulmuProcessor?.report?.();
        options.execution.release();
        try {
          if (options.jit.hasNotifications()) {
            // Let queued module messages run without the nested timer clamp.
            if (globalThis.scheduler?.postTask) await scheduler.postTask(() => {});
            else await new Promise(resolve => setTimeout(resolve,0));
          }
        }
        finally { options.execution.acquire(); }
      }
    } catch (error) { return finish(error); }
  }
  function finish(error) {
    options.execution?.releaseCpuLease?.();
    options.jit?.pulmu?.report(core,true);
    pulmuProcessor?.report?.(true);
    if (options.wineGdiMemoryNamespace !== undefined && !options.thread)
      core.closeWineGdiMemory();
    if (error === stopped) return exitCode;
    if (error === threadStopped) {
      if (options.thread) {
        options.execution.beginMapping();
        try { core.freeThread(); }
        finally { options.execution.endMapping(); }
      }
      return;
    }
    throw error;
  }
}
