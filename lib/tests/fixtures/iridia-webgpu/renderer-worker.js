import {createWebGpuBackend} from "/graphics/webgpu.js";
import {approveTranslation, approvedPlan, digest, exact, reject, size, validId} from "./worker-contract.js";

const pipelines = new Map();
const counts = {copies: 0, transfers: 0, readbacks: 0};
let backend, device, compiler, active = false, lastId = 0, disposed = false;

// Use the real existing snapshot path but create fixture render attachments
// on that exact device. Only the test captures its GPUDevice.
const fixtureGpu = {
  async requestAdapter() {
    const adapter = await navigator.gpu?.requestAdapter();
    return adapter && {
      info: adapter.info,
      async requestDevice() {
        device = await adapter.requestDevice();
        return device;
      },
    };
  },
};

function observeNoReadback() {
  const copy = GPUCommandEncoder.prototype.copyTextureToTexture;
  const transfer = OffscreenCanvas.prototype.transferToImageBitmap;
  const createBuffer = GPUDevice.prototype.createBuffer;
  GPUCommandEncoder.prototype.copyTextureToTexture = function (...args) {
    counts.copies++;
    return copy.apply(this, args);
  };
  OffscreenCanvas.prototype.transferToImageBitmap = function () {
    counts.transfers++;
    return transfer.call(this);
  };
  GPUDevice.prototype.createBuffer = function (desc) {
    if (desc.usage & GPUBufferUsage.MAP_READ) {
      counts.readbacks++;
      throw Error("CPU readback is forbidden in the renderer");
    }
    return createBuffer.call(this, desc);
  };
  OffscreenCanvasRenderingContext2D.prototype.getImageData = function () {
    counts.readbacks++;
    throw Error("CPU readback is forbidden in the renderer");
  };
}

async function scopedGpu(action) {
  device.pushErrorScope("validation");
  try {
    return await action();
  } finally {
    const error = await device.popErrorScope();
    if (error) throw Error("WebGPU validation: " + error.message);
  }
}

async function install(data) {
  const id = data?.id;
  if (active) return reject(compiler, id, "Renderer queue is full");
  active = true;
  try {
    if (disposed || !validId(id) || !exact(data, ["id", "compiler", "plan", "translation"]) ||
        data.compiler !== digest) throw Error("Untrusted shader translation");
    const {plan: name, translation: pair} = data;
    const plan = approveTranslation(name, pair);
    if (pipelines.has(name) || pipelines.size >= 2) throw Error("Fixture pipeline slot already allocated");
    const limits = device.limits;
    if (size > limits.maxTextureDimension2D || plan.targets > limits.maxColorAttachments ||
        plan.targets * 4 > limits.maxColorAttachmentBytesPerSample ||
        (plan.depth && (limits.maxBindingsPerBindGroup <= plan.vertex ||
          limits.maxVertexBuffers < 1 || limits.maxVertexBufferArrayStride < 16 ||
          limits.maxVertexAttributes < 1 || limits.maxBindGroups < 1 ||
          limits.maxUniformBufferBindingSize < 16 ||
          limits.maxUniformBuffersPerShaderStage < 1 || limits.maxBufferSize < 48))) {
      throw Error("WebGPU limits do not satisfy fixture plan");
    }

    const pipeline = await scopedGpu(async () => {
      const vertex = device.createShaderModule({code: pair.vertex});
      const fragment = device.createShaderModule({code: pair.fragment});
      for (const shader of [vertex, fragment]) {
        const errors = (await shader.getCompilationInfo()).messages.filter(m => m.type === "error");
        if (errors.length) throw Error("Translated WGSL rejected: " + errors[0].message);
      }
      // Do not auto-infer resource types or stage visibility from the WGSL.
      const groups = plan.depth ? [device.createBindGroupLayout({
        entries: [
          {binding: plan.vertex, visibility: GPUShaderStage.VERTEX,
            buffer: {type: "uniform", minBindingSize: 16}},
          {binding: plan.fragment, visibility: GPUShaderStage.FRAGMENT,
            buffer: {type: "uniform", minBindingSize: 16}},
        ],
      })] : [];
      return device.createRenderPipelineAsync({
        layout: device.createPipelineLayout({bindGroupLayouts: groups}),
        vertex: {module: vertex, entryPoint: "main", buffers: plan.depth ? [{
          arrayStride: 16, attributes: [{shaderLocation: 0, offset: 0, format: "float32x4"}],
        }] : []},
        fragment: {module: fragment, entryPoint: "main",
          targets: Array.from({length: plan.targets}, () => ({format: "rgba8unorm"}))},
        primitive: {topology: "triangle-list"},
        ...(plan.depth ? {depthStencil: {format: "depth24plus",
          depthWriteEnabled: true, depthCompare: "less"}} : {}),
      });
    });

    pipelines.set(name, {plan, pipeline});
    compiler.postMessage({id, ready: name});
  } catch (error) {
    reject(compiler, id, error);
  } finally {
    active = false;
  }
}

async function draw({plan: name, z}) {
  const installed = approvedPlan(name) && pipelines.get(name);
  if (!installed) throw Error("Pipeline not installed");
  const {plan, pipeline} = installed;
  if (plan.depth ? (!Number.isFinite(z) || z < 0 || z > 1) : z !== null) {
    throw Error("Invalid fixture draw parameters");
  }
  const bitmaps = [], resources = [];
  const own = (resource) => (resources.push(resource), resource);
  const extent = [size, size, 1];
  try {
    await scopedGpu(async () => {
      const render = Array.from({length: plan.targets}, () => own(device.createTexture({
        size: extent, format: "rgba8unorm",
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC,
      })));

      let depth, geometry, bindings;
      if (plan.depth) {
        depth = own(device.createTexture({
          size: extent, format: "depth24plus", usage: GPUTextureUsage.RENDER_ATTACHMENT,
        }));
        const buffer = (usage, array) => {
          const result = own(device.createBuffer({size: array.byteLength, usage: usage | GPUBufferUsage.COPY_DST}));
          device.queue.writeBuffer(result, 0, array);
          return result;
        };
        geometry = buffer(GPUBufferUsage.VERTEX, new Float32Array([-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1]));
        const vs = buffer(GPUBufferUsage.UNIFORM, new Float32Array([z, 0, 0, 0]));
        const ps = buffer(GPUBufferUsage.UNIFORM, new Float32Array([1, 0, 0, 1]));
        bindings = device.createBindGroup({
          layout: pipeline.getBindGroupLayout(0),
          entries: [
            {binding: plan.vertex, resource: {buffer: vs}},
            {binding: plan.fragment, resource: {buffer: ps}},
          ],
        });
      }

      const encoder = device.createCommandEncoder();
      const pass = encoder.beginRenderPass({
        colorAttachments: render.map(texture => ({view: texture.createView(),
          loadOp: "clear", storeOp: "store", clearValue: {r: 17 / 255, g: 34 / 255, b: 68 / 255, a: 1}})),
        ...(depth ? {depthStencilAttachment: {view: depth.createView(), depthLoadOp: "clear",
          depthStoreOp: "store", depthClearValue: 0.5}} : {}),
      });
      pass.setPipeline(pipeline);
      if (geometry) {
        pass.setVertexBuffer(0, geometry);
        pass.setBindGroup(0, bindings);
      }
      pass.draw(3);
      pass.end();
      device.queue.submit([encoder.finish()]);
      for (const gpuTexture of render) {
        bitmaps.push(await backend.snapshotTexture2D({width: size, height: size, format: "rgba8unorm", gpuTexture}));
      }
    });
    return bitmaps;
  } catch (error) {
    for (const bitmap of bitmaps) bitmap.close();
    throw error;
  } finally {
    for (const resource of resources) resource.destroy();
  }
}

self.onmessage = async ({data}) => {
  const id = data?.id;
  if (!validId(id) || id <= lastId) return reject(self, id, "Invalid renderer request ID");
  lastId = id;
  if (active) return reject(self, id, "Renderer queue is full");
  active = true;
  try {
    if (disposed) throw Error("Renderer disposed");
    if (data.op === "initialize" && exact(data, ["id", "op", "port"])) {
      if (backend || !(data.port instanceof MessagePort)) throw Error("Invalid renderer initialization");
      backend = await createWebGpuBackend({gpu: fixtureGpu});
      observeNoReadback();
      compiler = data.port;
      compiler.onmessage = ({data}) => void install(data);
      self.postMessage({id, adapter: backend.adapterInfo});
    } else if (data.op === "draw" && exact(data, ["id", "op", "plan", "z"])) {
      const bitmaps = await draw(data);
      try {
        self.postMessage({id, bitmaps, counts}, bitmaps);
      } catch (error) {
        for (const bitmap of bitmaps) bitmap.close();
        throw error;
      }
    } else if (data.op === "dispose" && exact(data, ["id", "op"])) {
      disposed = true;
      compiler?.close();
      pipelines.clear();
      backend?.dispose();
      self.postMessage({id, disposed: true});
    } else {
      throw Error("Unsupported renderer request");
    }
  } catch (error) {
    reject(self, id, error);
  } finally {
    active = false;
  }
};
