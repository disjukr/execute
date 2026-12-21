// SPDX-License-Identifier: GPL-2.0-or-later
import type { TcpConnection } from "../browser/network";

// Only guest DNS sees these aliases. The transport accepts a pinned site
// index, never the synthetic address. Preserve the existing LAN addresses
// and use the private 10/8 range for sessions that outgrow that subnet.
export function pinnedSites(initial: string[]) {
  const first=16,lanSize=255-first;
  const names=new Map<string,string>(),indices=new Map<number,string>();
  const peers=new Map<string,{name:string,index:number}>();
  function add(name:string,index:number) {
    if (!Number.isSafeInteger(index) || index<0) return;
    if (indices.has(index)) return indices.get(index)===name ? names.get(name) : undefined;
    if (names.has(name)) return;
    const n=peers.size,host=n-lanSize+1;
    if (host>=0xffffff) return; // The next address would be the 10/8 broadcast.
    const address=n<lanSize ? "192.0.2."+(first+n) : "10."+(host>>>16)+"."+((host>>>8)&255)+"."+(host&255);
    indices.set(index,name);
    names.set(name,address);
    peers.set(address,{name,index});
    return address;
  }
  initial.forEach(add);
  return {add,resolve:(name:string)=>names.get(name),peer:(ip:string)=>peers.get(ip)};
}

// Multiplex pulls so idle TCP sockets do not consume the HTTP/1 connection
// pool. Allow a second batch when fresh readers join an outstanding poll.
// Each stream grants credit for one chunk at a time.
export function siteReaders(request: typeof fetch = fetch) {
  type Reader = (bytes?: Uint8Array | null, error?: unknown) => void;
  const pending = new Map<string,Reader>();
  const reading = new Set<string>();
  let active = 0, scheduled = false;
  function schedule() {
    if (scheduled || active>=2 || !pending.size) return;
    scheduled = true;
    queueMicrotask(()=>{
      scheduled = false;
      const ids:string[]=[];
      for (const id of pending.keys()) {
        if (!reading.has(id)) ids.push(id);
        if (ids.length===16) break;
      }
      if (!ids.length) return;
      for (const id of ids) reading.add(id);
      active++;
      void read(ids);
      if (ids.length===16) schedule();
    });
  }
  async function read(ids:string[]) {
    try {
      const response = await request("peer/read", { method:"POST", headers:{"X-Connections":ids.join(",")} });
      if (response.status===204) {
        // Rotate idle batches when the browser has many open connections.
        for (const id of ids) {
          const reader = pending.get(id);
          if (!reader) continue;
          pending.delete(id);
          pending.set(id,reader);
        }
        return;
      }
      const id = response.headers.get("X-Connection");
      if (!id || !ids.includes(id)) throw Error("Unexpected TCP socket on read");
      const bytes = response.status===200 ? new Uint8Array(await response.arrayBuffer()) : null;
      const notify = pending.get(id);
      pending.delete(id);
      notify?.(bytes, response.status===200 || response.status===410 ? undefined : Error("TCP read failed"));
    } catch (error) {
      for (const id of ids) {
        const notify = pending.get(id);
        pending.delete(id);
        notify?.(null,error);
      }
    } finally {
      for (const id of ids) reading.delete(id);
      active--;
      // Give an active stream's next pull a chance to join the same batch.
      await Promise.resolve();
      schedule();
    }
  }
  return {
    pull(id: string,controller: ReadableStreamDefaultController<Uint8Array>) {
      return new Promise<void>(resolve => {
        pending.set(id,(bytes,error)=>{
          if (error) controller.error(error);
          else if (bytes) controller.enqueue(bytes);
          else if (bytes===null) controller.close();
          resolve();
        });
        schedule();
      });
    },
    cancel(id: string,streamCancelled: boolean) {
      const notify=pending.get(id);
      pending.delete(id);
      notify?.(streamCancelled ? undefined : null);
    },
  };
}

export async function siteConnection(index: number, signal: AbortSignal, readers: ReturnType<typeof siteReaders>, port=443): Promise<TcpConnection> {
  if (port!==443 && port!==80) throw Error("Unsupported web port");
  const base = "peer/" + index + (port===80 ? "/http/" : "/");
  const response = await fetch(base, { method:"POST", signal });
  const id = response.headers.get("X-Connection") ?? "";
  if (!response.ok || !id) throw Error("Connection refused (" + response.status + ")");
  const path = base + id;
  let closed = false;
  function close() {
    if (closed) return;
    closed = true;
    readers.cancel(id,false);
    signal.removeEventListener("abort",close);
    fetch(path, { method:"DELETE" }).catch(() => {});
  }
  if (signal.aborted) { close(); signal.throwIfAborted(); }
  signal.addEventListener("abort",close,{once:true});
  async function write(bytes: Uint8Array) {
    const result = await fetch(path, { method:"POST", signal, body:new Uint8Array(bytes) });
    if (!result.ok) throw Error("Connection lost");
  }
  const readable = new ReadableStream<Uint8Array>({
    pull(controller) {
      if (closed) return controller.close();
      return readers.pull(id,controller);
    },
    cancel() { readers.cancel(id,true); close(); },
  });
  return { readable, close,
    writable:new WritableStream({write, close:() => write(new Uint8Array()), abort:close}) };
}
