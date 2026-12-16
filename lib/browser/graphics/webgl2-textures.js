// Internal renderer for legacy graphics. The canvas/context are exclusive to
// this backend. A future guest frontend uses the validated shared contract
// rather than handing WebGL objects or guest pointers through the wire.
import { GraphicsError, legacy9ScissorState, legacy9ViewportState, validateLegacy9ColorWrite, legacy9VertexSpan, legacy9IndexSpan, legacy9StripSpan, validateLegacy9Vertex, validateLegacy9Vertices } from "./contract.js";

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

export function legacyContext(canvas) {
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
  return gl;
}

export function createWebGL2Renderer(canvas,{createFixedPipeline,batchFixedDraws=false,d3d9Fixture=false,d3d9Index32Fixture=false,d3d9IndexStripFixture=false,d3d9ScissorFixture=false,d3d9ViewportFixture=false,d3d9ColorWriteFixture=false,d3d9WindowedX8Probe=false}={}) {
  const gl=legacyContext(canvas);
  const readFramebuffer = gl.createFramebuffer(), drawFramebuffer = gl.createFramebuffer();
  if (!readFramebuffer || !drawFramebuffer) {
    if (readFramebuffer) gl.deleteFramebuffer(readFramebuffer);
    if (drawFramebuffer) gl.deleteFramebuffer(drawFramebuffer);
    throw new GraphicsError(gl.isContextLost() ? "device-lost" : "backend-failure",
      "cannot allocate WebGL transfer framebuffers");
  }
  const maxTextureDimension2D = gl.getParameter(gl.MAX_TEXTURE_SIZE);
  const maxElementIndex=d3d9Fixture && d3d9Index32Fixture ? gl.getParameter(gl.MAX_ELEMENT_INDEX) : 0;
  const supportsLegacyIndex32=Number.isSafeInteger(maxElementIndex) && maxElementIndex>=2;
  const textures = new Map(), vertexBuffers = new Map(), indexBuffers = new Map();
  const waits = new Set();
  let ended, disposed = false, legacyPipeline;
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
    textures.clear(); vertexBuffers.clear(); indexBuffers.clear();
  }
  canvas.addEventListener("webglcontextlost", contextLost);
  function checkContext() {
    if (!ended && gl.isContextLost()) end("WebGL context lost");
    if (ended) throw ended;
  }

  // Querying WebGL errors after every small draw makes Chrome wait for
  // the GPU process hundreds of times per frame. Keep the D3D validation
  // and context check synchronous. Check the first draw immediately and
  // drain later draws in bounded groups, before any other GL operation.
  let pendingDraws=0,pass;
  function endFixedPass() {
    if (!pass) return;
    pass.fixed.endDraws();
    if (pass.depth) detachLegacyDepth();
    pass=undefined;
    gl.colorMask(true,true,true,true);
    gl.disable(gl.BLEND);
    gl.disable(gl.SCISSOR_TEST);
    framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,null);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,null);
  }
  function checkDraws() {
    if (!pendingDraws) return;
    pendingDraws=0;
    checkError("D3D9 fixed-function draw");
  }
  function flushDraws() {
    endFixedPass();
    checkDraws();
  }
  function finishDraw() {
    ++pendingDraws;
  }
  function alive() {
    checkContext();
    flushDraws();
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
      checkContext();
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
    const entry = { image, width, height, alpha:!!desc.legacy9Alpha };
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

  async function snapshotLegacy9Texture(handle) {
    alive();
    const {width,height}=texture(handle);
    if (canvas.width!==width) canvas.width=width;
    if (canvas.height!==height) canvas.height=height;
    presentTexture2D(handle);
    const bitmap=canvas.transferToImageBitmap();
    try {
      await waitForIdle();
      alive();
      return bitmap;
    } catch (error) {
      bitmap.close();
      throw error;
    }
  }

  function renderTexture(handle) {
    const entry=texture(handle);
    if (!entry.render) return entry;
    entry.render.depthSource=entry.depthSource;
    entry.render.blend=entry.blend;
    entry.render.colorWriteMask=entry.colorWriteMask;
    return entry.render;
  }

  function legacy9Scissor(handle,state) {
    checkContext();
    const entry=renderTexture(handle), spec=legacy9ScissorState(state);
    if (!spec.enabled) { entry.scissor=undefined; return; }
    // Preserve the raw RECT in the guest. Clamp independently before any GL
    // call, allowing empty/reversed/outside RECTs to paint zero pixels.
    const clamp=(value,limit)=>Math.max(0,Math.min(value,limit));
    const left=clamp(spec.left,entry.width), top=clamp(spec.top,entry.height);
    entry.scissor=[left,top,Math.max(0,clamp(spec.right,entry.width)-left),
      Math.max(0,clamp(spec.bottom,entry.height)-top)];
  }

  // Keep the logical render target and device state stable across a flip.
  // Only the color images rotate. A DISCARD hint permits depth invalidation.
  function legacy9Flip(handle,spare,discardDepth) {
    alive();
    const entry=texture(handle), next=texture(spare);
    // Only the swap chain's implicit depth buffer is discarded. An
    // explicit depth surface bound during Present keeps its own contents.
    // Defer the hint to the next attachment so that swapping the images
    // doesn't queue GPU work immediately after the presentation fence.
    if (discardDepth && entry.depth) entry.discardDepth=true;
    [entry.image,next.image]=[next.image,entry.image];
  }

  function legacy9Blend(handle,enabled,source,dest,op) {
    checkContext();
    const entry=texture(handle);
    const factors=[null,gl.ZERO,gl.ONE,gl.SRC_COLOR,gl.ONE_MINUS_SRC_COLOR,gl.SRC_ALPHA,
      gl.ONE_MINUS_SRC_ALPHA,gl.DST_ALPHA,gl.ONE_MINUS_DST_ALPHA,gl.DST_COLOR,gl.ONE_MINUS_DST_COLOR,gl.SRC_ALPHA_SATURATE];
    const equations=[null,gl.FUNC_ADD,gl.FUNC_SUBTRACT,gl.FUNC_REVERSE_SUBTRACT,gl.MIN,gl.MAX];
    entry.blend=enabled ? [factors[source],factors[dest],equations[op]] : undefined;
  }

  function legacy9ColorWrite(handle,mode,mask) {
    checkContext();
    const entry=texture(handle);
    validateLegacy9ColorWrite(mode,mask);
    if (mode===1) return;
    // X8R8G8B8 has no writable alpha; browser backing stays opaque.
    entry.colorWriteMask=mask===15 ? undefined : mask;
  }

  function legacy9Viewport(handle,state) {
    checkContext();
    const entry=renderTexture(handle);
    const {x,y,width,height}=legacy9ViewportState(state,entry.width,entry.height);
    entry.viewport=x || y || width!==entry.width || height!==entry.height ? [x,y,width,height] : undefined;
  }

  function legacy9Clip(entry,clear=false) {
    // gl.clear ignores the GL viewport. D3D9 Clear obeys it and the
    // separately enabled scissor. Draw already clips in viewport NDC.
    const scissor=entry.scissor, viewport=clear ? entry.viewport : undefined;
    if (!scissor || !viewport) return scissor ?? viewport;
    const x=Math.max(scissor[0],viewport[0]),y=Math.max(scissor[1],viewport[1]);
    return [x,y,Math.max(0,Math.min(scissor[0]+scissor[2],viewport[0]+viewport[2])-x),
      Math.max(0,Math.min(scissor[1]+scissor[3],viewport[1]+viewport[3])-y)];
  }

  function applyLegacy9Scissor(clip) {
    if (!clip) return;
    // Legacy textures store the guest top row at GL framebuffer Y=0.
    // Present flips exactly once; applying a second Y flip would mirror it.
    gl.scissor(...clip);
    gl.enable(gl.SCISSOR_TEST);
  }

  // Explicit depth surfaces keep their own storage across color target changes.
  // The implicit buffer belongs to the chain and is retired at Reset.
  function attachLegacyDepth(entry) {
    entry=entry.depthSource??entry;
    if (!entry.depth) {
      const buffer=gl.createRenderbuffer();
      if (!buffer) throw new GraphicsError("backend-failure","Cannot allocate D3D9 depth storage");
      try {
        gl.bindRenderbuffer(gl.RENDERBUFFER,buffer);
        gl.renderbufferStorage(gl.RENDERBUFFER,gl.DEPTH24_STENCIL8,entry.width,entry.height);
        checkError("D3D9 depth storage");
        entry.depth=buffer;
      } catch (error) {
        gl.deleteRenderbuffer(buffer);
        throw error;
      } finally { gl.bindRenderbuffer(gl.RENDERBUFFER,null); }
    }
    gl.framebufferRenderbuffer(gl.DRAW_FRAMEBUFFER,gl.DEPTH_STENCIL_ATTACHMENT,gl.RENDERBUFFER,entry.depth);
    if (entry.discardDepth) {
      gl.invalidateFramebuffer(gl.DRAW_FRAMEBUFFER,[gl.DEPTH_ATTACHMENT,gl.STENCIL_ATTACHMENT]);
      entry.discardDepth=false;
    }
  }

  function detachLegacyDepth() {
    gl.framebufferRenderbuffer(gl.DRAW_FRAMEBUFFER,gl.DEPTH_STENCIL_ATTACHMENT,gl.RENDERBUFFER,null);
  }

  function legacy9Clear(handle,color,clear) {
    alive();
    const entry=renderTexture(handle), clip=legacy9Clip(entry,true);
    framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,entry);
    try {
      applyLegacy9Scissor(clip);
      gl.clearColor(((color>>>16)&255)/255,((color>>>8)&255)/255,(color&255)/255,entry.alpha ? (color>>>24)/255 : 1);
      let mask=!clear || (clear.flags&1) ? gl.COLOR_BUFFER_BIT : 0;
      if (clear) {
        attachLegacyDepth(entry);
        if (clear.flags&2) { gl.clearDepth(clear.depth); mask|=gl.DEPTH_BUFFER_BIT; }
        if (clear.flags&4) { gl.clearStencil(clear.stencil); mask|=gl.STENCIL_BUFFER_BIT; }
      }
      gl.clear(mask);
      checkError("D3D9 target clear");
    } finally {
      if (clear) detachLegacyDepth();
      if (clip) gl.disable(gl.SCISSOR_TEST);
      framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,null);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,null);
    }
  }

  let windowedX8ProbeInFlight=false;

  // An explicitly private, empty OffscreenCanvas renderer can exercise the X8
  // allocation, opaque clear and fenced presentation path without touching an
  // application surface. The caller owns the bitmap and must verify pixels
  // before turning an observation into a profile descriptor.
  async function probeD3D9WindowedX8() {
    alive();
    const {width,height}=canvas;
    if (windowedX8ProbeInFlight || textures.size || vertexBuffers.size || indexBuffers.size)
      throw new GraphicsError("unsupported","D3D9 X8 probe requires an unused renderer");
    if (!Number.isSafeInteger(width) || !Number.isSafeInteger(height) ||
        width<1 || height<1 || width>32 || height>32)
      throw new GraphicsError("unsupported","D3D9 X8 probe requires a tiny private surface");
    windowedX8ProbeInFlight=true;
    let probe,bitmap;
    try {
      probe=createTexture2D({width,height,format});
      legacy9Clear(probe,0x005c39a2);
      bitmap=await snapshotLegacy9Texture(probe);
      alive();
      return {width,height,backBufferFormat:22,storageFormat:format,bitmap};
    } catch (error) {
      bitmap?.close();
      throw error;
    } finally {
      // No live app resources are affected. A genuinely lost context already
      // wins over disposal; forget our local probe record without masking it.
      const entry=textures.get(probe);
      if (entry) {
        textures.delete(probe);
        if (!ended && !gl.isContextLost()) gl.deleteTexture(entry.image);
      }
      windowedX8ProbeInFlight=false;
    }
  }

  function createLegacyPipeline() {
    const vertexSource=`#version 300 es
      layout(location=0) in vec4 position;
      layout(location=1) in vec4 argb;
      uniform vec4 viewport;
      uniform bool xyz;
      uniform mat4 world, view, projection;
      out vec4 rgba;
      void main() {
        rgba=argb.bgra;
        if (xyz) {
          // D3D row-major matrices read as transposes in GLSL. Map the D3D
          // 0..w depth interval to -w..w and flip Y for our top-down target.
          vec4 p=projection*view*world*position;
          gl_Position=vec4(vec2(p.x,-p.y)+p.w/viewport.zw,2.0*p.z-p.w,p.w);
          return;
        }
        // D3D9 integer pixel centers become GL's half-integer centers.
        // Our texture row zero is the *top* guest row, then Present flips
        // it into the browser default framebuffer's bottom-origin raster.
        // XYZRHW is already in target pixels. Cancel the viewport's
        // origin and dimensions before GL applies them; do not move or
        // rescale the geometry when clipping to an off-center viewport.
        vec2 ndc=2.0*(position.xy+0.5-viewport.xy)/viewport.zw-1.0;
        gl_Position=vec4(ndc,2.0*position.z-1.0,1.0);
      }`;
    const fragmentSource=`#version 300 es
      precision highp float;
      in vec4 rgba;
      out vec4 color;
      void main() { color=rgba; }`;
    const vertex=gl.createShader(gl.VERTEX_SHADER), fragment=gl.createShader(gl.FRAGMENT_SHADER);
    const program=gl.createProgram(), buffer=gl.createBuffer(), vao=gl.createVertexArray();
    try {
      if (!vertex || !fragment || !program || !buffer || !vao)
        throw new GraphicsError("backend-failure","Cannot allocate legacy pipeline");
      for(const [shader,source] of [[vertex,vertexSource],[fragment,fragmentSource]]) {
        gl.shaderSource(shader,source);gl.compileShader(shader);
        if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS))
          throw new GraphicsError("backend-failure","Legacy GLSL fixture rejected");
        gl.attachShader(program,shader);
      }
      gl.linkProgram(program);
      if (!gl.getProgramParameter(program,gl.LINK_STATUS))
        throw new GraphicsError("backend-failure","Legacy GLSL fixture link failed");
      const viewport=gl.getUniformLocation(program,"viewport");
      if (!viewport) throw new GraphicsError("backend-failure","Legacy viewport uniform is missing");
      const xyz=gl.getUniformLocation(program,"xyz");
      const matrices=["world","view","projection"].map(name=>gl.getUniformLocation(program,name));
      if (!xyz || !matrices.every(Boolean)) throw new GraphicsError("backend-failure","Missing D3D9 transform uniforms");
      return {program,buffer,vao,viewport,xyz,matrices};
    } catch(error) {
      gl.deleteProgram(program);gl.deleteBuffer(buffer);gl.deleteVertexArray(vao);
      alive();
      throw error;
    } finally { gl.deleteShader(vertex);gl.deleteShader(fragment); }
  }

  function vertexBuffer(handle) {
    const record=vertexBuffers.get(handle);
    if (!record) throw new GraphicsError("invalid-resource","unknown or destroyed WebGL vertex buffer");
    return record;
  }

  function createImmutableVertexBuffer(bytes) {
    alive();
    if (!(bytes instanceof Uint8Array) || bytes.byteLength<4 || bytes.byteLength>65536 ||
        bytes.byteLength%4) throw invalid("invalid WebGL vertex buffer byte count");
    // Keep an owned immutable copy for bounded float validation at draw time,
    // not to reupload on each draw. The actual input below is this GL buffer.
    const copy=new Uint8Array(bytes);
    const buffer=gl.createBuffer(), vao=gl.createVertexArray();
    try {
      if (!buffer || !vao) throw new GraphicsError("backend-failure","Cannot allocate legacy vertex buffer");
      gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
      gl.bufferData(gl.ARRAY_BUFFER,copy,gl.STATIC_DRAW);
      checkError("D3D9 vertex-buffer upload");
      const handle=Object.freeze({});
      vertexBuffers.set(handle,{buffer,vao,data:new DataView(copy.buffer)});
      return handle;
    } catch(error) {
      gl.deleteVertexArray(vao); gl.deleteBuffer(buffer);
      alive();
      throw error;
    } finally { gl.bindBuffer(gl.ARRAY_BUFFER,null); }
  }

  function destroyVertexBuffer(handle) {
    alive();
    const {buffer,vao}=vertexBuffer(handle);
    vertexBuffers.delete(handle);
    gl.deleteVertexArray(vao); gl.deleteBuffer(buffer);
    checkError("D3D9 vertex-buffer retirement");
  }

  function indexBuffer(handle) {
    const record=indexBuffers.get(handle);
    if (!record) throw new GraphicsError("invalid-resource","unknown or destroyed WebGL index buffer");
    return record;
  }

  function createIndexBuffer(bytes,indexWidth) {
    alive();
    if (!(bytes instanceof Uint8Array) || bytes.byteLength<3*indexWidth || bytes.byteLength>65536 ||
        bytes.byteLength%indexWidth) throw invalid("invalid WebGL index byte count");
    const copy=new Uint8Array(bytes), buffer=gl.createBuffer();
    if (!buffer) {
      alive();
      throw new GraphicsError("backend-failure","Cannot allocate legacy index buffer");
    }
    try {
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,buffer);
      gl.bufferData(gl.ELEMENT_ARRAY_BUFFER,copy,gl.STATIC_DRAW);
      checkError("D3D9 typed index upload");
      const handle=Object.freeze({});
      indexBuffers.set(handle,{buffer,indexWidth,data:new DataView(copy.buffer)});
      return handle;
    } catch(error) {
      gl.deleteBuffer(buffer);
      throw error;
    } finally { gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,null); }
  }

  function destroyIndexBuffer(handle) {
    alive();
    const {buffer}=indexBuffer(handle);
    indexBuffers.delete(handle);
    gl.deleteBuffer(buffer);
    checkError("D3D9 index-buffer retirement");
  }

  function legacy9Draw(handle,bytes) {
    alive();
    const entry=renderTexture(handle),state=legacyPipeline??=createLegacyPipeline();
    drawLegacy(entry,state.vao,state.buffer,0,0,bytes);
  }

  function legacy9Fixed(handle,command,name,kind,dims,bytes) {
    if ((command===23 || command===25) && batchFixedDraws) checkContext();
    else alive();
    const root=texture(handle);
    const fixed=root.fixed??=createFixedPipeline(gl,checkError);
    if (command===24) {
      if (kind===75) {
        root.depthSource=fixed.depthTarget(name,dims);
        return;
      }
      root.render=fixed.target(name,kind,dims);
      const entry=renderTexture(handle);
      entry.viewport=entry.scissor=undefined;
      return;
    }
    const entry=renderTexture(handle);
    if (command===21) return fixed.upload(name,kind,dims,bytes);
    if (command===25) {
      try {
        // An in-place update doesn't replace a buffer or change VAO state.
        // Still surface previous draw failures before mutating the buffer.
        checkDraws();
        return fixed.update(name,kind,dims,bytes);
      } catch (error) {
        endFixedPass();
        throw error;
      }
    }
    if (command===22) return fixed.release(name);
    // Raster setters replace their arrays. Blend, scissor and channel
    // masks don't affect the geometry, shader bindings or framebuffer.
    const {viewport,scissor,blend,colorWriteMask}=entry;
    const depth=!!new DataView(bytes.buffer,bytes.byteOffset).getUint32(40,true);
    if (pass && (pass.entry!==entry || pass.depth!==depth || pass.source!==entry.depthSource ||
        pass.viewport!==viewport)) endFixedPass();
    try {
      if (!pass) {
        const rect=viewport??[0,0,entry.width,entry.height];
        if (depth && !(entry.depthSource??entry).depth) flushDraws();
        pass={entry,fixed,depth,source:entry.depthSource,rect,viewport,scissor,blend,colorWriteMask};
        framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,entry);
        applyLegacyRaster(entry,rect,scissor);
        if (depth) attachLegacyDepth(entry);
      } else {
        if (pass.blend!==blend) {
          pass.blend=blend;
          applyBlend(blend);
        }
        if (pass.colorWriteMask!==colorWriteMask) {
          pass.colorWriteMask=colorWriteMask;
          applyColorMask(entry);
        }
        if (pass.scissor!==scissor) {
          pass.scissor=scissor;
          if (scissor) applyLegacy9Scissor(scissor);
          else gl.disable(gl.SCISSOR_TEST);
        }
      }
      fixed.draw(bytes,pass.rect,batchFixedDraws ? finishDraw : undefined);
      if (!batchFixedDraws) endFixedPass();
      else if (pendingDraws===32) checkDraws();
    } catch (error) {
      endFixedPass();
      throw error;
    }
  }

  function legacy9DrawXYZ(handle,bytes,depthMode) {
    alive();
    const entry=renderTexture(handle),state=legacyPipeline??=createLegacyPipeline();
    const matrices=new Float32Array(bytes.buffer,bytes.byteOffset,48);
    drawLegacy(entry,state.vao,state.buffer,0,0,bytes.subarray(192),undefined,{matrices,depthMode});
  }

  function legacy9DrawVertexBuffer(target,vertices,offset,first) {
    alive();
    const entry=renderTexture(target), {buffer,vao,data}=vertexBuffer(vertices);
    const start=legacy9VertexSpan(data.byteLength,offset,first);
    validateLegacy9Vertices(data,start,entry.width,entry.height);
    drawLegacy(entry,vao,buffer,offset,first);
  }

  function legacy9DrawIndexed(target,vertices,indices,range,strip=false) {
    alive();
    const entry=renderTexture(target), {buffer,vao,data}=vertexBuffer(vertices), elements=indexBuffer(indices);
    const {indexWidth}=elements, wide=indexWidth===4;
    const span=strip ? legacy9StripSpan(data.byteLength,elements.data.byteLength,range,indexWidth)
      : legacy9IndexSpan(data.byteLength,elements.data.byteLength,range,indexWidth);
    const count=strip ? span.elements : 3, {attrib,indexOffset}=span;
    const vertexOffsets=[];
    for (let i=0;i<count;i++) {
      const position=indexOffset+i*indexWidth;
      const index=wide ? elements.data.getUint32(position,true) : elements.data.getUint16(position,true);
      // WebGL2's fixed primitive restart is always enabled, not D3D9
      // triangle-list behavior. Never record a silent restart on a sentinel.
      if (index===(wide ? 0xffffffff : 0xffff) || (wide && index>maxElementIndex) ||
          index<range.min || index-range.min>=range.count)
        throw invalid("Index refers outside the declared or supported vertex range");
      vertexOffsets.push(attrib+index*20);
    }
    for (const offset of vertexOffsets) validateLegacy9Vertex(data,offset,entry.width,entry.height);
    drawLegacy(entry,vao,buffer,attrib,0,undefined,{
      buffer:elements.buffer,offset:indexOffset,type:wide ? gl.UNSIGNED_INT : gl.UNSIGNED_SHORT,
      mode:strip ? gl.TRIANGLE_STRIP : gl.TRIANGLES,count});
  }

  function applyColorMask(entry) {
    const mask=entry.colorWriteMask;
    // X8 backing remains opaque. Diffuse alpha still feeds the blend unit.
    gl.colorMask(mask===undefined || !!(mask&1),mask===undefined || !!(mask&2),mask===undefined || !!(mask&4),
      !!entry.alpha && (mask===undefined || !!(mask&8)));
  }

  function applyBlend(blend) {
    if (!blend) return gl.disable(gl.BLEND);
    gl.enable(gl.BLEND);
    gl.blendFunc(blend[0],blend[1]);
    gl.blendEquation(blend[2]);
  }

  function applyLegacyRaster(entry,viewport,clip) {
    applyColorMask(entry);
    gl.viewport(...viewport);
    applyLegacy9Scissor(clip);
    gl.disable(gl.DEPTH_TEST);gl.disable(gl.CULL_FACE);gl.disable(gl.DITHER);
    applyBlend(entry.blend);
  }

  function drawLegacy(entry,vao,buffer,offset,first,upload,elements,xyz) {
    const state=legacyPipeline??=createLegacyPipeline();
    const viewport=entry.viewport??[0,0,entry.width,entry.height], clip=legacy9Clip(entry);
    framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,entry);
    try {
      applyLegacyRaster(entry,viewport,clip);
      gl.useProgram(state.program);
      gl.uniform4f(state.viewport,...viewport);
      gl.uniform1i(state.xyz,xyz ? 1 : 0);
      if (xyz) {
        for (let i=0;i<3;i++) gl.uniformMatrix4fv(state.matrices[i],false,xyz.matrices,i*16,16);
        if (xyz.depthMode) {
          attachLegacyDepth(entry);
          gl.enable(gl.DEPTH_TEST);
          gl.depthFunc(gl.LEQUAL);
          gl.depthMask(xyz.depthMode===3);
        }
      }
      gl.bindVertexArray(vao);
      gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
      if (upload) gl.bufferData(gl.ARRAY_BUFFER,upload,gl.STREAM_DRAW);
      const stride=xyz ? 16 : 20;
      gl.vertexAttribPointer(0,xyz ? 3 : 4,gl.FLOAT,false,stride,offset);
      gl.vertexAttribPointer(1,4,gl.UNSIGNED_BYTE,true,stride,offset+stride-4);
      gl.enableVertexAttribArray(0);gl.enableVertexAttribArray(1);
      if (elements) {
        gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,elements.buffer);
        gl.drawElements(elements.mode,elements.count,elements.type,elements.offset);
      } else gl.drawArrays(gl.TRIANGLES,first,xyz ? upload.length/16 : 3);
      checkError("D3D9 FVF triangle");
    } finally {
      if (xyz?.depthMode) {
        gl.depthMask(true);
        gl.disable(gl.DEPTH_TEST);
        detachLegacyDepth();
      }
      gl.colorMask(true,true,true,true);
      if (entry.blend) gl.disable(gl.BLEND);
      if (clip) gl.disable(gl.SCISSOR_TEST);
      if (elements) gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,null); // Do not let the VB VAO pin old index storage.
      gl.bindVertexArray(null);gl.bindBuffer(gl.ARRAY_BUFFER,null);gl.useProgram(null);
      framebuffer(gl.DRAW_FRAMEBUFFER,drawFramebuffer,null);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,null);
    }
  }

  function readTexture2D(handle, region) {
    alive();
    return readPixels(texture(handle),region);
  }

  function legacy9Readback(handle,name,width,height) {
    alive();
    const root=texture(handle);
    // Reading a saved surface must not change the active render target.
    const entry=name ? root.fixed?.renderTexture(name) : root;
    if (entry?.width!==width || entry.height!==height) throw invalid("Mismatched D3D9 readback");
    return readPixels(entry,{x:0,y:0,width,height});
  }

  function readPixels(entry,region) {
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
    entry.fixed?.dispose();
    if (entry.depth) gl.deleteRenderbuffer(entry.depth);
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
    endFixedPass();
    canvas.removeEventListener("webglcontextlost", contextLost);
    end("WebGL renderer disposed");
    for (const entry of textures.values()) {
      entry.fixed?.dispose();
      if (entry.depth) gl.deleteRenderbuffer(entry.depth);
      gl.deleteTexture(entry.image);
    }
    textures.clear();
    for (const {buffer,vao} of vertexBuffers.values()) {
      gl.deleteVertexArray(vao); gl.deleteBuffer(buffer);
    }
    vertexBuffers.clear();
    for (const {buffer} of indexBuffers.values()) gl.deleteBuffer(buffer);
    indexBuffers.clear();
    gl.deleteFramebuffer(readFramebuffer);
    gl.deleteFramebuffer(drawFramebuffer);
    if (legacyPipeline) {
      gl.deleteProgram(legacyPipeline.program);
      gl.deleteBuffer(legacyPipeline.buffer);
      gl.deleteVertexArray(legacyPipeline.vao);
      legacyPipeline=undefined;
    }
  }
  return Object.freeze({
    backend: "webgl2",
    maxTextureDimension2D,
    textureFormats: Object.freeze([format]),
    ...(d3d9Fixture ? {legacy9Clear,legacy9Blend,legacy9Flip,legacy9Draw,legacy9DrawXYZ,legacy9DrawVertexBuffer,createImmutableVertexBuffer,
      destroyVertexBuffer,legacy9DrawIndexed,createImmutableIndexBuffer:bytes=>createIndexBuffer(bytes,2),
      destroyIndexBuffer,snapshotTexture2D:snapshotLegacy9Texture,fencedTextureSnapshots:true,
      cpuOnlyLegacy9Flip:true} : {}),
    ...(d3d9Fixture && createFixedPipeline ? {legacy9Fixed,legacy9Readback} : {}),
    ...(d3d9Fixture && d3d9IndexStripFixture ? {
      legacy9DrawIndexedStrip:(target,vertices,indices,range)=>legacy9DrawIndexed(target,vertices,indices,range,true),
    } : {}),
    ...(d3d9Fixture && d3d9WindowedX8Probe && typeof OffscreenCanvas==="function" &&
      canvas instanceof OffscreenCanvas && typeof canvas.transferToImageBitmap==="function" ?
      {probeD3D9WindowedX8} : {}),
    ...(d3d9Fixture && d3d9ScissorFixture ? {legacy9Scissor} : {}),
    ...(d3d9Fixture && d3d9ColorWriteFixture ? {legacy9ColorWrite} : {}),
    ...(d3d9Fixture && d3d9ViewportFixture ? {legacy9Viewport} : {}),
    ...(supportsLegacyIndex32 ? {createImmutableIndexBuffer32:bytes=>createIndexBuffer(bytes,4)} : {}),
    presentTextureFormat: format,
    lost,
    createTexture2D, uploadTexture2D, copyTexture2D, presentTexture2D,
    readTexture2D, destroyTexture, waitForIdle, dispose,
  });
}
