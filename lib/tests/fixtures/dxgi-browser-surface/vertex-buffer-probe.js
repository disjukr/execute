// Fixture-only known shader: consumes the *existing* device-owned GPUBuffer.
// Never sees guest staging bytes, cannot upload, and can't read GPU memory.
const moduleCode = `
  @vertex fn vs(@location(0) position: vec4f) -> @builtin(position) vec4f {
    return position;
  }
  @fragment fn fs() -> @location(0) vec4f {
    return vec4f(1, 0, 0, 1);
  }
`;
const pipelines = new WeakMap();
export async function probeImmutableVertexBuffer({device,gpuBuffer,snapshotTexture2D}) {
  let pipeline=pipelines.get(device);
  if (!pipeline) {
    const module=device.createShaderModule({code:moduleCode});
    pipeline=device.createRenderPipeline({
      layout:"auto",
      vertex:{module,entryPoint:"vs",buffers:[{arrayStride:16,
        attributes:[{shaderLocation:0,offset:0,format:"float32x4"}]}]},
      fragment:{module,entryPoint:"fs",targets:[{format:"rgba8unorm"}]},
      primitive:{topology:"triangle-list"},
    });
    pipelines.set(device,pipeline);
  }
  const width=8, height=8, format="rgba8unorm";
  const gpuTexture=device.createTexture({
    size:[width,height],format,usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC,
  });
  try {
    const command=device.createCommandEncoder();
    const pass=command.beginRenderPass({colorAttachments:[{view:gpuTexture.createView(),
      loadOp:"clear",storeOp:"store",clearValue:[0,0,1,1]}]});
    pass.setPipeline(pipeline);
    pass.setVertexBuffer(0,gpuBuffer);
    pass.draw(3);
    pass.end();
    device.queue.submit([command.finish()]);
    return await snapshotTexture2D({width,height,format,gpuTexture});
  } finally {
    gpuTexture.destroy();
  }
}
