// Attached only to the explicit test renderer. The same GPUDevice which owns
// normal graphics endpoint resources creates and validates these modules.
import {exact, reject, validId} from "./worker-contract.js";
import {checkTranslation, layoutFor, ownerToken, signatureKey, stageDigest} from "./stage-contract.js";

export function installShaderModuleFixture(worker) {
  let current, control, compiler, busy=false;
  const activeDevice=(token)=>{
    if (!current || current.token!==token) throw Error("Foreign shader device");
    if (current.lost) throw Error("Owning shader device was lost");
    return current;
  };
  function lookup(owner,handle,kind) {
    if (!exact(handle,["owner","slot","generation","kind"]) || handle.owner!==owner.token ||
        handle.kind!==kind || !validId(handle.slot) || !validId(handle.generation))
      throw Error("Foreign or incorrectly typed shader resource");
    const resource=owner.resources.get(handle.slot);
    if (resource?.generation!==handle.generation || resource.kind!==kind)
      throw Error("Stale shader resource");
    return resource;
  }
  function create(owner,kind,resource) {
    activeDevice(owner.token);
    if (owner.resources.size>=8) throw Error("Shader fixture resource budget exhausted");
    const {slot,generation}=owner.free.pop() ?? {slot:++owner.lastSlot,generation:1};
    owner.resources.set(slot,{generation,kind,...resource});
    return Object.freeze({owner:owner.token,slot,generation,kind});
  }

  async function compiled({data}) {
    if (busy) return reject(compiler,data?.id,"Renderer shader queue is full");
    busy=true;
    try {
      if (!exact(data,["id","owner","digest","compiler","stage","result"]) ||
          !validId(data.id) || data.compiler!==stageDigest || !/^[0-9a-f]{64}$/.test(data.digest) ||
          !ownerToken(data.owner)) throw Error("Untrusted shader compiler message");
      const owner=activeDevice(data.owner);
      checkTranslation(data.stage,data.result);
      if (owner.resources.size>=8) throw Error("Shader fixture resource budget exhausted");
      const module=owner.gpu.createShaderModule({code:data.result.wgsl});
      const errors=(await module.getCompilationInfo()).messages.filter(message=>message.type==="error");
      if (errors.length) throw Error("WebGPU shader module rejected");
      const {input,output}=data.result;
      const handle=create(owner,data.stage,{module,input,output,digest:data.digest});
      compiler.postMessage({id:data.id,handle});
    } catch(error) {
      reject(compiler,data?.id,error);
    } finally {
      busy=false;
    }
  }

  async function readControl({data}) {
    const send=(payload)=>control.postMessage({id:data?.id,...payload});
    if (!validId(data?.id)) return;
    if (busy) return send({error:"Renderer shader queue is full"});
    busy=true;
    try {
      if (data.op==="bind-compiler" && exact(data,["id","op","port"])) {
        if (compiler || !(data.port instanceof MessagePort)) throw Error("Invalid compiler channel");
        compiler=data.port;
        compiler.onmessage=compiled;
        send({ok:true});
      } else if (data.op==="layout" &&
          exact(data,["id","op","owner","vertex","desc"])) {
        const owner=activeDevice(data.owner);
        const vertex=lookup(owner,data.vertex,"vertex");
        const buffer=layoutFor(data.desc,vertex.input);
        send({handle:create(owner,"layout",{buffer,signature:signatureKey(vertex.input)})});
      } else if (data.op==="pipeline" &&
          exact(data,["id","op","owner","vertex","layout","pixel"])) {
        const owner=activeDevice(data.owner);
        const vertex=lookup(owner,data.vertex,"vertex"), pixel=lookup(owner,data.pixel,"pixel");
        const layout=lookup(owner,data.layout,"layout");
        if (layout.signature!==signatureKey(vertex.input)) throw Error("Mismatched shader signature");
        // Validation only: compile modules into an SDK-shaped pipeline on
        // the exact owning GPU; do not add a public Draw or pipeline API.
        await owner.gpu.createRenderPipelineAsync({
          layout:owner.gpu.createPipelineLayout({bindGroupLayouts:[]}),
          vertex:{module:vertex.module,entryPoint:"main",buffers:[layout.buffer]},
          fragment:{module:pixel.module,entryPoint:"main",targets:[{format:"bgra8unorm"}]},
          primitive:{topology:"triangle-list"},
        });
        activeDevice(owner.token);
        send({validated:true,owner:owner.token,vertexDigest:vertex.digest,pixelDigest:pixel.digest});
      } else if (data.op==="release" &&
          exact(data,["id","op","owner","handle"])) {
        const owner=activeDevice(data.owner), entry=lookup(owner,data.handle,data.handle?.kind);
        owner.resources.delete(data.handle.slot);
        owner.free.push({slot:data.handle.slot,generation:entry.generation+1});
        send({ok:true});
      } else {
        throw Error("Unsupported shader fixture request"); // page never submits WGSL
      }
    } catch(error) {
      send({error:String(error?.message ?? error).slice(0,512)});
    } finally {
      busy=false;
    }
  }

  worker.addEventListener("message",event=>{
    if (event.data?.stageFixture!==true) return;
    event.stopImmediatePropagation();
    if (control || !exact(event.data,["stageFixture","port"]) || !(event.data.port instanceof MessagePort))
      return;
    control=event.data.port;
    control.onmessage=readControl;
  });

  return (gpu,token)=>{
    const owner={gpu,token,resources:new Map(),free:[],lastSlot:0,lost:false};
    current=owner;
    gpu.lost.then(()=>{
      owner.lost=true;
      owner.resources.clear();
      owner.free.length=0;
    });
  };
}
