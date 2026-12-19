// All requests travel through the guest's normal DNS, TCP and HTTP stack.
// The default test peer lives entirely in memory.
import type { ExecuteNetwork, TcpConnection } from "../browser/network";
import page from "./chrome-site.html?raw";
import graphic from "./chrome-graphic.svg?raw";
import icon from "./chrome-icon.svg?raw";
import memo from "./chrome-memo.html?raw";
import serviceWorker from "./chrome-service-worker.js?raw";

const ip = "192.0.2.2";
const images = "192.0.2.3";
const encoder = new TextEncoder();
export const downloadContent = "Hello, Chrome.\r\n안녕하세요, 크롬!\r\n";

type Peer="main" | "images" | "memo";
function serve(request: string, peer: Peer, upload?: Uint8Array) {
  const path = upload ? "/check-file" : /^GET (\/[^ ]*) HTTP\/1\.[01]\r\n/.exec(request)?.[1];
  const html = peer==="main" && (path === "/" || path === "/next");
  const json = peer==="main" && path === "/status";
  const attachment = peer==="main" && path === "/execute.txt";
  const svg = peer==="images" && path === "/graphic.svg" ? graphic : peer==="main" && path === "/icon.svg" ? icon : "";
  const script = peer==="memo" && path==="/sw.js";
  const expected=encoder.encode(downloadContent);
  const verified=upload?.length===expected.length && expected.every((value,i)=>upload[i]===value);
  const data = script ? serviceWorker : peer==="memo" && (path==="/" || path==="/shell") ? memo :
    upload ? (verified ? "match" : "different") : html ? page : attachment ? downloadContent :
    json ? JSON.stringify({message: "Connected to the local test server"}) : svg;
  const type = script ? "text/javascript" : attachment ? "text/plain" : json ? "application/json" : svg ? "image/svg+xml" : "text/html";
  const body = encoder.encode(data);
  const header = encoder.encode([
    "HTTP/1.1 " + (data ? "200 OK" : "404 Not Found"),
    "Content-Type: " + type + "; charset=utf-8",
    ...(attachment ? ['Content-Disposition: attachment; filename="execute.txt"'] : []),
    "Cache-Control: no-store",
    "Connection: close",
    "Content-Length: " + body.length, "", "",
  ].join("\r\n"));
  return { path, header, body };
}

function connection(signal: AbortSignal, onRequest: (path: string) => void, peer: Peer): TcpConnection {
  // Keep the raw bytes of a POST intact even if its header, body and UTF-8
  // characters arrive in separate TCP writes. The local test serves one
  // small request per connection and never forwards any file.
  const input=new Uint8Array(65536);
  let used=0, content=0, length=0, request="", closed=false;
  let receiver: ReadableStreamDefaultController<Uint8Array>;
  function close() {
    if (closed) return;
    closed = true;
    signal.removeEventListener("abort", close);
    receiver.close();
  }
  const readable = new ReadableStream<Uint8Array>({
    start(controller) { receiver = controller; },
    cancel() { closed = true; signal.removeEventListener("abort", close); },
  });
  signal.addEventListener("abort", close, { once: true });
  return {
    readable, close,
    writable: new WritableStream<Uint8Array>({
      async write(bytes) {
        if (closed || used+bytes.length>input.length) throw Error("Invalid HTTP request");
        input.set(bytes,used);
        const start=Math.max(0,used-3);
        used+=bytes.length;
        if (!content) {
          for (let i=start;i+3<used;i++) {
            if (input[i]===13 && input[i+1]===10 && input[i+2]===13 && input[i+3]===10) {
              content=i+4;
              break;
            }
          }
          if (!content) return;
          request=new TextDecoder().decode(input.subarray(0,content));
          if (peer==="main" && /^POST \/check-file HTTP\/1\.[01]\r\n/.test(request)) {
            length=Number(/\r\nContent-Length:\s*(\d+)\r\n/i.exec(request)?.[1]);
            if (!Number.isInteger(length) || length<1 || length>4096) throw Error("Invalid test upload");
          }
        }
        if (used<content+length) return;
        const { path, header, body } = serve(request,peer,length ? input.subarray(content,content+length) : undefined);
        if (path) onRequest(path);
        receiver.enqueue(header);
        // Exercise a pending receive after Chrome has consumed the headers.
        await new Promise(resolve => setTimeout(resolve, 80));
        if (closed) return;
        if (body.length) receiver.enqueue(body);
        close();
      },
      close, abort:close,
    }),
  };
}

// Share one HTTP read across public TCP sockets. A pending pull represents
// one chunk of credit. Reads on another socket may proceed even while a
// server is idle or a consumer is busy decrypting its previous chunk.
function siteReaders() {
  type Reader = (bytes?: Uint8Array | null, error?: unknown) => void;
  const pending = new Map<string,Reader>();
  let reading = false;
  async function pump() {
    if (reading) return;
    reading = true;
    try {
      while (pending.size) {
        const response = await fetch("peer/read", { method:"POST", headers:{"X-Connections":[...pending.keys()].join(",")} });
        if (response.status===204) continue;
        const id = response.headers.get("X-Connection");
        if (!id) throw Error("Missing TCP socket on read");
        const bytes = response.status===200 ? new Uint8Array(await response.arrayBuffer()) : null;
        const notify = pending.get(id);
        pending.delete(id);
        notify?.(bytes, response.status===200 || response.status===410 ? undefined : Error("TCP read failed"));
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

async function siteConnection(index: number, signal: AbortSignal, readers: ReturnType<typeof siteReaders>): Promise<TcpConnection> {
  const base = "peer/" + index + "/";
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

export function testNetwork(onRequest: (path: string) => void, initial: string[] = [], app?: "install" | "offline",
  youtubeMedia=false): ExecuteNetwork {
  const sites=initial.slice();
  const readers=siteReaders();
  if (app && sites.length) throw Error("The offline test cannot connect to public sites");
  const addresses = sites.map((_,index) => "192.0.2." + (16 + index));
  return {
    async getAdaptersInfo() {
      return [{ index: 7, type: 6, name: "execute", description: "Execute test network",
        physicalAddress: Uint8Array.of(2,0,0,0,0,1), gateway: "192.0.2.1",
        addresses: [{ ip: "192.0.2.8", mask: "255.255.255.0" }] }];
    },
    async resolve(host, {family}) {
      if (family === 6) return [];
      const name = host.toLowerCase();
      let index = sites.indexOf(name);
      if (index < 0 && youtubeMedia && /\.(googlevideo\.com|c\.youtube\.com)$/.test(name)) {
        const reply = await fetch("peer/media/" + encodeURIComponent(name), {method:"POST"});
        if (!reply.ok) return [];
        const id = await reply.json();
        if (!Number.isInteger(id) || id < initial.length || id >= initial.length + 24 ||
            (sites[id] && sites[id] !== name)) return [];
        index = id;
        sites[index] = name;
        addresses[index] = "192.0.2." + (16 + index);
      }
      if (index >= 0) {
        onRequest("DNS " + sites[index]);
        return [addresses[index]];
      }
      if (host.toLowerCase() === "images.execute.test") return [images];
      return host.toLowerCase() === "execute.test" ? [ip] : [];
    },
    async connectTcp(peer, signal) {
      signal.throwIfAborted();
      // This loopback address exists only in the guest. Never open a host
      // socket. After the first browser exits even the virtual peer is gone.
      if (app) {
        if (app==="install" && peer.ip==="127.0.0.1" && peer.port===8080)
          return connection(signal,onRequest,"memo");
        throw Error("Connection refused");
      }
      const index = addresses.indexOf(peer.ip);
      if (index >= 0 && peer.port === 443) {
        const target = "TCP " + sites[index] + ":443";
        try {
          const socket = await siteConnection(index,signal,readers);
          onRequest(target);
          return socket;
        } catch (error) {
          onRequest(target + " " + error);
          throw error;
        }
      }
      if ((peer.ip !== ip && peer.ip !== images) || peer.port !== 8080) throw Error("Connection refused");
      return connection(signal, onRequest, peer.ip===images ? "images" : "main");
    },
    async openUdp() { throw Error("No UDP service"); },
  };
}
