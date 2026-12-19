// An I/O completion port belongs to the open file object, including any
// duplicated handles. Only the broker holds references to server objects.
export function createDiskCompletions(events) {
  const processes=new Map();
  function add(pid,handle,file) {
    let handles=processes.get(pid);
    if (!handles) processes.set(pid,handles=new Map());
    handles.set(handle,file);
    if (file) file.refs++;
  }
  function close(pid,handle) {
    const handles=processes.get(pid);
    if (!handles?.has(handle)) return;
    const file=handles.get(handle);
    handles.delete(handle);
    if (!handles.size) processes.delete(pid);
    if (file && !--file.refs && file.port) events.releasePort(file.port);
  }
  return {
    open(pid,handle,asynchronous) {
      add(pid,handle,asynchronous ? {refs:0,port:0,modes:0} : null);
    },
    duplicate(from,handle,to,copy,closeSource) {
      const file=processes.get(from)?.get(handle);
      if (file===undefined) return;
      add(to,copy,file);
      if (closeSource) close(from,handle);
    },
    close,
    release(pid) {
      const handles=processes.get(pid);
      if (handles) for (const handle of handles.keys()) close(pid,handle);
    },
    bind(pid,tid,handle,port,key) {
      const file=processes.get(pid)?.get(handle);
      if (file===undefined) return 6;
      if (!file || file.port || typeof key!=='bigint') return 87;
      const retained=events.retainPort(tid,port);
      if (!retained) return 6;
      file.port=retained;
      file.key=key;
      return 0;
    },
    modes(pid,handle,flags) {
      const file=processes.get(pid)?.get(handle);
      if (file===undefined) return 6;
      if (!file || flags&~3) return 87;
      // FILE_SKIP_SET_EVENT_ON_HANDLE has no effect on an explicit hEvent.
      file.modes|=flags;
      return 0;
    },
    needsPacket(pid,handle) {
      const file=processes.get(pid)?.get(handle);
      return !!file?.port && !(file.modes&1);
    },
    has(pid,handle) {
      return processes.get(pid)?.has(handle) ?? false;
    },
    pending(pid,handle,address,status,bytes) {
      // FILE_SKIP_COMPLETION_PORT_ON_SUCCESS applies only to requests
      // completed inline. A pending directory read always posts its result.
      const file=processes.get(pid)?.get(handle);
      if (file?.port) events.post(file.port,file.key,address,status,bytes);
    },
    success(pid,handle,address,bytes) {
      const file=processes.get(pid)?.get(handle);
      if (file?.port && !(file.modes&1))
        events.post(file.port,file.key,address,0,bytes);
    },
  };
}
