// SPDX-License-Identifier: MIT
// WebGPU has no address space shared by buffers. Gather the buffers whose
// addresses were requested into a device-local storage binding for this
// command, then scatter writes in command order. Ordinary shaders never
// allocate this buffer and no GPU data needs to cross back to JS.
function gatherAddresses(ex) {
  const refs=[];
  for (const [id,b] of ex.c.objs) if (b.t==="buffer" && b.addressed)
    refs.push({id,buf:b.buf,bytes:b.size,size:Math.ceil(b.size/4)*4});
  refs.sort((a,b)=>a.id-b.id);
  const table=new Uint32Array(2+3*refs.length);
  table[1]=refs.length;
  let size=table.byteLength;
  for (const [i,ref] of refs.entries()) {
    ref.offset=size;
    table.set([ref.id,size/4,ref.bytes],2+3*i);
    size+=ref.size;
  }
  if (size>ex.dev.limits.maxStorageBufferBindingSize)
    throw Error("Vulkan address space exceeds the WebGPU storage binding size");
  const {COPY_SRC,COPY_DST,STORAGE}=GPUBufferUsage;
  const buffer=ex.dev.createBuffer({size,usage:COPY_SRC|COPY_DST|STORAGE,label:"Vulkan device address space"});
  ex.scratch.push(buffer);
  ex.dev.queue.writeBuffer(buffer,0,table);
  for (const r of refs) ex.enc.copyBufferToBuffer(r.buf,0,buffer,r.offset,r.size);
  ex.internal.addresses={buffer};
  return ()=>{
    for (const r of refs) ex.enc.copyBufferToBuffer(buffer,r.offset,r.buf,0,r.size);
  };
}

export function executeCommand(ex,k) {
  const draw=k.c.startsWith("vkCmdDraw"),dispatch=k.c.startsWith("vkCmdDispatch");
  if (!draw && !dispatch) return ex.run(k);
  const p=draw?ex.gfx.pipeline:ex.comp.pipeline;
  if (!p?.stages.some(st=>st.res.internal)) return ex.run(k);
  if (draw && ex.passKind!=="render") throw Error("Draw outside render pass");
  if (dispatch && ex.passKind==="render") throw Error("Dispatch inside render pass");
  if (ex.activeQuery!==undefined) throw Error("Cannot split a Vulkan occlusion query");
  const bindings=p.stages.flatMap(st=>st.res.internal??[]);
  ex.endPass();
  ex.internal={};
  const scatter=gatherAddresses(ex);
  if (draw) ex.beginSubpass(true);
  ex.run(k);
  if (bindings.some(b=>b.internal==="addresses" && b.kind==="storage")) {
    ex.endPass();
    scatter();
    if (draw) ex.beginSubpass(true);
  }
  ex.internal=undefined;
}
