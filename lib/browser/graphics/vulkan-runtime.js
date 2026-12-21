// On-demand WebGPU endpoint for the unkernel Vulkan ICD. Each VkConnection
// owns its object namespace and may publish only through its caller's HWND.
import {VkRenderer,vkDeviceDescriptor} from "../../../vendor/unkernel/js/core/vk-host.ts";
import {translate} from "./spirv/translate.js";

const decoder=new TextDecoder();
function header(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length<10 || bytes.length>0xffffffff) return;
  const view=new DataView(bytes.buffer,bytes.byteOffset,8);
  const length=view.getUint32(0,true), json=view.getUint32(4,true);
  if (length!==bytes.length-8 || !json || Math.ceil(json/4)*4>length) return;
  try { return JSON.parse(decoder.decode(bytes.subarray(8,8+json))); }
  catch { return; }
}

// The ICD can coalesce one-way resource operations. Validate the complete
// sequence before feeding any commands. Presentation and replies still
// require their own transfer and the normal window and sequence checks.
function resourceFrames(bytes) {
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.length);
  const start=8+Math.ceil(view.getUint32(4,true)/4)*4;
  if (start>=bytes.length) return;
  for (let i=start;i<bytes.length;) {
    if (bytes.length-i<8) return;
    const end=i+8+view.getUint32(i,true);
    if (end>bytes.length) return;
    const msg=header(bytes.subarray(i,end));
    if (typeof msg?.op!=="string" || msg.op==="batch" || msg.op==="present" || (msg.r??0)!==0) return;
    i=end;
  }
  return bytes.subarray(start);
}

export function createVulkanTransport(renderer,publish) {
  const links=new Map();
  let next=0,disposed=false;
  function close(link) {
    if (links.get(link.handle)!==link) return;
    links.delete(link.handle);
    link.wait?.resolve(0);
    link.connection.close();
  }
  function open(pid) {
    // kw_link.fd is a positive signed int. Reuse free values after wrap.
    if (renderer.isLost || links.size===0x7fffffff) return 0;
    do { next=next===0x7fffffff ? 1 : next+1; } while (links.has(next));
    const link={pid,handle:next};
    link.connection=renderer.connect(bytes=>{
      const msg=header(bytes);
      if (!msg?.r || msg.r!==link.wait?.sequence) return close(link);
      link.wait.resolve(bytes);
    },()=>close(link));
    links.set(link.handle,link);
    return link.handle;
  }
  async function request(data) {
    if (disposed) return 0;
    const {pid,hwnd,command,handle,sequence,bytes}=data;
    if (command===1) return open(pid);
    const link=links.get(handle);
    if (!link || link.pid!==pid) return 0;
    if (command===4) { close(link); return 1; }
    if (command!==2 || link.busy) return 0;
    const msg=header(bytes);
    if (!msg || typeof msg.op!=="string" || (msg.r??0)!==sequence ||
        (msg.op==="present")!==!!hwnd || (hwnd && (!sequence || msg.readback!==0))) return 0;
    const frames=msg.op==="batch" ? !sequence && resourceFrames(bytes) : bytes;
    if (!frames) return 0;
    link.busy=true;
    try {
      const previous=link.connection.lastPresented;
      const wait=sequence && {sequence,...Promise.withResolvers()};
      if (wait) link.wait=wait;
      link.connection.feed(frames);
      if (!wait) return links.has(handle) ? 1 : 0;
      const reply=await wait.promise;
      if (!links.has(handle)) return 0;
      if (hwnd && reply && !header(reply)?.err) {
        const info=link.connection.lastPresented;
        if (!info || info===previous || info.image!==msg.image || !publish(data,info)) return 0;
      }
      return reply;
    } catch (error) {
      console.warn("Vulkan transfer failed",error);
      close(link);
      return 0;
    } finally {
      link.busy=false;
      link.wait=undefined;
    }
  }
  return {
    request,
    release(pid) { for (const link of links.values()) if (link.pid===pid) close(link); },
    dispose() {
      disposed=true;
      for (const link of links.values()) close(link);
    },
  };
}

export async function createVulkanRuntime(paint) {
  const adapter=await navigator.gpu?.requestAdapter();
  if (!adapter) throw Error("No WebGPU adapter for Vulkan");
  const descriptor=vkDeviceDescriptor(adapter);
  for (const f of ["texture-formats-tier1","texture-formats-tier2","primitive-index"])
    if (adapter.features.has(f)) descriptor.requiredFeatures.push(f);
  const device=await adapter.requestDevice(descriptor);
  const renderer=new VkRenderer({adapter,device,shaders:{translate},external:false});
  // Copy the swap chain into a compatible canvas. No CPU texture readback.
  let target;
  const transport=createVulkanTransport(renderer,(data,info)=>{
    const {width,height,texture}=info;
    const format=texture.format.replace(/-srgb$/,"");
    if (!target || target.canvas.width!==width || target.canvas.height!==height || target.format!==format) {
      const canvas=new OffscreenCanvas(width,height);
      const context=canvas.getContext("webgpu");
      context.configure({device,format,alphaMode:"opaque",usage:GPUTextureUsage.COPY_DST|GPUTextureUsage.RENDER_ATTACHMENT});
      target={canvas,context,format};
    }
    const encoder=device.createCommandEncoder();
    encoder.copyTextureToTexture({texture},{texture:target.context.getCurrentTexture()},[width,height]);
    device.queue.submit([encoder.finish()]);
    const bitmap=target.canvas.transferToImageBitmap();
    try { return paint(data,bitmap); }
    finally { bitmap.close(); }
  });
  return {...transport,dispose() {
    transport.dispose();
    target?.context.unconfigure();
    device.destroy();
  }};
}
