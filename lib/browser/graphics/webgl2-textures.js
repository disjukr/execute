// Internal renderer for legacy graphics. The canvas/context are exclusive to
// this backend. A future guest frontend uses the validated shared contract
// rather than handing WebGL objects or guest pointers through the wire.
import { GraphicsError } from "./contract.js";

const format = "rgba8unorm";
const invalid = (message) => new GraphicsError("invalid-input", message);

function checkRegion(texture, region) {
  if (!region) throw invalid("missing WebGL texture region");
  const { x, y, width, height } = region;
  if (![x, y, width, height].every(Number.isSafeInteger) ||
      x < 0 || y < 0 || width < 1 || height < 1 ||
      width > texture.width - x || height > texture.height - y) {
    throw invalid("WebGL texture region is out of bounds");
  }
}

export function createWebGL2Renderer(canvas) {
  if (!canvas || typeof canvas.getContext !== "function") {
    throw invalid("WebGL presentation canvas is required");
  }
  const gl = canvas.getContext("webgl2", {
    alpha: true,
    antialias: false,
    depth: false,
    stencil: false,
    premultipliedAlpha: false,
    preserveDrawingBuffer: false,
  });
  if (!gl) throw new GraphicsError("unsupported", "WebGL2 is unavailable");

  const readFramebuffer = gl.createFramebuffer(), drawFramebuffer = gl.createFramebuffer();
  if (!readFramebuffer || !drawFramebuffer) {
    if (readFramebuffer) gl.deleteFramebuffer(readFramebuffer);
    if (drawFramebuffer) gl.deleteFramebuffer(drawFramebuffer);
    throw new GraphicsError(gl.isContextLost() ? "device-lost" : "backend-failure",
      "cannot allocate WebGL transfer framebuffers");
  }
  const maxTextureDimension2D = gl.getParameter(gl.MAX_TEXTURE_SIZE);
  const textures = new Map();
  const waits = new Set();
  let ended, disposed = false;
  let resolveLost;
  const lost = new Promise((resolve) => { resolveLost = resolve; });

  function end(reason) {
    if (ended) return;
    ended = new GraphicsError("device-lost", reason);
    for (const wait of [...waits]) wait.finish(ended);
    resolveLost(ended);
  }
  function contextLost(event) {
    // Don't restore stale textures under their former opaque identities.
    end(event.statusMessage || "WebGL context lost");
    textures.clear();
  }
  canvas.addEventListener("webglcontextlost", contextLost);
  function alive() {
    if (!ended && gl.isContextLost()) end("WebGL context lost");
    if (ended) throw ended;
  }
  function texture(handle) {
    const entry = textures.get(handle);
    if (!entry) throw new GraphicsError("invalid-resource", "unknown or destroyed WebGL texture");
    return entry;
  }
  function framebuffer(target, object, entry) {
    gl.bindFramebuffer(target, object);
    gl.framebufferTexture2D(target, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, entry?.image ?? null, 0);
  }
  function checkError(operation) {
    const error = gl.getError();
    if (error !== gl.NO_ERROR) {
      alive();
      throw new GraphicsError("backend-failure", operation + " failed (GL error 0x" + error.toString(16) + ")");
    }
  }

  function createTexture2D(desc) {
    alive();
    const { width, height } = desc ?? {};
    if (desc?.format !== format) {
      throw new GraphicsError("unsupported", "legacy WebGL textures currently require rgba8unorm");
    }
    if (![width, height].every(Number.isSafeInteger) ||
        width < 1 || height < 1 || width > maxTextureDimension2D || height > maxTextureDimension2D) {
      throw invalid("invalid WebGL texture dimensions");
    }
    const image = gl.createTexture();
    if (!image) {
      alive();
      throw new GraphicsError("backend-failure", "cannot create WebGL texture");
    }
    const entry = { image, width, height };
    try {
      gl.bindTexture(gl.TEXTURE_2D, image);
      gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, width, height);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      checkError("WebGL texture allocation");
      framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, entry);
      if (gl.checkFramebufferStatus(gl.READ_FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) {
        alive();
        throw new GraphicsError("backend-failure", "RGBA8 texture is not framebuffer-complete");
      }
      // Only the renderer's opaque objects are valid, including after GL's
      // numerical texture names are reused or structured clones are passed.
      const handle = Object.freeze({});
      textures.set(handle, entry);
      return handle;
    } catch (error) {
      gl.deleteTexture(image);
      throw error;
    } finally {
      gl.bindTexture(gl.TEXTURE_2D, null);
      framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, null);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
    }
  }

  function uploadTexture2D(handle, region, upload) {
    alive();
    const target = texture(handle);
    checkRegion(target, region);
    const { x, y, width, height } = region;
    const { data, bytesPerRow } = upload ?? {};
    const rowBytes = width * 4;
    const needed = (height - 1) * bytesPerRow + rowBytes;
    if (!(data instanceof Uint8Array) || !Number.isSafeInteger(bytesPerRow) ||
        bytesPerRow < rowBytes || !Number.isSafeInteger(needed) || needed > data.byteLength) {
      throw invalid("invalid WebGL texture staging pitch or span");
    }
    let bytes = data;
    let unpackPixels = 0;
    if (height > 1 && bytesPerRow !== rowBytes) {
      if (bytesPerRow % 4 === 0 && bytesPerRow / 4 <= 0x7fffffff) {
        unpackPixels = bytesPerRow / 4;
      } else {
        // UNPACK_ROW_LENGTH counts whole texels; arbitrary guest row pitch
        // must be repacked. Ignore padding beyond the requested pixel spans.
        bytes = new Uint8Array(rowBytes * height);
        for (let row = 0; row < height; row++) {
          const offset = row * bytesPerRow;
          bytes.set(data.subarray(offset, offset + rowBytes), row * rowBytes);
        }
      }
    }
    gl.bindTexture(gl.TEXTURE_2D, target.image);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    gl.pixelStorei(gl.UNPACK_ROW_LENGTH, unpackPixels);
    try {
      gl.texSubImage2D(gl.TEXTURE_2D, 0, x, y, width, height, gl.RGBA, gl.UNSIGNED_BYTE, bytes);
    } finally {
      gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
      gl.bindTexture(gl.TEXTURE_2D, null);
    }
  }

  function copyTexture2D(from, to, sourceRegion, destinationOrigin) {
    alive();
    const src = texture(from), dst = texture(to);
    checkRegion(src, sourceRegion);
    const { x, y, width, height } = sourceRegion;
    const { x: dx, y: dy } = destinationOrigin ?? {};
    checkRegion(dst, { x: dx, y: dy, width, height });
    if (src === dst) {
      throw new GraphicsError("unsupported", "self-copy requires an explicit staging texture");
    }
    framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, src);
    framebuffer(gl.DRAW_FRAMEBUFFER, drawFramebuffer, dst);
    try {
      gl.blitFramebuffer(x, y, x + width, y + height, dx, dy, dx + width, dy + height,
        gl.COLOR_BUFFER_BIT, gl.NEAREST);
    } finally {
      framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, null);
      framebuffer(gl.DRAW_FRAMEBUFFER, drawFramebuffer, null);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }
  }

  function presentTexture2D(handle) {
    alive();
    const entry = texture(handle);
    const width = gl.drawingBufferWidth, height = gl.drawingBufferHeight;
    if (width < 1 || height < 1) throw invalid("invalid WebGL presentation surface");
    framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, entry);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, null);
    try {
      // Texture Y zero is the first guest row. Present to bottom-origin
      // framebuffer with flipped destination Y; no JS pixel readback.
      gl.blitFramebuffer(0, 0, entry.width, entry.height, 0, height, width, 0,
        gl.COLOR_BUFFER_BIT, gl.NEAREST);
    } finally {
      framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, null);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
    }
  }

  function readTexture2D(handle, region) {
    alive();
    const entry = texture(handle);
    checkRegion(entry, region);
    const { x, y, width, height } = region;
    const bytes = new Uint8Array(width * height * 4);
    framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, entry);
    gl.pixelStorei(gl.PACK_ALIGNMENT, 1);
    try {
      gl.readPixels(x, y, width, height, gl.RGBA, gl.UNSIGNED_BYTE, bytes);
      checkError("WebGL texture read");
      return bytes;
    } finally {
      framebuffer(gl.READ_FRAMEBUFFER, readFramebuffer, null);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
    }
  }

  function destroyTexture(handle) {
    alive();
    const entry = texture(handle);
    textures.delete(handle);
    gl.deleteTexture(entry.image);
  }

  function waitForIdle() {
    alive();
    const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!sync) {
      alive();
      throw new GraphicsError("backend-failure", "cannot allocate WebGL fence");
    }
    gl.flush();
    return new Promise((resolve, reject) => {
      const wait = {
        timer: undefined,
        finish(error) {
          waits.delete(wait);
          clearTimeout(wait.timer);
          gl.deleteSync(sync);
          if (error) reject(error);
          else resolve();
        },
      };
      function poll() {
        try {
          alive();
          const status = gl.clientWaitSync(sync, 0, 0);
          if (status === gl.WAIT_FAILED) {
            alive();
            wait.finish(new GraphicsError("backend-failure", "WebGL fence wait failed"));
          } else if (status === gl.TIMEOUT_EXPIRED) {
            wait.timer = setTimeout(poll, 4);
          } else {
            checkError("completed WebGL commands");
            wait.finish();
          }
        } catch (error) {
          if (waits.has(wait)) wait.finish(error);
        }
      }
      waits.add(wait);
      wait.timer = setTimeout(poll, 0);
    });
  }

  function dispose() {
    if (disposed) return;
    disposed = true;
    canvas.removeEventListener("webglcontextlost", contextLost);
    end("WebGL renderer disposed");
    for (const entry of textures.values()) gl.deleteTexture(entry.image);
    textures.clear();
    gl.deleteFramebuffer(readFramebuffer);
    gl.deleteFramebuffer(drawFramebuffer);
  }
  return Object.freeze({
    backend: "webgl2",
    maxTextureDimension2D,
    textureFormats: Object.freeze([format]),
    presentTextureFormat: format,
    lost,
    createTexture2D, uploadTexture2D, copyTexture2D, presentTexture2D,
    readTexture2D, destroyTexture, waitForIdle, dispose,
  });
}
