// Private dedicated renderer Worker entry. Not part of default Execute startup.
import {attachGraphicsWorkerEndpoint} from "./renderer-endpoint.js";
import {createWebGL2Renderer} from "./webgl2-textures.js";
import {createWebGpuBackend} from "./webgpu.js";

attachGraphicsWorkerEndpoint(self, {
  createBackend({backend,canvas,canvasFormat,signal}) {
    signal.throwIfAborted();
    if (backend==="webgl2") return createWebGL2Renderer(canvas);
    return createWebGpuBackend({canvas,canvasFormat});
  },
});
