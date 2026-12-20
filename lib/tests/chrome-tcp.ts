// SPDX-License-Identifier: GPL-2.0-or-later
import type { TcpConnection } from "../browser/network";

// Share one HTTP read across public TCP sockets. A pending pull represents
// one chunk of credit. Reads on another socket may proceed even while a
// server is idle or a consumer is busy decrypting its previous chunk.
export function siteReaders(request: typeof fetch = fetch) {
  type Reader = (bytes?: Uint8Array | null, error?: unknown) => void;
  const pending = new Map<string,Reader>();
  let reading = false;
  async function pump() {
    if (reading) return;
    reading = true;
    try {
      while (pending.size) {
        // Keep the header small even when many tabs have idle connections.
        // Rotate each batch so a group of idle sockets cannot starve a page.
        const ids = [...pending.keys()].slice(0,16);
        if (pending.size>ids.length) for (const id of ids) {
          const reader=pending.get(id)!;
          pending.delete(id);
          pending.set(id,reader);
        }
        const response = await request("peer/read", { method:"POST", headers:{"X-Connections":ids.join(",")} });
        if (response.status===204) continue;
        const id = response.headers.get("X-Connection");
        if (!id) throw Error("Missing TCP socket on read");
        const bytes = response.status===200 ? new Uint8Array(await response.arrayBuffer()) : null;
        const notify = pending.get(id);
        pending.delete(id);
        notify?.(bytes, response.status===200 || response.status===410 ? undefined : Error("TCP read failed"));
        // A waiting stream renews its pull in a microtask after notify
        // resolves. Let it join the tail of the next batch. Otherwise the
        // next POST can wait the full idle timeout between every two chunks.
        await Promise.resolve();
      }
    } catch (error) {
      for (const notify of pending.values()) notify(null,error);
      pending.clear();
    } finally {
      reading = false;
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
        void pump();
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
