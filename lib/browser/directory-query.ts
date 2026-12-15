import type { ExecuteFileStat, ExecuteFileSystem } from "./file-system";

export interface DirectoryScan {
  names?: string[];
  mask?: string;
  index: number;
}

export interface DirectoryRequest {
  op: "fileQueryDirectory";
  handle: number;
  type: number;
  single: boolean;
  restart: boolean;
  mask: string;
  buffer: SharedArrayBuffer;
}

// NtQueryDirectoryFile receives DOS_STAR (<), DOS_QM (>) and DOS_DOT (")
// from Wine's Win32 mask conversion. Match without constructing a regex.
function matches(name: string, pattern: string) {
  if (pattern==="*") return true;
  const text=name.toUpperCase();
  let i=0, p=0, star=-1, retry=0, limit=text.length;
  while (i<text.length) {
    const token=pattern[p];
    if (token==="*" || token==="<") {
      star=p++;
      retry=i;
      const dot=token==="<" ? text.lastIndexOf(".") : -1;
      limit=dot<i ? text.length : dot+1;
    } else if (token===">") {
      p++;
      if (text[i]!==".") i++;
      else {
        while (pattern[p]===">") p++;
        if (p===pattern.length) i++;
      }
    } else if (token==="?" || (token==='"' ? "." : token)===text[i]) {
      p++;
      i++;
    } else if (star>=0 && retry<limit) {
      p=star+1;
      i=++retry;
    } else return false;
  }
  while (p<pattern.length && '*<>"'.includes(pattern[p])) p++;
  return p===pattern.length;
}

// Like Wine ntdll/unix/file.c, pack counted names and align successive
// entries on eight-byte boundaries. The first mask belongs to the handle.
export async function queryDirectory(fs: ExecuteFileSystem, path: string, scan: DirectoryScan, q: DirectoryRequest) {
  const offset=({1:64,2:68,3:94,12:12} as Record<number,number>)[q.type];
  if (!offset || !(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength<offset+2 ||
      q.buffer.byteLength>65536 || typeof q.mask!=="string") return {status:87};
  const first=!scan.names;
  const prefix=path.endsWith("\\") ? path : path+"\\";
  let metadata:(ExecuteFileStat | undefined)[]=[];
  if (first || q.restart) {
    const mask=scan.mask ?? (q.mask || "*");
    if (mask.length>255 || /[\\/:\0]/.test(mask)) return {status:50};
    let entries: string[] | undefined;
    if (fs.listDirectory) entries=await fs.listDirectory(path);
    else if (fs.stat && !/[*?<>"]/.test(mask) && mask!=="." && mask!=="..") {
      // A provider that only exposes exact paths need not grant enumeration.
      const info=await fs.stat(prefix+mask);
      entries=info ? [mask] : [];
      if (info) metadata.push(info);
    } else return {status:50};
    if (!entries) return {status:2};
    const pattern=mask.toUpperCase();
    scan.names=entries.filter(name=>name && name!=="." && name!==".." &&
      name.length<=255 && !/[\\/:\0]/.test(name) && matches(name,pattern));
    scan.mask=mask;
    scan.index=0;
  }
  const data=new DataView(q.buffer);
  let end=0, previous=0, index=scan.index;
  const names=scan.names!;
  while (index<names.length) {
    const name=names[index];
    const start=(end+7)&~7, bytes=name.length*2;
    if (end && start+offset+bytes>data.byteLength) break;
    if (q.type!==12 && !metadata.length) {
      if (!fs.stat) return {status:50};
      // Bound outstanding provider calls. Only query records that fit
      // in this request, keeping the order returned by listDirectory.
      let next=index+1, projected=start+offset+bytes;
      while (!q.single && next<names.length && next-index<8) {
        projected=((projected+7)&~7)+offset+names[next].length*2;
        if (projected>data.byteLength) break;
        next++;
      }
      metadata=await Promise.all(names.slice(index,next).map(leaf=>fs.stat!(prefix+leaf)));
    }
    const info=q.type===12 ? undefined : metadata.shift();
    if (q.type!==12 && !info) {
      index++;
      continue;
    }
    if (end) data.setUint32(previous,start-previous,true);
    previous=start;
    new Uint8Array(q.buffer,end,start+offset-end).fill(0);
    if (info) {
      const directory=info.kind==="directory";
      const size=BigInt(directory ? 0 : info.size ?? 0);
      data.setBigUint64(start+8,info.creationTime ?? 0n,true);
      data.setBigUint64(start+16,info.lastAccessTime ?? 0n,true);
      data.setBigUint64(start+24,info.lastWriteTime ?? 0n,true);
      data.setBigUint64(start+32,info.lastWriteTime ?? 0n,true);
      data.setBigUint64(start+40,size,true);
      data.setBigUint64(start+48,size,true);
      const attributes=((info.attributes ?? 0)&~0x10)|(directory ? 0x10 : 0);
      data.setUint32(start+56,attributes || 0x80,true);
    }
    data.setUint32(start+(q.type===12 ? 8 : 60),bytes,true);
    const chars=Math.min(name.length,(data.byteLength-start-offset)>>1);
    for (let i=0;i<chars;i++) data.setUint16(start+offset+i*2,name.charCodeAt(i),true);
    end=start+offset+chars*2;
    if (chars<name.length) {
      scan.index=index;
      return {status:234,values:[end]};
    }
    index++;
    if (q.single) break;
  }
  // A rejected provider call must leave the caller's continuation intact.
  scan.index=index;
  return end ? {status:0,values:[end]} : {status:first ? 2 : 259};
}
