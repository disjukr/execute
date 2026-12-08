import { createGraphicsDevice } from "../../browser/graphics/contract.js";
import { createWebGL2Renderer } from "../../browser/graphics/webgl2-textures.js";

function equal(actual, expected, message) {
  if (JSON.stringify(actual) !== JSON.stringify(expected)) {
    throw new Error(message + ": " + JSON.stringify(actual) + " != " + JSON.stringify(expected));
  }
}
function throws(operation, code) {
  try { operation(); }
  catch (error) { equal(error.code, code, "expected graphics diagnostic"); return; }
  throw new Error("operation unexpectedly succeeded: " + code);
}

self.onmessage = async ({data: canvas}) => {
  try {
    let reads = 0, waits = 0, finishes = 0, blits = 0;
    const proto = WebGL2RenderingContext.prototype;
    for (const [name, count] of [
      ["readPixels", () => reads++],
      ["clientWaitSync", () => waits++],
      ["finish", () => finishes++],
      ["blitFramebuffer", () => blits++],
    ]) {
      const original = proto[name];
      proto[name] = function (...args) { count(); return original.apply(this, args); };
    }

    const colors = [[211,68,47,255], [36,170,74,255], [61,87,210,255], [228,193,48,255]];
    const renderer = createWebGL2Renderer(canvas);
    const device = createGraphicsDevice(renderer);
    const desc = (width, height) => ({width, height, format: "rgba8unorm"});
    const rect = (x, y, width, height) => ({x, y, width, height});
    const src = device.createTexture2D(desc(4, 3)), dst = device.createTexture2D(desc(2, 2));
    const raw = new Uint8Array(20).fill(0xaa);
    const staging = raw.subarray(3);
    staging.set(colors[0], 0);
    staging.set(colors[1], 4);
    staging.set(colors[2], 9);
    staging.set(colors[3], 13);
    const region = rect(1, 0, 2, 2);
    device.uploadTexture2D(src, region, {data: staging, bytesPerRow: 9});
    const alt = new Uint8Array(20).fill(0xbb);
    alt.set([9,16,23,37], 0);
    alt.set([38,44,51,67], 8);
    alt.set([72,81,93,106], 16);
    device.uploadTexture2D(src, rect(3, 0, 1, 3), {data: alt, bytesPerRow: 8});
    equal(Array.from(await device.readTexture2D(src, rect(3, 0, 1, 3))),
      [9,16,23,37,38,44,51,67,72,81,93,106], "whole-texel pitch and raw alpha");
    equal(Array.from(await device.readTexture2D(src, rect(0, 0, 1, 3))),
      Array(12).fill(0), "upload must not touch its adjacent column");

    throws(() => device.uploadTexture2D(src, region, {data: staging.subarray(1), bytesPerRow: 9}), "invalid-input");
    throws(() => device.uploadTexture2D(src, region, {data: staging, bytesPerRow: 7}), "invalid-input");
    throws(() => device.copyTexture2D(src, dst, region, {x: 1, y: 0}), "invalid-input");
    throws(() => device.copyTexture2D(src, src, region, {x: 0, y: 0}), "unsupported");
    throws(() => device.createTexture2D({width: 1, height: 1, format: "bgra8unorm"}), "unsupported");
    device.copyTexture2D(src, dst, region, {x: 0, y: 0});
    device.destroyTexture(src); // Ordered behind the copy, before the destination is presented.
    const recycled = device.createTexture2D(desc(1, 1));
    equal([recycled.slot, recycled.generation], [src.slot, src.generation + 1], "generation after reuse");
    throws(() => device.presentTexture2D(src), "invalid-resource");

    const statsBefore = {reads, waits, finishes, blits};
    const serial = device.presentTexture2D(dst);
    equal({reads, waits, finishes, blits}, {...statsBefore, blits: statsBefore.blits + 1},
      "present submits one GPU blit with no readback or wait");
    await device.waitForSerial(serial);
    equal(device.completedSerial, serial, "present serial completed by real fence");
    if (waits <= statsBefore.waits) throw new Error("no GPU fence was polled");
    equal(Array.from(await device.readTexture2D(dst, rect(0, 0, 2, 2))),
      colors.flat(), "GPU copy preserves odd-pitch source and top-left rows");

    const isolatedCanvas = new OffscreenCanvas(1, 1);
    const isolatedRenderer = createWebGL2Renderer(isolatedCanvas);
    const isolated = createGraphicsDevice(isolatedRenderer);
    throws(() => isolated.presentTexture2D(dst), "invalid-resource");
    const fresh = isolated.createTexture2D(desc(1, 1));
    const ext = isolatedCanvas.getContext("webgl2").getExtension("WEBGL_lose_context");
    if (!ext) throw new Error("WebGL loss extension is unavailable");
    ext.loseContext();
    const loss = await isolatedRenderer.lost;
    equal(loss.code, "device-lost", "explicit browser graphics reset");
    throws(() => isolated.presentTexture2D(fresh), "device-lost");
    isolated.dispose();

    const transient = createWebGL2Renderer(new OffscreenCanvas(1, 1));
    const waitFailure = transient.waitForIdle().then(() => "completed", (error) => error.code);
    transient.dispose();
    transient.dispose();
    equal(await waitFailure, "device-lost", "dispose cancels pending GPU fence");
    self.postMessage({colors, reads, waits, finishes, blits});
  } catch (error) {
    self.postMessage({error: error.stack ?? String(error)});
  }
};
