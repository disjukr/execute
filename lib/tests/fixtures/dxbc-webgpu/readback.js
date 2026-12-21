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
