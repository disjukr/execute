// Test page only. Shares the same ordinary graphics Worker and establishes
// its private compiler channel; never exposes a guest WGSL input.
let nextId=0;
function requests(port) {
  const pending=new Map();
  port.addEventListener("message",({data})=>pending.get(data?.id)?.(data));
  port.start?.();
  return (fields,transfer=[])=>new Promise((resolve,reject)=>{
    const id=++nextId;
    const timer=setTimeout(()=>{
      pending.delete(id);
      reject(Error("SDK shader fixture request timed out"));
    },6000);
    pending.set(id,data=>{
      clearTimeout(timer);
      pending.delete(id);
      if (data.error) reject(Object.assign(Error(data.error),{code:data.code ?? "invalid-input"}));
      else resolve(data);
    });
    try { port.postMessage({id,...fields},transfer); }
    catch(error) { clearTimeout(timer);pending.delete(id);reject(error); }
  });
}

export async function startSdkStageFixture(worker,wasm) {
  await new Promise((resolve,reject)=>{
    const timer=setTimeout(()=>reject(Error("SDK shader renderer did not become ready")),6000);
    worker.addEventListener("message",function ready({data}) {
      if (data?.stageFixtureReady!==true) return;
      worker.removeEventListener("message",ready);
      clearTimeout(timer);
      resolve();
    });
  });
  const control=new MessageChannel(), shared=new MessageChannel();
  const compilerWorker=new Worker("/graphics/stage-compiler-worker.js",{type:"module"});
  const compiler=requests(compilerWorker), graphics=requests(control.port1);
  const close=()=>{
    control.port1.close();
    compilerWorker.terminate();
  };
  try {
    worker.postMessage({stageFixture:true,port:control.port2},[control.port2]);
    await graphics({op:"bind-compiler",port:shared.port1},[shared.port1]);
    await compiler({op:"initialize",wasm,port:shared.port2},[wasm,shared.port2]);
  } catch(error) {
    close();
    throw error;
  }
  return {
    async create(owner,{bytes,kind,persistent,layout}) {
      // The process has already validated and copied the guest bytes. Own
      // this detached transfer independently of its provider's buffer.
      const owned=new Uint8Array(bytes).buffer;
      const response=await compiler({op:"sdk",owner,bytes:owned,kind,persistent,desc:layout ?? null},[owned]);
      if (!persistent) {
        if (response.validated!==true) throw Error("Unexpected SDK validation publication");
        return undefined;
      }
      if (!response.handle) throw Error("No persistent shader handle");
      return response.handle;
    },
    pipeline(owner,vertex,pixel,layout) { return graphics({op:"pipeline",owner,vertex,pixel,layout}); },
    release(owner,handle) { return graphics({op:"release",owner,handle}); },
    counts(owner) { return graphics({op:"counts",owner}); },
    close,
  };
}
