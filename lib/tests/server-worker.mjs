import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";
import { amd64DeferredLibraries, amd64Libraries } from "../browser/amd64-libraries.js";

function checkImageSnapshots(beginImageCapture,appendImagePart) {
  const openLibraries=new Map();
  const endpoints=new Map([[1,{openLibraries}]]);
  const source=new Uint8Array(new SharedArrayBuffer(55));
  for(let i=0;i<source.length;++i) source[i]=23+i;
  const first=beginImageCapture(endpoints,source.length);
  openLibraries.set(1,first);
  appendImagePart(first,source.subarray(0,10));
  const other=beginImageCapture(endpoints,source.length);
  assert.equal(other.image,null); // primary capture is still in flight
  appendImagePart(first,source.subarray(10));
  const same=beginImageCapture(endpoints,source.length);
  appendImagePart(same,source.subarray(0,32));
  appendImagePart(same,source.subarray(32));
  assert.equal(same.image,first.image);
  for(const i of [0,29,37,54]) {
    const changed=beginImageCapture(endpoints,source.length);
    source[i]^=0x7f;
    appendImagePart(changed,source.subarray(0,32));
    appendImagePart(changed,source.subarray(32,47));
    appendImagePart(changed,source.subarray(47));
    assert.notEqual(changed.image,first.image);
    assert.deepEqual([...changed.image],[...source]);
    source[i]^=0x7f;
    assert.deepEqual([...same.image],[...source]);
  }
  openLibraries.clear();
  assert.equal(beginImageCapture(endpoints,source.length).image,null);
}

async function checkDrawQueue(createDrawQueue) {
  const calls=[],failures=[];
  const queue=createDrawQueue(status=>failures.push(status));
  const replies=Array.from({length:8},()=>Promise.withResolvers());
  const send=index=>queue.submit(()=>{
    calls.push(index);
    return replies[index].promise;
  });
  for (let i=0;i<6;i++) assert.equal(await send(i),true);
  // Another thread cannot jump the queue while the window is full.
  const seventh=send(6);
  const flushed=queue.drain().then(ok=>{calls.push("flush");return ok;});
  const eighth=send(7);
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(calls,[0,1,2,3,4,5]);
  replies[0].resolve(0);
  assert.equal(await seventh,true);
  for (const i of [1,2,4,5,6]) replies[i].resolve(0);
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(calls,[0,1,2,3,4,5,6]);
  replies[3].resolve(0);
  assert.equal(await flushed,true);
  assert.equal(await eighth,true);
  assert.deepEqual(calls,[0,1,2,3,4,5,6,"flush",7]);
  replies[7].resolve(0xc0000008);
  assert.equal(await queue.drain(),true);
  assert.deepEqual(failures,[]);

  // Rejected host calls and invalid replies must fail the next fence.
  for (const [bad,expected] of [
    [()=>0xc000000d,0xc000000d],
    [()=>undefined,0xc0000001],
    [()=>Promise.reject(Error("closed")),0xc0000001],
    [()=>{throw Error("post");},0xc0000001],
  ]) {
    const done=Promise.withResolvers();
    const errors=[];
    const broken=createDrawQueue(status=>errors.push(status));
    await broken.submit(()=>done.promise);
    await broken.submit(bad);
    const exit=broken.drain();
    done.resolve(0);
    assert.equal(await exit,false);
    assert.deepEqual(errors,[expected]);
    assert.equal(await broken.submit(()=>assert.fail("draw after failure")),false);
    assert.equal(await broken.drain(),false);
    assert.equal(errors.length,1);
  }
}

export async function checkServerWorker(read) {
  // A viewer can be disposed during importScripts. A live caller must still
  // receive the original failure when a dependency is genuinely unavailable.
  for (const name of ["server-worker", "process-worker"]) {
    const events=[];
    const failure=new DOMException("process-services.js unavailable","NetworkError");
    const start=runInNewContext(read("assets/"+name+".js")+"\nonmessage",{
      importScripts() { throw failure; },
      postMessage(message) { events.push({...message}); },
      close() { events.push("closed"); },
    });
    assert.deepEqual(events,[]);
    await start({data:{}});
    assert.deepEqual(events,name==="server-worker"
      ? [{kind:"root",error:String(failure)},{kind:"drained"}]
      : [{kind:"exit",code:0xc0000142,error:String(failure)},"closed"]);
  }
  // Classic workers are built from standalone functions. Exercise each
  // emitted script separately so one bundle cannot supply a missing helper
  // in the other one.
  for (const file of ["process-services", "server-worker"]) {
    const server=file==="server-worker";
    const helpers=runInNewContext(read("assets/"+file+".js")+"\n({textureRows,volumeSpan"+
      (server ? ",volumeLevel,validVolumeFormat,validVolumeUpload,volumeTargetFormat,validVolumeTarget,validMipRange" : ",dxgiBcFormat")+"})",{importScripts(){}});
    for (const [format,stride] of [["rgba8unorm",4],["r8unorm",1],["a8unorm",1],
        ["rg8unorm",2],["r16float",2],["rg16float",4],["rgba16float",8],["rgba8unorm-srgb",4],["bgra8unorm-srgb",4]]) {
      const width=4,height=3,depth=2,row=width*stride,slice=height*row;
      assert.equal(helpers.textureRows(format,width,height).rowBytes,row);
      if (!server) continue;
      const texture={width,height,format,volumeDepth:depth,mipLevelCount:2};
      const box={format,x:0,y:0,z:0,depth,mipLevel:0,bytesPerSlice:slice};
      assert.equal(helpers.volumeLevel(texture,0).bytes,slice*depth);
      assert.equal(helpers.validVolumeUpload(texture,box,width,height,row,slice*depth),true);
      assert.equal(helpers.validVolumeUpload(texture,box,width,height,row,slice*depth-1),false);
    }
    for (const [id,format,size] of [[72,"bc1-rgba-unorm-srgb",8],[75,"bc2-rgba-unorm-srgb",16],[78,"bc3-rgba-unorm-srgb",16]]) {
      assert.equal(helpers.textureRows(format,8,4).rowBytes,2*size);
      if (!server) assert.equal(helpers.dxgiBcFormat(id),format);
    }
    const format="bc3-rgba-unorm";
    assert.equal(helpers.volumeSpan(4,8,2,17,40,format),73);
    if (server) {
      const texture={width:8,height:8,format,volumeDepth:2,mipLevelCount:4};
      const box={format,x:4,y:0,z:0,depth:2,mipLevel:0,bytesPerSlice:40};
      assert.equal(helpers.validVolumeFormat(format,8,8),true);
      assert.equal(helpers.validVolumeFormat(format,7,8),false);
      assert.equal(helpers.volumeLevel(texture,3).bytes,16);
      assert.equal(helpers.volumeTargetFormat(format),false);
      assert.equal(helpers.volumeTargetFormat("rgba16float"),true);
      const view={mipLevel:1,firstSlice:1,sliceCount:3};
      assert.equal(helpers.validVolumeTarget(8,3,view),true);
      assert.equal(helpers.validVolumeTarget(8,3,{...view,mipLevel:2}),false);
      assert.equal(helpers.validMipRange(3,{baseMipLevel:1,mipLevelCount:2}),true);
      assert.equal(helpers.validMipRange(3,{baseMipLevel:2,mipLevelCount:2}),false);
      assert.equal(helpers.validVolumeUpload(texture,box,4,8,17,73),true);
      assert.equal(helpers.validVolumeUpload(texture,{...box,x:1},4,8,17,73),false);
    } else assert.equal(helpers.dxgiBcFormat(77),format);
  }
  let now=30,wall=1000,elapsed=15,delay=12,scheduled=0;
  const timers=new Map(),polls=[];
  const {beginImageCapture,appendImagePart,createTimeoutPoller,createDrawReader,createDrawQueue,libraryKey,searchDirectories,wow64FilePath,fileOperationPath}=runInNewContext([
    read("assets/process-services.js"),read("assets/server-worker.js"),
    "({beginImageCapture,appendImagePart,createTimeoutPoller,createDrawReader,createDrawQueue,libraryKey,searchDirectories,wow64FilePath,fileOperationPath})",
  ].join("\n"),{
    importScripts(){},
    Date:{now:()=>wall},
    performance:{now:()=>now},
    setTimeout(callback,ms) {
      const id=++scheduled;
      timers.set(id,{callback,at:now+ms});
      return id;
    },
    clearTimeout(id) { assert.ok(timers.delete(id)); },
  });
  checkImageSnapshots(beginImageCapture,appendImagePart);
  await checkDrawQueue(createDrawQueue);
  const extended="\\\\?\\",cwd="C:\\work";
  assert.equal(fileOperationPath(extended+"d:\\Apps\\test\\package.json").path,"D:\\Apps\\test\\package.json");
  assert.equal(fileOperationPath(extended+"C:\\").directoryOnly,false);
  assert.equal(fileOperationPath(extended+"C:\\dir\\").directoryOnly,true);
  assert.equal(fileOperationPath("..\\file",cwd).path,"C:\\file");
  assert.equal(fileOperationPath("..\\file. ",cwd).path,"C:\\file");
  assert.equal(fileOperationPath(extended+"C:\\"+"abc\\".repeat(80)+"file").path.length,327);
  // Measured with CreateFileW(OPEN_EXISTING) and GetFileAttributesW on NTFS.
  // An extended path must never open its normalized counterpart by mistake.
  for (const [path,code] of [["UNC\\server\\share",123],["GLOBALROOT\\Device\\Null",123],
      ["C:relative",123],["C:\\folder\\..\\file",123],["C:\\folder\\.\\file",3],["C:\\a:b",123],
      ["C:\\folder\\NUL",2],["C:\\dir\\file.",2],["C:\\dir\\file ",2],["C:\\dir.\\file",3],
      ["C:\\folder\\*",123],["C:\\a/b",123],["C:\\folder\\\\file",123],["C:\\dir\\\\",123]]) {
    for (const base of [undefined,cwd])
      assert.throws(()=>fileOperationPath(extended+path,base),{code},path);
  }
  // An explicit mask replaces the process default, and each process owns
  // its directory cookies. Cwd never participates in restricted searches.
  const added=new Map([[1,"D:\\Libraries"],[2,"E:\\Modules"]]);
  const paths=(flags,altered,legacy,i386=false)=>Array.from(
    searchDirectories(flags,altered,"C:\\App",added,legacy,"C:\\Work",i386));
  const system32="C:\\windows\\system32";
  assert.deepEqual(paths(0),["C:\\App",system32,"C:\\Work"]);
  assert.deepEqual(paths(0,undefined,""),["C:\\App",system32]);
  assert.deepEqual(paths(0,"D:\\Alt\\foo.dll"),["D:\\Alt\\",system32,"C:\\Work"]);
  assert.deepEqual(paths(0x400,undefined,"more"),["E:\\Modules","D:\\Libraries","C:\\Work\\more"]);
  assert.deepEqual(paths(0x800,undefined,"more",true),["C:\\windows\\syswow64"]);
  assert.deepEqual(paths(0x1000),["C:\\App","E:\\Modules","D:\\Libraries",system32]);
  assert.deepEqual(paths(0x100,"D:\\Alt\\foo.dll"),["D:\\Alt\\"]);
  assert.deepEqual(paths(0xb00,"D:\\Alt\\foo.dll"),["D:\\Alt\\","C:\\App",system32]);
  const system = "C:\\Windows\\System32\\";
  const redirected = "C:\\Windows\\SysWOW64\\";
  assert.equal(wow64FilePath(system.slice(0,-1)),redirected.slice(0,-1));
  assert.equal(wow64FilePath("C:\\WINDOWS\\sYstEm32\\Test.INI"),"C:\\WINDOWS\\SysWOW64\\Test.INI");
  assert.equal(wow64FilePath("C:\\Windows\\regedit.exe"),redirected+"regedit.exe");
  assert.equal(wow64FilePath("C:\\Windows\\lastgood\\system32\\x"),"C:\\Windows\\lastgood\\SysWOW64\\x");
  for (const disabled of [true,false]) {
    assert.equal(wow64FilePath("C:\\Windows\\Sysnative",disabled),system.slice(0,-1));
    assert.equal(wow64FilePath("C:\\Windows\\Sysnative\\sub\\x",disabled),system+"sub\\x");
  }
  for (const suffix of ["cmd.exe","sub\\file.ini","drivers","drivers\\etc2\\hosts","catroot22","spool.dll"]) {
    assert.equal(wow64FilePath(system+suffix),redirected+suffix);
    assert.equal(wow64FilePath(system+suffix,true),system+suffix);
  }
  for (const dir of ["catroot","CatRoot2","DriverStore","drivers\\ETC","LogFiles","spool"])
    for (const suffix of ["","\\sub\\file"]) assert.equal(wow64FilePath(system+dir+suffix),system+dir+suffix);
  for (const path of ["D:\\Windows\\System32\\cmd.exe","C:\\Windows\\System32-old","C:\\Windows\\sysnative.dll",
                      "C:\\Windows\\regedit.exe.bak",redirected+"x.dll","C:\\App\\System32\\x"])
    assert.equal(wow64FilePath(path),path);
  for (const name of [...amd64Libraries,...amd64DeferredLibraries]) {
    const full = system + name.toUpperCase();
    const bareOnly = name === "icu.dll" || name === "atl.dll";
    assert.equal(libraryKey(name.toUpperCase(), false, false), name);
    assert.equal(libraryKey(full, false, false), bareOnly ? full.toLowerCase() : name);
    assert.equal(libraryKey(full, false, true), name);
    assert.equal(libraryKey(full, true, true), full.toLowerCase());
    assert.ok(read("assets/" + name).length, name);
  }
  for (const path of ["D:\\Apps\\DSOUND.DLL", system + "drivers\\oleacc.dll", system + "other.dll"])
    assert.equal(libraryKey(path, false, false), path.toLowerCase());
  assert.equal(libraryKey(system + "drivers\\Shcore.dll", false, false), (system+"drivers\\shcore.dll").toLowerCase());

  const poll=createTimeoutPoller({pollTimeouts(absolute,relative) {
    polls.push([absolute,relative]);
    return delay;
  }},()=>elapsed);
  function fire(id) {
    const {callback,at}=timers.get(id);
    timers.delete(id);
    now=at;
    callback();
  }

  poll();
  // Even if the browser timer can be reused, both clocks must reach the
  // kernel. A wall clock adjustment need not advance the relative clock.
  now+=2;
  wall-=200;
  delay=10;
  poll();
  delay=15;
  elapsed+=0.125;
  poll();
  assert.equal(scheduled,1);
  assert.deepEqual(polls,[
    [116444736010000000n,150000n],
    [116444736008000000n,150000n],
    [116444736008000000n,151250n],
  ]);
  delay=3;
  poll();
  assert.deepEqual([...timers.keys()],[2]);
  assert.equal(timers.get(2).at,35);
  delay=7;
  fire(2);
  assert.equal(timers.get(3).at,42);
  delay=0;
  poll();
  poll();
  assert.deepEqual([...timers.keys()],[4]);
  assert.equal(timers.get(4).at,35);
  delay=-1;
  fire(4);
  assert.equal(timers.size,0);
  delay=12;
  poll();
  assert.equal(timers.size,1);
  delay=-1;
  poll();
  poll();
  assert.equal(timers.size,0);

  // The shared slot is supplied by another thread. Never render from it
  // directly or overwrite the snapshot while a previous request owns it.
  const slot=new SharedArrayBuffer(12+1904);
  const draw=createDrawReader(slot);
  const words=new Uint32Array(slot,0,3);
  const payload=new Uint8Array(slot,12);
  words.set([7,0x10034,1904]);
  payload.fill(12);
  const first=draw(false);
  assert.deepEqual([first.command,first.resource,first.hwnd,first.bytes.length],[23,7,0x10034,1904]);
  assert.notEqual(first.bytes.buffer,slot);
  payload.fill(23);
  words[0]=8;
  assert.equal(draw(true),undefined);
  assert.equal(first.resource,7);
  assert.ok(first.bytes.every(b=>b===12));
  for (const length of [0,1807,1809,1903,1905,0xffffffff]) {
    words[2]=length;
    assert.equal(draw(false),undefined);
  }
  words[2]=1808;
  const second=draw(false);
  assert.equal(second.bytes.buffer.byteLength,1808);
  assert.ok(second.bytes.every(b=>b===23));
  words[2]=1904;
  const next=draw(false);
  assert.equal(next.resource,8);
  assert.equal(next.bytes.buffer,first.bytes.buffer);
  assert.ok(next.bytes.every(b=>b===23));
}
