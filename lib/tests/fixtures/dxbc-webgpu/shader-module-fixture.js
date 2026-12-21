// Attached only to the explicit test renderer. The same GPUDevice which owns
// normal graphics endpoint resources creates and validates these modules.
import {exact, ownerToken, validId} from "./worker-contract.js";
import {checkTranslation, sm4Layout} from "/graphics/stage-contract.js";

// The native test draw supplies one interleaved float4 POSITION at offset
// zero. Keep this test restriction outside the browser device.
function layoutFor(desc,inputs) {
  if (!exact(desc,["semantic","index","format","slot","offset","classification","stepRate"]) ||
      desc.semantic?.toUpperCase()!=="POSITION" || desc.index!==0 || desc.format!==2 ||
      desc.slot!==0 || desc.offset!==0 || desc.classification!==0 || desc.stepRate!==0)
    throw Error("Vertex input layout does not match the triangle fixture");
  return sm4Layout(desc,inputs);
}

export function installShaderModuleFixture(worker) {
  let current, control, compiler, busy=false;
  const activeDevice=(token)=>{
    if (!current || current.token!==token)
      throw Object.assign(Error("Foreign shader device"),{code:"device-lost"});
    if (current.lost) throw Object.assign(Error("Owning shader device was lost"),{code:"device-lost"});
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
    if (owner.resources.size>=8) throw Object.assign(Error("Shader fixture resource budget exhausted"),{code:"busy"});
    const {slot,generation}=owner.free.pop() ?? {slot:++owner.lastSlot,generation:1};
    owner.resources.set(slot,{generation,kind,...resource});
    return Object.freeze({owner:owner.token,slot,generation,kind});
  }

  async function compiled({data}) {
    if (busy) return compiler.postMessage({id:data?.id,error:"Renderer shader queue is full",code:"busy"});
    busy=true;
    try {
      const keys=["id","owner","digest","stage","result"];
      const sdk=data?.sdk;
      if (!exact(data,sdk ? [...keys,"sdk"] : keys) ||
          !validId(data.id) ||
          typeof data.digest!=="string" || !/^[0-9a-f]{64}$/.test(data.digest) ||
          !ownerToken(data.owner)) throw Error("Untrusted shader compiler message");
      const owner=activeDevice(data.owner);
      checkTranslation(data.stage,data.result);
      const kind=sdk?.kind ?? data.stage;
      const persistent=sdk?.persistent ?? true;
      if (sdk && (!exact(sdk,["kind","persistent","desc"]) || typeof persistent!=="boolean" ||
          (kind==="layout" ? data.stage!=="vertex" : kind!==data.stage || sdk.desc!==null)))
        throw Error("Invalid trusted SDK shader metadata");
      if (persistent && owner.resources.size>=8) throw Object.assign(Error("Shader fixture resource budget exhausted"),{code:"busy"});
      const {inputs,outputs,uniformBytes,samplesTexture}=data.result;
      if (uniformBytes || samplesTexture || outputs.length!==1 ||
          (data.stage==="pixel" ? inputs.length || outputs[0].semantic!=="SV_TARGET" :
            inputs.length!==1 || inputs[0].semantic!=="POSITION" || outputs[0].system!==1))
        throw Error("Shader outside the triangle fixture");
      let record;
      if (kind==="layout") {
        record={buffer:layoutFor(sdk.desc,inputs),signature:JSON.stringify(inputs)};
      } else {
        const module=owner.gpu.createShaderModule({code:data.result.wgsl});
        const errors=(await module.getCompilationInfo()).messages.filter(message=>message.type==="error");
        if (errors.length) throw Error("WebGPU shader module rejected");
        record={module,inputs,digest:data.digest};
      }
      activeDevice(owner.token);
      if (persistent) compiler.postMessage({id:data.id,handle:create(owner,kind,record)});
      else compiler.postMessage({id:data.id,validated:true});
    } catch(error) {
      compiler.postMessage({id:validId(data?.id) ? data.id : null,
        error:String(error?.message ?? error).slice(0,512),code:error.code ?? "invalid-input"});
    } finally {
      busy=false;
    }
  }

  async function preparePipeline(token,vertexHandle,pixelHandle,layoutHandle) {
    const owner=activeDevice(token);
    const vertex=lookup(owner,vertexHandle,"vertex"), pixel=lookup(owner,pixelHandle,"pixel");
    const layout=lookup(owner,layoutHandle,"layout");
    if (layout.signature!==JSON.stringify(vertex.inputs)) throw Error("Mismatched shader signature");
    const pipeline=await owner.gpu.createRenderPipelineAsync({
      layout:owner.gpu.createPipelineLayout({bindGroupLayouts:[]}),
      vertex:{module:vertex.module,entryPoint:"main",buffers:[layout.buffer]},
      fragment:{module:pixel.module,entryPoint:"main",targets:[{format:"bgra8unorm"}]},
      primitive:{topology:"triangle-list"},
    });
    activeDevice(token);
    if (lookup(owner,vertexHandle,"vertex")!==vertex || lookup(owner,pixelHandle,"pixel")!==pixel ||
        lookup(owner,layoutHandle,"layout")!==layout) throw Error("Shader tuple retired while compiling");
    return {pipeline,vertex,pixel};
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
        const buffer=layoutFor(data.desc,vertex.inputs);
        send({handle:create(owner,"layout",{buffer,signature:JSON.stringify(vertex.inputs)})});
      } else if (data.op==="pipeline" &&
          exact(data,["id","op","owner","vertex","layout","pixel"])) {
        const {vertex,pixel}=await preparePipeline(data.owner,data.vertex,data.pixel,data.layout);
        send({validated:true,owner:data.owner,vertexDigest:vertex.digest,pixelDigest:pixel.digest});
      } else if (data.op==="counts" && exact(data,["id","op","owner"])) {
        const owner=activeDevice(data.owner);
        send({count:owner.resources.size});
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
      send({error:String(error?.message ?? error).slice(0,512),
        ...(error.code ? {code:error.code} : {})});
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

  const setup=(gpu,token)=>{
    const owner={gpu,token,resources:new Map(),free:[],lastSlot:0,lost:false};
    current=owner;
    gpu.lost.then(()=>{
      owner.lost=true;
      owner.resources.clear();
      owner.free.length=0;
    });
  };
  setup.prepareTriangle=async (...args)=>(await preparePipeline(...args)).pipeline;
  return setup;
}
