// SPDX-License-Identifier: MIT
// Exercise a translated fragment module with a full-screen triangle and
// compare raw words. Include the instruction name in compilation failures.
export async function checkWords(device, vertex, fragment, name, expected) {
  const targets=expected.map(()=>({format:"rgba32uint"}));
  const size=[1,1];
  const images=targets.map(({format})=>device.createTexture({
    size, format, usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC,
  }));
  const readback=device.createBuffer({
    size:256*targets.length,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ,
  });
  try {
    const module=device.createShaderModule({code:fragment,label:name});
    const errors=(await module.getCompilationInfo()).messages.filter(m=>m.type==="error");
    if (errors.length) throw Error(name+" shader: "+errors.map(m=>m.message).join(", "));
    const pipeline=await device.createRenderPipelineAsync({
      layout:"auto",vertex:{module:vertex,entryPoint:"main"},
      fragment:{module,entryPoint:"main",targets},
    });
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({
      colorAttachments:images.map(image=>({
        view:image.createView(),loadOp:"clear",storeOp:"store",clearValue:[0,0,0,0],
      })),
    });
    pass.setPipeline(pipeline);
    pass.draw(3);
    pass.end();
    images.forEach((texture,i)=>encoder.copyTextureToBuffer({texture},{buffer:readback,offset:256*i},size));
    device.queue.submit([encoder.finish()]);
    await readback.mapAsync(GPUMapMode.READ);
    const data=readback.getMappedRange();
    const result=images.map((_,i)=>Array.from(new Uint32Array(data,256*i,4)));
    if (JSON.stringify(result)!==JSON.stringify(expected))
      throw Error(name+" expected "+JSON.stringify(expected)+", read "+JSON.stringify(result));
  } finally {
    for (const image of images) image.destroy();
    readback.destroy();
  }
}

export async function checkSamples(device,vertex,code,frontFace,expected) {
  const size=[1,1], format="rgba8unorm", usage=GPUTextureUsage.RENDER_ATTACHMENT;
  const color=device.createTexture({size,format,usage,sampleCount:4});
  const depth=device.createTexture({size,format:"depth24plus",usage,sampleCount:4});
  const resolved=device.createTexture({size,format,usage:usage|GPUTextureUsage.COPY_SRC});
  const read=device.createBuffer({size:4,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
  try {
    const pipeline=await device.createRenderPipelineAsync({
      layout:"auto",vertex:{module:vertex,entryPoint:"main"},
      fragment:{module:device.createShaderModule({code}),entryPoint:"main",targets:[{format}]},
      primitive:{frontFace},multisample:{count:4},
      depthStencil:{format:"depth24plus",depthWriteEnabled:true,depthCompare:"less"},
    });
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({
      colorAttachments:[{view:color.createView(),resolveTarget:resolved.createView(),
        clearValue:[0,0,0,0],loadOp:"clear",storeOp:"discard"}],
      depthStencilAttachment:{view:depth.createView(),depthLoadOp:"clear",depthClearValue:0.5,depthStoreOp:"discard"},
    });
    pass.setPipeline(pipeline);
    pass.draw(3);
    pass.end();
    encoder.copyTextureToBuffer({texture:resolved},{buffer:read},size);
    device.queue.submit([encoder.finish()]);
    await read.mapAsync(GPUMapMode.READ);
    const bytes=new Uint8Array(read.getMappedRange());
    if (bytes.some((v,i)=>Math.abs(v-expected[i])>1))
      throw Error("Sample output expected "+expected+" but received "+bytes);
  } finally {
    for (const resource of [color,depth,resolved,read]) resource.destroy();
  }
}
