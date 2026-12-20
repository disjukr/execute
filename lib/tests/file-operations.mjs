// Windows sharing and write offsets span independent process groups on one adapter.
import assert from "node:assert/strict";
import { guestFiles } from "../browser/guest-files.ts";
import { memoryFileSystem } from "../browser/file-system.ts";

{
  const fs=memoryFileSystem({"D:\\資料\\one":new Uint8Array()});
  assert.deepEqual(fs.stat("d:\\",{driveType:true}),{kind:"directory",driveType:"ramdisk"});
  assert.deepEqual(fs.stat("D:\\"),{kind:"directory"});
  assert.deepEqual(fs.stat("D:\\資料",{driveType:true}),{kind:"directory"});
  assert.equal(fs.stat("E:\\",{driveType:true}),undefined);
}

{
  const fs=memoryFileSystem({"C:\\folder\\test.txt":Uint8Array.of(1)});
  const session=guestFiles(fs);
  const open=(path,allowDirectory)=>session.request(1,{op:"fileOpen",path,mode:3,
    directoryOnly:true,allowDirectory,access:0x80,share:7});
  assert.equal((await open("C:\\folder\\test.txt",true)).status,267);
  assert.equal((await open("C:\\folder\\test.txt",false)).status,267);
  assert.equal((await open("C:\\folder",false)).status,3);
  assert.equal((await open("C:\\folder",true)).status,0);
  session.release();
}

{
  assert.equal(memoryFileSystem().diskSpace,undefined);
  for (const capacity of [-1,1.5,Number.MAX_SAFE_INTEGER+1])
    assert.throws(()=>memoryFileSystem({},{capacity}),RangeError);
  const storage=memoryFileSystem({"C:\\save":new Blob(["ab"])},{capacity:4});
  const session=guestFiles(storage);
  const buffer=new SharedArrayBuffer(24);
  const available=async (path="C:\\")=>{
    const {status}=await session.request(1,{op:"fileDiskSpace",path,buffer});
    assert.equal(status,0);
    const [available,total,free]=new BigUint64Array(buffer);
    assert.equal(total,4n);
    assert.equal(available,free);
    return available;
  };
  assert.equal(await available(),2n);
  assert.equal(storage.diskSpace("C:\\missing"),undefined);
  assert.throws(()=>storage.writeFile("C:\\missing\\new",new Uint8Array(3)),{name:"QuotaExceededError"});
  assert.equal(storage.stat("C:\\missing"),undefined);
  assert.equal(storage.createHardLink("C:\\link","C:\\save"),"created");
  assert.equal(await available(),2n);
  const {values:[handle]}=await session.request(1,{op:"fileOpen",path:"C:\\link",mode:3,access:0xc0000000,share:3});
  const resize=length=>session.request(1,{op:"fileSetEof",handle,length});
  assert.equal((await resize(4)).status,0);
  assert.equal(await available(),0n);
  assert.equal((await resize(5)).status,112);
  assert.equal((await session.request(1,{op:"fileWrite",handle,offset:4,bytes:Uint8Array.of(1)})).status,112);
  assert.deepEqual([...storage.readFile("C:\\save")],[97,98,0,0]);
  assert.equal((await resize(1)).status,0);
  session.release();
  assert.equal(storage.deleteFile("C:\\link"),"deleted");
  assert.equal(storage.diskSpace("C:\\").free,3n);
  storage.writeFile("C:\\overwritten",new Uint8Array(3));
  assert.equal(storage.moveFile("C:\\save","C:\\overwritten",true),"moved");
  assert.equal(storage.diskSpace("C:\\").free,3n);
  storage.removeFile("C:\\overwritten");
  assert.equal(storage.diskSpace("C:\\").free,4n);
}

let contents;
let rejectWrite = false;
const fs = {
  readFile: () => contents,
  async writeFile(_, replacement) {
    await Promise.resolve();
    if (rejectWrite) throw Error("storage unavailable");
    contents = replacement;
  },
};
const first = guestFiles(fs),
  second = guestFiles(fs);
const open = (session, mode, access = 0xc0000000, share = 3) =>
  session.request(1, { op: "fileOpen", path: "C:\\save", access, share, mode });
const write = (session, handle, ...bytes) =>
  session.request(1, {
    op: "fileWrite",
    handle,
    bytes: Uint8Array.from(bytes),
  });

// DuplicateHandle in a second process keeps the open file and cursor
// alive, with independent access checks and no path reopen.
{
  const path="C:\\stream.bin", fs=memoryFileSystem({[path]:Uint8Array.of(3,5,7)});
  const files=guestFiles(fs);
  const {values:[source]}=await files.request(1,{op:"fileOpen",path,access:0xc0000000,share:0,mode:3});
  const duplicate={op:"fileDuplicate",handle:source,target:2,access:0x80000000,options:0,inherit:true};
  assert.equal((await files.request(2,duplicate)).status,6);
  const {values:[reader]}=await files.request(1,duplicate);
  assert.equal((await files.request(1,{op:"fileObject",handle:reader,kind:0})).status,6);
  assert.deepEqual((await files.request(2,{op:"fileObject",handle:reader,kind:0})).values,[0x120089,2,2,2]);
  const flag=flags=>files.request(2,{op:"fileFlags",handle:reader,mask:2,flags});
  assert.deepEqual((await flag(2)).values,[1]);
  assert.equal((await files.request(2,{op:"fileClose",handle:reader})).status,5);
  assert.equal((await files.request(2,{...duplicate,handle:reader,options:3})).status,5);
  assert.deepEqual((await flag(0)).values,[3]);
  assert.equal((await files.request(2,{...duplicate,handle:reader,access:0x40000000})).status,5);
  assert.equal((await files.request(2,{op:"fileWrite",handle:reader,bytes:Uint8Array.of(0)})).status,5);
  const read=(pid,handle)=>files.request(pid,{op:"fileBeginRead",handle,count:1});
  assert.deepEqual((await read(1,source)).bytes,Uint8Array.of(3));
  assert.deepEqual((await read(2,reader)).bytes,Uint8Array.of(5));
  const {values:[moved]}=await files.request(2,{...duplicate,handle:reader,target:3,options:3});
  assert.equal((await read(2,reader)).status,6);
  files.release(1);
  assert.deepEqual((await read(3,moved)).bytes,Uint8Array.of(7));
  const other=guestFiles(fs), reopen={op:"fileOpen",path,mode:3,access:1,share:3};
  assert.equal((await other.request(1,reopen)).status,32);
  files.release(3);
  assert.equal((await other.request(1,reopen)).status,0);
  other.release();
}

// Each process gets an independent grant at the same numeric handle.
// Inheriting the grant must neither reopen the file nor widen its rights.
{
  const path="C:\\child.dat",fs=memoryFileSystem({[path]:Uint8Array.of(2,4,6,8)});
  const files=guestFiles(fs);
  const open=(inherit)=>files.request(1,{op:"fileOpen",path,access:0x80000000,share:1,mode:3,inherit});
  const {values:[a]}=await open(true);
  const {values:[b]}=await open(false);
  const {values:[c]}=await open(true);
  const inherit=(from,target,handles=[])=>files.request(from,{op:"fileInherit",target,handles});
  const read=(pid,handle)=>files.request(pid,{op:"fileBeginRead",handle,count:1});
  assert.deepEqual((await inherit(1,2,[a,b,a])).values,[a]);
  assert.deepEqual((await inherit(1,3)).values,[a,c]);
  assert.equal((await read(2,b)).status,6);
  assert.equal((await read(2,c)).status,6);
  assert.equal((await files.request(2,{op:"fileWrite",handle:a,bytes:Uint8Array.of(1)})).status,5);
  assert.deepEqual((await read(1,a)).bytes,Uint8Array.of(2));
  assert.deepEqual((await read(2,a)).bytes,Uint8Array.of(4));
  assert.deepEqual((await files.request(2,{op:"fileFlags",handle:a,mask:1,flags:0})).values,[1]);
  assert.deepEqual((await inherit(2,4)).values,[]);
  assert.deepEqual((await inherit(3,5,[a])).values,[a]);
  assert.equal((await files.request(2,{op:"fileClose",handle:a})).status,0);
  assert.equal((await read(2,a)).status,6);
  files.release(1);
  assert.equal((await inherit(1,6)).status,6);
  assert.equal((await inherit(3,1)).status,6);
  assert.deepEqual((await read(3,a)).bytes,Uint8Array.of(6));
  files.release(3);
  const {values:[copy]}=await files.request(5,{op:"fileDuplicate",handle:a,target:5,access:0,options:3,inherit:false});
  assert.equal((await read(5,a)).status,6);
  assert.deepEqual((await read(5,copy)).bytes,Uint8Array.of(8));
  files.release();
}

// Image mapping can consume an execute-only file without widening ReadFile.
{
  const path="C:\\image.dll", files=guestFiles(memoryFileSystem({[path]:Uint8Array.of(77,90)}));
  const {values:[handle]}=await files.request(1,{op:"fileOpen",path,access:0x20,share:5,mode:3});
  const read={op:"fileBeginRead",handle,count:2,offset:0,seek:false};
  assert.equal((await files.request(1,read)).status,5);
  assert.equal((await files.request(1,{...read,executable:true,seek:true})).status,5);
  const image=await files.request(1,{...read,executable:true});
  assert.equal(image.status,0);
  assert.deepEqual(image.bytes,Uint8Array.of(77,90));
  assert.equal((await files.request(1,read)).status,5);
  files.release();
}

// An OVERLAPPED write on a synchronous handle advances the file pointer.
// An asynchronous handle uses the same offset without changing its pointer.
for (const asynchronous of [false,true]) {
  const path="C:\\journal", store=memoryFileSystem({[path]:Uint8Array.of(8,9)});
  const files=guestFiles(store);
  const {values:[handle]}=await files.request(1,{op:"fileOpen",path,access:0xc0000000,share:3,mode:3,asynchronous});
  const put=offset=>files.request(1,{op:"fileWrite",handle,offset,bytes:Uint8Array.of(1,2)});
  assert.deepEqual(await put(4),{status:0,values:[2]});
  assert.equal((await files.request(1,{op:"fileGetPosition",handle})).values[0],asynchronous ? 0 : 6);
  assert.equal((await put(-3)).status,87);
  assert.equal((await put(-1)).status,0);
  assert.deepEqual(await store.readFile(path),Uint8Array.of(8,9,0,0,1,2,1,2));
  files.release();
}

// A writer can recover from a missing parent by creating it. Preserve
// ACCESS_DENIED if metadata is unavailable or the directory already exists.
{
  const probes=[];
  let present=false;
  const session=guestFiles({
    readFile:()=>undefined,
    writeFile(path) { if (!present || !path.startsWith("C:\\missing\\")) throw Error("create failed"); },
    stat(path) {
      if (path === "C:\\denied\\file" || path === "C:\\exists\\file") return undefined;
      probes.push(path);
      if (path==="C:\\denied") throw Error("unavailable");
      if (path==="C:\\missing") return undefined;
      return {kind:path==="C:\\file" ? "file" : "directory"};
    },
  });
  const create=(name,mode=4)=>session.request(1,{op:"fileOpen",path:"C:\\"+name,access:0x40000000,share:3,mode});
  assert.equal((await create("missing\\file")).status,3);
  assert.equal((await create("denied\\file",1)).status,5);
  assert.equal((await create("exists\\file",2)).status,5);
  assert.equal((await create("file\\child")).status,3);
  assert.equal((await create("root")).status,5);
  present=true;
  assert.equal((await create("missing\\file")).status,0);
  assert.deepEqual(probes,["C:\\missing","C:\\denied","C:\\exists","C:\\file","C:\\"]);
  session.release();
}

// Existing contents are never needed to reject CREATE_NEW or to truncate.
// Preserve errors and the previous existence bit even for a zero-byte file.
{
  let info={kind:"file",size:0},probes=0,writes=0;
  const files=guestFiles({
    readFile(){ throw Error("discarded bytes were fetched"); },
    stat(){ return info; },
    probeRead(){ probes++; return info?.size; },
    writeFile(path,data){ assert.equal(data.length,0); writes++; }
  });
  assert.equal((await open(files,1)).status,80);
  const existing=await open(files,2);
  assert.deepEqual(existing.values.slice(1),[0,183]);
  await files.request(1,{op:"fileClose",handle:existing.values[0]});
  info={kind:"file",attributes:1,size:7777777};
  for (const mode of [2,5]) assert.equal((await open(files,mode)).status,5);
  info={kind:"directory"};
  assert.equal((await open(files,2)).status,5);
  info=undefined;
  assert.equal((await open(files,5)).status,2);
  const created=await open(files,2);
  assert.deepEqual(created.values.slice(1),[0,0]);
  assert.deepEqual([probes,writes],[1,2]);
  files.release();
}

// Absence of a mutation method does not imply an existing directory is
// missing or a missing file exists. Never infer an outcome on denied reads.
{
  const inspect = guestFiles({
    readFile() { throw Error("unexpected content read"); },
    async stat(path) {
      if (path === "C:\\existing") return {kind:"directory"};
      if (path === "C:\\file") return {kind:"file"};
      if (path === "C:\\denied") throw Error("unavailable");
    },
  });
  for (const [name, mkdir, remove] of [
    ["existing",183,5], ["file",183,5], ["missing",5,2], ["denied",5,5],
  ]) {
    const path = "C:\\" + name;
    assert.equal((await inspect.request(1,{op:"fileCreateDirectory",path})).status,mkdir);
    assert.equal((await inspect.request(1,{op:"fileDelete",path})).status,remove);
  }
  for (const op of ["fileCreateDirectory","fileDelete"])
    assert.equal((await first.request(1,{op,path:"C:\\unknown"})).status,5);
  inspect.release();
}

const created = await open(first, 1);
assert.equal(created.status, 0);
assert.equal((await open(second, 1)).status, 80);
assert.equal((await open(second, 3, 0x80000000, 0)).status, 32);
const handle = created.values[0];
const pathBuffer=new SharedArrayBuffer(64);
const pathRequest={op:"fileFinalPath",handle,opened:false,buffer:pathBuffer};
assert.deepEqual(await first.request(1,pathRequest),{status:0,values:[7]});
assert.equal(new TextDecoder("utf-16le").decode(new Uint8Array(pathBuffer,0,14)),"C:\\save");
assert.equal((await first.request(2,pathRequest)).status,6);
assert.equal((await write(first, handle, 1, 2, 3)).status, 0);
rejectWrite = true;
assert.notEqual((await write(first, handle, 4)).status, 0);
rejectWrite = false;
await write(first, handle, 5);
assert.deepEqual([...contents], [1, 2, 3, 5]);
const a = await open(first, 3, 4),
  b = await open(second, 3, 4);
await Promise.all([
  write(first, a.values[0], 6),
  write(second, b.values[0], 7),
]);
assert.deepEqual([...contents], [1, 2, 3, 5, 6, 7]);
// A synchronous positioned read is a single seek + read transaction. An
// asynchronous handle and section reads leave the handle's cursor alone.
for (const asynchronous of [false,true]) {
  const opened=await first.request(1,{op:"fileOpen",path:"C:\\save",access:0x80000000,share:3,mode:3,asynchronous});
  assert.equal(opened.status,0);
  const id=opened.values[0];
  const pos=async()=> (await first.request(1,{op:"fileGetPosition",handle:id})).values[0];
  const at=(offset,seek)=>first.request(1,{op:"fileBeginRead",handle:id,offset,count:3,seek});
  assert.deepEqual([...(await at(4,true)).bytes],[6,7]);
  const after=asynchronous ? 0 : 6;
  assert.equal(await pos(),after);
  assert.equal((await at(9,true)).bytes.length,0);
  assert.equal(await pos(),after);
  assert.deepEqual([...(await at(0,false)).bytes],[1,2,3]);
  assert.equal(await pos(),after);
  await first.request(1,{op:"fileClose",handle:id});
}
const truncator = (await open(second, 3)).values[0];
const range = async (session,handle,start,length,unlock=false) =>
  (await session.request(1,{op:"fileRangeLock",handle,start,length,unlock})).status;
assert.equal(await range(first,handle,0n,2n),0);
assert.equal(await range(first,handle,1n,1n),33);
assert.equal(await range(second,truncator,1n,2n),33);
assert.equal(await range(second,truncator,2n,1n),0);
assert.equal(await range(second,truncator,0n,2n,true),158);
assert.equal(await range(first,handle,0n,1n,true),158);
assert.equal((await write(second,truncator,9)).status,33);
assert.equal((await second.request(1,{op:"fileBeginRead",handle:truncator,count:1})).status,33);
assert.equal((await first.request(1,{op:"fileBeginRead",handle,count:1,offset:0})).status,0);
assert.equal(await range(first,handle,0n,2n,true),0);
assert.equal(await range(second,truncator,2n,1n,true),0);
const shared=(session,id)=>session.request(1,{op:"fileRangeLock",handle:id,
    start:0n,length:2n,unlock:false,shared:true});
assert.equal((await shared(first,handle)).status,0);
assert.equal((await shared(second,truncator)).status,0);
assert.equal((await second.request(1,{op:"fileBeginRead",handle:truncator,count:1,offset:0})).status,0);
assert.equal((await write(second,truncator,9)).status,33);
const blocked=first.request(1,{op:"fileRangeLock",handle,start:0n,length:2n,unlock:false,wait:true});
assert.equal(await range(first,handle,0n,2n,true),0);
assert.equal(await range(second,truncator,0n,2n,true),0);
assert.equal((await blocked).status,0);
assert.equal(await range(second,truncator,0n,2n),33);
assert.equal(await range(first,handle,0n,2n,true),0);
const high=1n<<57n, temporary=(await open(first,3)).values[0];
assert.equal(await range(first,temporary,high,3n),0);
assert.equal(await range(second,truncator,high+2n,1n),33);
assert.equal((await first.request(1,{op:"fileClose",handle:temporary})).status,0);
assert.equal(await range(second,truncator,high+2n,1n),0);
await second.request(1, { op: "fileBeginRead", handle: truncator, count: 2 });
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [2,0]);
assert.deepEqual((await second.request(1, { op: "fileBeginRead", handle: truncator, count: 3, offset: 0 })).bytes,
  Uint8Array.of(1,2,3));
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [2,0]);
const setEof = (handle, length) => second.request(1, { op: "fileSetEof", handle, length });
assert.equal((await setEof(b.values[0], 2)).status, 5); // Append-only handle
assert.equal((await setEof(truncator, 2)).status, 0);
assert.deepEqual([...contents], [1,2]);
rejectWrite = true;
assert.equal((await setEof(truncator, 1)).status, 5);
rejectWrite = false;
assert.deepEqual([...contents], [1,2]);
assert.equal((await setEof(truncator, 5)).status, 0);
assert.deepEqual([...contents], [1,2,0,0,0]);
const seek = (length) => second.request(1, { op: "fileSetPosition", handle: truncator, length });
assert.deepEqual((await second.request(1, { op: "fileGetSize", handle: truncator })).values, [5,0]);
assert.equal((await seek(0x100000003)).status, 0);
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [3,1]);
assert.equal((await second.request(1, { op: "fileBeginRead", handle: truncator, count: 1 })).bytes.length, 0);
assert.equal((await seek(-1)).status, 87);
assert.equal((await seek(2)).status, 0);
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [2,0]);
assert.equal((await second.request(2, { op: "fileSetEof", handle: truncator, length: 0 })).status, 6);
first.release();
second.release();
const next = guestFiles(fs);
assert.equal((await open(next, 5, 0x40000000, 0)).status, 0);
assert.equal(contents.length, 0);
next.release();
const readOnly = guestFiles({ readFile: fs.readFile });
assert.equal((await open(readOnly, 3)).status, 5);
const linked=guestFiles({
  readFile:()=>Uint8Array.of(1),
  resolveFileLink:path=>path==="C:\\Alias" ? "C:\\Target" : path,
});
const linkHandle=(await linked.request(1,{op:"fileOpen",path:"C:\\Alias",access:0x80000000,share:3,mode:3})).values[0];
for (const [opened,expected] of [[true,"C:\\Alias"],[false,"C:\\Target"]]) {
  const response=await linked.request(1,{...pathRequest,handle:linkHandle,opened});
  assert.equal(response.status,0);
  assert.equal(new TextDecoder("utf-16le").decode(new Uint8Array(pathBuffer,0,response.values[0]*2)),expected);
}
assert.equal((await linked.request(1,{op:"fileClose",handle:linkHandle})).status,0);
assert.equal((await linked.request(1,{...pathRequest,handle:linkHandle})).status,6);
linked.release();
const files = new Map([["c:\\source", Uint8Array.of(42)]]);
let finishMove;
const moving = new Promise(resolve => { finishMove = resolve; });
const movable = {
  readFile: path => files.get(path.toLowerCase()),
  async moveFile(source, destination) {
    await moving;
    files.set(destination.toLowerCase(), files.get(source.toLowerCase()));
    files.delete(source.toLowerCase());
    return "moved";
  },
};
const writer = guestFiles(movable), reader = guestFiles(movable);
const move = writer.request(1,{op:"fileMove",source:"C:\\source",destination:"C:\\destination",replaceExisting:false});
const readOpen = reader.request(1,{op:"fileOpen",path:"C:\\DESTINATION",mode:3,access:0x80000000,share:3});
finishMove();
assert.equal((await move).status,0);
const movedHandle = (await readOpen).values[0];
assert.deepEqual((await reader.request(1,{op:"fileBeginRead",handle:movedHandle,count:1})).bytes,Uint8Array.of(42));
assert.equal((await writer.request(1,{op:"fileMove",source:"C:\\destination",destination:"C:\\new",replaceExisting:false})).status,32);
writer.release();
reader.release();

const path="C:\\metadata";
const storage=memoryFileSystem({[path]:Uint8Array.of(19)});
const metadata=guestFiles(storage);
const readerHandle=(await metadata.request(1,{op:"fileOpen",path,mode:3,access:0x80000000,share:3})).values[0];
const attrsHandle=(await metadata.request(1,{op:"fileOpen",path,mode:3,access:0x100,share:3})).values[0];
const timestamps={op:"fileSetTimes",handle:attrsHandle,times:{lastWriteTime:133000000000000123n}};
assert.equal((await metadata.request(2,timestamps)).status,6);
assert.equal((await metadata.request(1,{...timestamps,handle:readerHandle})).status,5);
assert.equal((await metadata.request(1,timestamps)).status,0);
assert.equal((await metadata.request(1,{...timestamps,times:{lastWriteTime:0xffffffffffffffffn}})).status,0);
assert.equal(storage.stat(path).lastWriteTime,timestamps.times.lastWriteTime);
assert.equal((await metadata.request(1,{op:"fileSetAttributes",path,attributes:0x81})).status,0);
assert.equal(storage.stat(path).attributes,1);
assert.equal((await metadata.request(1,{op:"fileOpen",path,mode:3,access:0x40000000,share:3})).status,5);
assert.equal((await metadata.request(1,{op:"fileSetAttributes",path,attributes:0x80})).status,0);
assert.equal((await metadata.request(1,{op:"fileOpen",path,mode:3,access:0x40000000,share:3})).status,0);
metadata.release();

const name="C:\\source", alias="C:\\alias";
const sharedStore=memoryFileSystem({[name]:Uint8Array.of(1)});
const left=guestFiles(sharedStore), right=guestFiles(sharedStore);
const openLink=(session,path,access,share)=>session.request(1,{op:"fileOpen",path,mode:3,access,share});
assert.equal((await left.request(1,{op:"fileHardLink",path:alias,existing:name})).status,0);
assert.equal((await left.request(1,{op:"fileHardLink",path:"D:\\alias",existing:name})).status,17);
assert.equal((await left.request(1,{op:"fileHardLink",path:alias,existing:name})).status,183);
const lock=(await openLink(left,name,0x80000000,0)).values[0];
assert.equal((await openLink(right,alias,0x80000000,3)).status,32);
assert.equal((await right.request(1,{op:"fileDelete",path:alias})).status,32);
assert.equal((await left.request(1,{op:"fileClose",handle:lock})).status,0);
const appender=(await openLink(left,name,4,3)).values[0];
const otherAppender=(await openLink(right,alias,4,3)).values[0];
await Promise.all([write(left,appender,2),write(right,otherAppender,3)]);
assert.deepEqual(sharedStore.readFile(name),Uint8Array.of(1,2,3));
assert.equal(sharedStore.readFile(alias),sharedStore.readFile(name));
const statBuffer=()=>new SharedArrayBuffer(52);
const [originalInfo,aliasInfo]=[statBuffer(),statBuffer()];
assert.equal((await left.request(1,{op:"fileHandleStat",handle:appender,buffer:originalInfo})).status,0);
assert.equal((await right.request(1,{op:"fileHandleStat",handle:otherAppender,buffer:aliasInfo})).status,0);
assert.deepEqual(new Uint8Array(originalInfo),new Uint8Array(aliasInfo));
assert.equal(new DataView(aliasInfo).getUint32(40,true),2);
left.release();
right.release();
const remaining=guestFiles(sharedStore);
assert.equal((await remaining.request(1,{op:"fileDelete",path:name})).status,0);
assert.deepEqual(sharedStore.readFile(alias),Uint8Array.of(1,2,3));
const aliasHandle=(await openLink(remaining,alias,0x80000000,3)).values[0];
assert.deepEqual((await remaining.request(1,{op:"fileGetSize",handle:aliasHandle,withLinkCount:true})).values,[3,0,1]);
const remainingInfo=statBuffer();
assert.equal((await remaining.request(1,{op:"fileHandleStat",handle:aliasHandle,buffer:remainingInfo})).status,0);
assert.equal(new DataView(remainingInfo).getBigUint64(44,true),new DataView(aliasInfo).getBigUint64(44,true));
remaining.release();

// FILE_READ_ATTRIBUTES on a directory supports metadata without granting
// access to enumerate children or attempting to read a file body.
{
  let bodyReads=0;
  let volumeSerialNumber=0xfedcba98;
  const directories=guestFiles({
    stat:(_path,fields) => ({kind:"directory",attributes:0x02,size:4096,creationTime:17n,
      volumeSerialNumber:fields?.volumeSerialNumber ? volumeSerialNumber : undefined}),
    readFile() { ++bodyReads; },
  });
  const request=async fields=>directories.request(1,{handle:openedDir.values[0],...fields});
  const openedDir=await directories.request(1,{op:"fileOpen",path:"C:\\folder",directory:true,
    access:0x80,share:7,mode:3});
  assert.equal(openedDir.status,0);
  assert.deepEqual(await request({op:"fileGetSize",withLinkCount:true}),{status:0,values:[0,0,1,1]});
  const buffer=new SharedArrayBuffer(52);
  assert.deepEqual(await request({op:"fileHandleStat",buffer}),{status:0,values:[0x80,0,0,0x20]});
  const data=new DataView(buffer);
  assert.equal(data.getUint32(0,true),0x12);
  assert.equal(data.getBigUint64(4,true),17n);
  assert.equal(data.getUint32(28,true),volumeSerialNumber);
  volumeSerialNumber=0;
  assert.equal((await request({op:"fileHandleStat",buffer})).status,0);
  assert.equal(data.getUint32(28,true),0);
  const prior=new Uint8Array(buffer).slice();
  for (volumeSerialNumber of [0x100000000, -1, 0.5, NaN]) {
    assert.equal((await request({op:"fileHandleStat",buffer})).status,87);
    assert.deepEqual(new Uint8Array(buffer),prior);
  }
  assert.equal(data.getBigUint64(32,true),0n);
  assert.equal(data.getUint32(40,true),1);
  assert.ok(data.getBigUint64(44,true));
  assert.equal((await request({op:"fileBeginRead",count:1})).status,5);
  assert.equal((await request({op:"fileWrite",bytes:Uint8Array.of(42)})).status,5);
  assert.equal((await request({op:"fileQueryDirectory",mask:"*",type:12,buffer})).status,5);
  assert.equal((await request({op:"fileClose"})).status,0);
  assert.equal((await request({op:"fileHandleStat",buffer})).status,6);
  assert.equal(bodyReads,0);
  directories.release();
}
// Read-ahead may satisfy small reads locally only on snapshots. A second
// worker, lock, close or process exit reclaims the absolute shared cursor.
{
  const data=Uint8Array.from({length:72000},(_,i)=>i%251);
  const store={readFile:()=>new Blob([data])};
  const a=guestFiles(store),b=guestFiles(store);
  const handle=(await open(a,3,0x80000000,1)).values[0];
  const other=(await open(b,3,0x80000000,1)).values[0];
  const read=extra=>a.request(1,{op:"fileBeginRead",handle,count:3,...extra});
  const ahead=()=>({cursor:new BigInt64Array(new SharedArrayBuffer(24)).fill(-2n),
    bytes:new Uint8Array(new SharedArrayBuffer(65536))});
  const first=ahead();
  const whole={op:"fileRangeLock",handle:other,start:0n,length:0xffffffffffffffffn,unlock:false};
  assert.equal((await b.request(1,whole)).status,0);
  assert.equal((await read({offset:10})).status,33);
  assert.equal((await b.request(1,{...whole,unlock:true})).status,0);
  assert.equal((await b.request(1,{...whole,start:2n})).status,87);
  // Coordinating readers through a lock byte beyond EOF cannot make
  // immutable contents unreadable. Requests spanning that byte still fail.
  const outside={op:"fileRangeLock",handle:other,start:BigInt(data.length),length:1n};
  assert.equal((await b.request(1,{...outside,unlock:false})).status,0);
  assert.equal((await read({offset:data.length-1})).status,33);
  const ownerLock={op:"fileRangeLock",handle,start:2n,length:1n,unlock:false};
  assert.equal((await a.request(1,ownerLock)).status,0);
  assert.equal((await b.request(1,{...outside,start:4n,shared:true,unlock:false})).status,0);
  assert.deepEqual((await read({readAhead:first})).bytes,data.slice(0,3));
  assert.deepEqual([...first.cursor],[3n,0n,65536n]);
  assert.deepEqual(first.bytes,data.slice(0,65536));
  assert.equal(Atomics.compareExchange(first.cursor,0,3n,5100n),3n);
  // A new thread on the same handle must see position 5100. A worker
  // racing with the transfer cannot advance the old position afterwards.
  const next=ahead();
  assert.deepEqual((await read({readAhead:next})).bytes,data.slice(5100,5103));
  assert.equal(Atomics.compareExchange(first.cursor,0,5100n,5101n),-1n);
  assert.deepEqual([...next.cursor],[5103n,4096n,69632n]);
  assert.equal(Atomics.compareExchange(next.cursor,0,5103n,5110n),5103n);
  const lock=unlock=>b.request(1,{op:"fileRangeLock",handle:other,start:5110n,length:1n,unlock});
  assert.equal((await lock(false)).status,0);
  assert.equal(Atomics.load(next.cursor,0),-1n);
  assert.equal((await read({})).status,33);
  const excluded=ahead();
  assert.equal((await a.request(1,{op:"fileSetPosition",handle,length:0})).status,0);
  assert.deepEqual((await read({readAhead:excluded})).bytes,data.slice(0,3));
  assert.equal(excluded.cursor[0],-2n);
  assert.equal((await a.request(1,{op:"fileSetPosition",handle,length:5110})).status,0);
  assert.equal((await b.request(1,{...outside,unlock:true})).status,0);
  const positioned=ahead();
  assert.deepEqual((await read({offset:120,readAhead:positioned})).bytes,data.slice(120,123));
  assert.equal(positioned.cursor[0],-2n);
  assert.equal((await lock(true)).status,0);
  assert.deepEqual((await a.request(1,{op:"fileGetPosition",handle})).values,[5110,0]);
  const final=ahead();
  await a.request(1,{op:"fileSetPosition",handle,length:data.length-2});
  assert.deepEqual((await read({readAhead:final})).bytes,data.slice(-2));
  assert.equal(final.cursor[0],BigInt(data.length));
  assert.equal((await a.request(1,{op:"fileClose",handle})).status,0);
  assert.equal(final.cursor[0],-1n);
  const last=ahead();
  await b.request(1,{op:"fileBeginRead",handle:other,count:1,readAhead:last});
  b.release();
  assert.equal(last.cursor[0],-1n);
  for (const [share,asynchronous] of [[3,false],[5,false],[1,true]]) {
    const id=(await a.request(1,{op:"fileOpen",path:"C:\\save",access:0x80000000,share,mode:3,asynchronous})).values[0];
    const denied=ahead();
    assert.deepEqual((await read({handle:id,readAhead:denied})).bytes,data.slice(0,3));
    assert.equal(denied.cursor[0],-2n);
  }
  a.release();
}
// A provider-owned view can be sliced, reused or mutated after readFile.
// Read-only handles that exclude writers and replacement share one owned copy.
{
  const store=Uint8Array.of(70,1,2,3,4,71);
  let reads=0, probes=0;
  const files=guestFiles({
    readFile() { reads++; return store.subarray(1,5); },
    probeRead() { probes++; return 4; }
  });
  const handle=(await open(files,3,0x80000000,1)).values[0];
  store[2]=99;
  const other=(await open(files,3,0x80000000,1)).values[0];
  assert.deepEqual([reads,probes],[1,1]);
  const read=handle=>files.request(1,{op:"fileBeginRead",handle,count:3});
  const first=await read(handle);
  assert.deepEqual(first.bytes,Uint8Array.of(1,2,3));
  first.bytes.fill(44);
  assert.deepEqual((await read(other)).bytes,Uint8Array.of(1,2,3));
  assert.deepEqual((await files.request(1,{op:"fileGetSize",handle})).values,[4,0]);
  assert.equal(reads,1);
  files.release();
}
// A successful probe grants access. Opening and sizing a small file must
// not download the body. Later immutable range reads share a single window.
{
  let probes=0;
  const ranges=[];
  const files=guestFiles({
    readFile() { throw Error("unexpected small whole-file fetch"); },
    probeRead() { probes++; return 4; },
    readRange(path,offset,length) {
      ranges.push([offset,length]);
      return Uint8Array.of(1,2,3,4).slice(offset,offset+length).buffer;
    }
  });
  const handle=(await open(files,3,0x80000000,1)).values[0];
  const other=(await open(files,3,0x80000000,1)).values[0];
  assert.deepEqual((await files.request(1,{op:"fileGetSize",handle})).values,[4,0]);
  assert.equal(probes,2);
  assert.deepEqual(ranges,[]);
  const read=(handle,offset)=>files.request(1,{op:"fileBeginRead",handle,count:2,offset});
  assert.deepEqual((await read(handle,1)).bytes,Uint8Array.of(2,3));
  assert.deepEqual((await read(other,3)).bytes,Uint8Array.of(4));
  assert.deepEqual(ranges,[[0,4]]);
  files.release();
}
// An offset can be held locally on a shared-writer handle. The bytes cannot.
// A competing operation atomically revokes the old position before using it.
{
  const data=Uint8Array.from({length:80000},(_,i)=>i%251);
  const reads=[];
  const files=guestFiles({
    readFile() { throw Error("unexpected whole file read"); },
    probeRead:()=>data.length,
    readRange(_path,start,count) {
      reads.push([start,count]);
      return data.slice(start,start+count).buffer;
    }
  });
  const handle=(await open(files,3,0x80000000,3)).values[0];
  const request=q=>files.request(1,{handle,...q});
  const offer=()=>new BigInt64Array(new SharedArrayBuffer(8)).fill(-1n);
  const a=offer(),b=offer();
  assert.equal((await request({op:"fileSetPosition",length:17,position:a})).status,0);
  assert.equal(Atomics.compareExchange(a,0,17n,79000n),17n);
  assert.deepEqual((await request({op:"fileGetPosition",position:b})).values,[79000,0]);
  assert.equal(Atomics.compareExchange(a,0,79000n,0n),-1n);
  assert.equal(Atomics.compareExchange(b,0,79000n,37n),79000n);
  const read=()=>request({op:"fileBeginRead",count:3,position:a});
  assert.deepEqual((await read()).bytes,data.slice(37,40));
  assert.equal(b[0],-1n);
  assert.equal(a[0],40n);
  data[37]=255;
  assert.equal(Atomics.compareExchange(a,0,40n,37n),40n);
  assert.deepEqual((await read()).bytes,Uint8Array.of(255,38,39));
  assert.deepEqual(reads,[[37,3],[37,3]]);
  assert.equal(Atomics.compareExchange(a,0,40n,0x100000013n),40n);
  assert.deepEqual((await request({op:"fileGetPosition",position:a})).values,[19,1]);
  assert.equal((await read()).bytes.length,0);
  assert.equal(a[0],0x100000013n);
  assert.equal((await request({op:"fileClose"})).status,0);
  assert.equal(a[0],-1n);
  for (const cursor of [new BigInt64Array(1).fill(-1n),new Int32Array(new SharedArrayBuffer(4)).fill(-1),
                        new BigInt64Array(new SharedArrayBuffer(16)).fill(-1n)]) {
    const other=(await open(files,3,0x80000000,3)).values[0];
    await request({op:"fileGetPosition",handle:other,position:cursor});
    assert.equal(Number(cursor[0]),-1);
    await request({op:"fileClose",handle:other});
  }
  const asyncHandle=(await files.request(1,{op:"fileOpen",path:"C:\\save",access:0x80000000,share:3,mode:3,asynchronous:true})).values[0];
  await request({op:"fileGetPosition",handle:asyncHandle,position:b});
  assert.equal(b[0],-1n);
  const held=(await open(files,3,0x80000000,3)).values[0];
  await request({op:"fileGetPosition",handle:held,position:b});
  assert.equal(b[0],0n);
  files.release();
  assert.equal(b[0],-1n);
}
// Sequential reads may grow beyond one 64 KiB grant. Only the worker
// keeps that larger view, and a short tail must end exactly at EOF.
{
  const unit=65536, size=unit*5+13, ranges=[];
  const data=new Uint8Array(size);
  for(let i=0;i<size;i++) data[i]=i%251;
  const files=guestFiles({
    readFile() { throw Error("unexpected whole file read"); },
    probeRead:()=>size,
    readRange(_path,offset,count) {
      ranges.push([offset,count]);
      return data.slice(offset,offset+count).buffer;
    }
  });
  const handle=(await open(files,3,0x80000000,1)).values[0];
  const read=async (capacity,start,end)=>{
    const cursor=new BigInt64Array(new SharedArrayBuffer(24)).fill(-2n);
    const bytes=new Uint8Array(new SharedArrayBuffer(capacity));
    const result=await files.request(1,{op:"fileBeginRead",handle,count:4096,readAhead:{cursor,bytes}});
    assert.equal(result.status,0);
    assert.deepEqual(result.bytes,data.slice(start,start+4096));
    assert.deepEqual([...cursor],[BigInt(start+4096),BigInt(start),BigInt(end)]);
    assert.deepEqual(bytes.slice(0,end-start),data.slice(start,end));
    Atomics.store(cursor,0,BigInt(end));
    return cursor;
  };
  const first=await read(unit,0,unit);
  const next=await read(unit*2,unit,3*unit);
  assert.equal(first[0],-1n);
  const last=await read(unit*4,3*unit,size);
  assert.equal(next[0],-1n);
  assert.deepEqual(ranges,[[0,unit],[unit,unit*2],[unit*3,unit*2+13]]);
  assert.equal((await files.request(1,{op:"fileBeginRead",handle,count:1})).bytes.length,0);
  assert.equal(last[0],-1n);
  // A seek cannot grant an oversized window or leak its cursor.
  for(const bad of [unit-1,unit+1,unit*32]) {
    await files.request(1,{op:"fileSetPosition",handle,length:1000});
    const cursor=new BigInt64Array(new SharedArrayBuffer(24)).fill(-2n);
    const bytes=new Uint8Array(new SharedArrayBuffer(bad));
    const result=await files.request(1,{op:"fileBeginRead",handle,count:11,readAhead:{cursor,bytes}});
    assert.deepEqual(result.bytes,data.slice(1000,1011));
    assert.equal(cursor[0],-2n);
  }
  files.release();
}
// A large binary stream should not need one remote request per asset.
// Unpredictable offsets, file locks and sharing still take precedence.
{
  const unit=256*1024,size=unit*12+17;
  const data=new Uint8Array(size);
  for (let j=0;j<size;j++) data[j]=(j*13)%251;
  function source(miss) {
    const ranges=[];
    const files=guestFiles({
      readFile() {throw Error("unexpected whole file read");},
      probeRead:()=>size,
      readRange(path,start,count) {
        ranges.push([start,count]);
        if (ranges.length===(miss?.deferAt ?? 3) && miss?.promise) return miss.promise;
        if (ranges.length===3 && miss==="error") throw Error("range too large");
        if (ranges.length===3 && miss==="short") return data.slice(start,start+2).buffer;
        return data.slice(start,start+count).buffer;
      }
    });
    return {files,ranges};
  }
  const consume=async (files,handle,count,start,extra={})=>{
    const read=await files.request(1,{op:"fileBeginRead",handle,count,...extra});
    assert.equal(read.status,0);
    assert.deepEqual(read.bytes,data.slice(start,start+count));
  };
  {
    const {files,ranges}=source();
    const id=(await open(files,3,0x80000000,1)).values[0];
    await consume(files,id,unit,0);
    assert.deepEqual(ranges,[[0,unit]]);
    await consume(files,id,unit,unit);
    const readAhead={cursor:new BigInt64Array(new SharedArrayBuffer(24)).fill(-2n),
      bytes:new Uint8Array(new SharedArrayBuffer(65536))};
    await consume(files,id,17,2*unit,{readAhead});
    assert.equal(readAhead.cursor[0],-2n);
    await consume(files,id,7*unit,2*unit+17);
    await consume(files,id,2*unit,9*unit+17);
    await consume(files,id,2*unit,11*unit+17);
    assert.deepEqual(ranges,[[0,unit],[unit,unit],[unit*2,unit*8],[unit*10,unit*2+17]]);
    await consume(files,id,unit,size);
    assert.equal((await files.request(1,{op:"fileSetPosition",handle:id,length:71})).status,0);
    await consume(files,id,unit,71);
    assert.deepEqual(ranges.at(-1),[71,unit]);
    files.release();
  }
  {
    // Consume a cached block while the next is pending, then cross the
    // boundary without a second request for those bytes.
    const pending=Promise.withResolvers();
    const {files,ranges}=source({...pending,deferAt:4});
    const handle=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<3;i++) await consume(files,handle,unit,i*unit);
    assert.deepEqual(ranges.slice(2),[[unit*2,unit*8],[unit*10,unit*2+17]]);
    await consume(files,handle,7*unit,3*unit);
    const next=consume(files,handle,unit,10*unit);
    pending.resolve(data.slice(unit*10).buffer);
    await next;
    assert.equal(ranges.length,4);
    files.release();
  }
  {
    // Seek outside both retained blocks while the second one is in flight.
    // The read at the new position cannot start a third speculative I/O.
    const pending=Promise.withResolvers();
    const {files,ranges}=source({...pending,deferAt:4});
    const handle=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<3;i++) await consume(files,handle,unit,i*unit);
    assert.equal((await files.request(1,{op:"fileSetPosition",handle,length:71})).status,0);
    for (let i=0;i<2;i++) await consume(files,handle,unit,71+i*unit);
    assert.deepEqual(ranges.slice(4),[[71,unit],[71+unit,unit]]);
    pending.resolve(data.slice(unit*10).buffer);
    await consume(files,handle,unit,71+2*unit);
    assert.deepEqual(ranges.at(-1),[71+3*unit,8*unit]);
    files.release();
  }
  {
    // A failed look-ahead must not spoil bytes in the current block.
    const pending=Promise.withResolvers();
    const {files,ranges}=source({...pending,deferAt:4});
    const handle=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<3;i++) await consume(files,handle,unit,i*unit);
    assert.equal(ranges.length,4);
    pending.reject(Error("range too large"));
    await consume(files,handle,6*unit,3*unit);
    await consume(files,handle,2*unit,9*unit);
    assert.deepEqual(ranges.at(-1),[9*unit,2*unit]);
    files.release();
  }
  {
    // Teardown while waiting on a block prevents retrying a released handle.
    const pending=Promise.withResolvers();
    const {files,ranges}=source(pending);
    const handle=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<2;i++) await consume(files,handle,unit,i*unit);
    const read=files.request(1,{op:"fileBeginRead",handle,count:unit});
    await new Promise(resolve=>setImmediate(resolve));
    files.release();
    pending.reject(Error('closed'));
    assert.equal((await read).status,6);
    assert.equal(ranges.length,3);
  }
  {
    // A seek can abandon a request. Do not queue more speculative reads
    // until it settles, or reuse the abandoned bytes at the new position.
    const pending=Promise.withResolvers();
    const {files,ranges}=source(pending);
    const handle=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<2;i++) await consume(files,handle,unit,i*unit);
    assert.equal((await files.request(1,{op:"fileSetPosition",handle,length:71})).status,0);
    for (let i=0;i<2;i++) await consume(files,handle,unit,71+i*unit);
    assert.equal(ranges.length,5);
    pending.resolve(new ArrayBuffer(8*unit));
    await consume(files,handle,unit,71+2*unit);
    assert.deepEqual(ranges.slice(-2),[[71+2*unit,unit],[71+3*unit,8*unit]]);
    files.release();
  }
  for (const failure of ["short","error"]) {
    const {files,ranges}=source(failure);
    const id=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<3;i++) await consume(files,id,unit,i*unit);
    assert.deepEqual(ranges.slice(2),[[unit*2,unit*8],[unit*2,unit]]);
    files.release();
  }
  {
    const {files,ranges}=source();
    const id=(await open(files,3,0x80000000,3)).values[0];
    for (let i=0;i<3;i++) await consume(files,id,unit,i*unit);
    assert.deepEqual(ranges,[[0,unit],[unit,unit],[unit*2,unit]]);
    files.release();
  }
  {
    const {files,ranges}=source();
    const id=(await open(files,3,0x80000000,1)).values[0];
    const other=(await open(files,3,0x80000000,1)).values[0];
    for (let i=0;i<2;i++) await consume(files,id,unit,i*unit);
    assert.equal(await range(files,other,BigInt(2*unit),2n),0);
    assert.equal((await files.request(1,{op:"fileBeginRead",handle:id,count:unit})).status,33);
    assert.equal(ranges.length,3);
    assert.equal(await range(files,other,BigInt(2*unit),2n,true),0);
    await consume(files,id,unit,unit*2);
    assert.deepEqual(ranges.slice(2),[[unit*2,unit*8],[unit*10,unit*2+17]]);
    files.release();
  }
}
// Writable views keep their own reference after the source handle closes.
// Flush only the bytes changed through a view, including after a failed write.
{
  const storage=memoryFileSystem({"C:\\save":Uint8Array.of(1,2,3,4)});
  let fail=false;
  const files=guestFiles({...storage,writeFile(path,bytes) {
    if (fail) throw Error("disk unavailable");
    storage.writeFile(path,bytes);
  }});
  const read=(await open(files,3,0x80000000)).values[0];
  const id=(await open(files,3)).values[0];
  assert.equal((await files.request(1,{op:"fileMap",handle:read,length:8})).status,5);
  const map=await files.request(1,{op:"fileMap",handle:id,length:8});
  assert.deepEqual([...map.bytes],[1,2,3,4,0,0,0,0]);
  const handle=map.values[0];
  assert.equal((await files.request(1,{op:"fileMapClose",handle:id})).status,6);
  assert.equal((await files.request(1,{op:"fileClose",handle})).status,6);
  assert.equal((await files.request(2,{op:"fileMapClose",handle})).status,6);
  assert.equal((await open(files,2)).status,1224);
  assert.equal((await files.request(1,{op:"fileSetEof",handle:id,length:1})).status,1224);
  assert.equal((await write(files,id,42)).status,0);
  for (const file of [read,id]) assert.equal((await files.request(1,{op:"fileClose",handle:file})).status,0);
  assert.equal((await open(files,3,0xc0000000,0)).status,32);
  const flush=offset => files.request(1,{op:"fileMapWrite",handle,offset,bytes:map.bytes});
  assert.equal((await flush(1)).status,87);
  map.bytes[7]=63;
  fail=true;
  assert.notEqual((await flush(0)).status,0);
  fail=false;
  assert.equal((await flush(0)).status,0);
  assert.deepEqual([...storage.readFile("C:\\save")],[42,2,3,4,0,0,0,63]);
  assert.equal((await files.request(1,{op:"fileMapClose",handle})).status,0);
  assert.equal((await flush(0)).status,6);
  assert.equal((await open(files,3,0xc0000000,0)).status,0);
  files.release();
}
console.log(
  "Host write rejection, concurrent append, sharing, truncate, and atomic rename checks passed",
);
