// SPDX-License-Identifier: MIT
// Dedicated compiler worker, serialized by the owning DXGI transfer queue.
let compiler;
async function instantiate() {
  const response=await fetch(new URL('iridia.wasm',self.location.href));
  if (!response.ok) throw Error('Missing optional Iridia compiler');
  const bytes=await response.arrayBuffer();
  const digest=Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),
    b=>b.toString(16).padStart(2,'0')).join('');
  if (!['1d0ca1bc3ef47232c4f544a19905fe7169f3726b8151e8e713d72f4f01ec8132',
        '76fd5151bb407c71e3f9b503e049c4110641f90b39b655c9d31bff9112f6e1f9'].includes(digest))
    throw Error('Unexpected compiler digest');
  const module=await WebAssembly.compile(bytes);
  if (WebAssembly.Module.imports(module).length) throw Error('Unexpected compiler imports');
  return (await WebAssembly.instantiate(module)).exports;
}
self.onmessage=async ({data:{stage,bytes}})=>{
  try {
    if (!(bytes instanceof Uint8Array) || !bytes.length || bytes.length>65536) throw Error('Invalid DXBC');
    // A local straight-line SM4 compiler handles numeric vertex and pixel
    // programs. Retain the optional pinned translator for other profiles.
    const {translateSm4}=await import(new URL("sm4.js",self.location.href).href);
    try {
      const value=translateSm4(stage,bytes);
      self.postMessage({value});
      return;
    } catch (unsupported) {
      if (!compiler) {
        try { await (compiler=instantiate()); }
        catch { compiler=undefined; throw unsupported; }
      }
    }
    const wasm=await compiler;
    const index=stage==='vertex'?0:1;
    const ptr=wasm.reserve(index,bytes.length);
    if (!ptr) throw Error('Compiler staging allocation failed');
    new Uint8Array(wasm.memory.buffer,ptr,bytes.length).set(bytes);
    const status=wasm.compile_stage(index);
    const length=wasm.output_len();
    if (!length || length>131072) throw Error('Invalid compiler result');
    const value=JSON.parse(new TextDecoder().decode(new Uint8Array(wasm.memory.buffer,wasm.output_ptr(),length)));
    if (status) throw Error(value.error);
    self.postMessage({value});
  } catch (error) {
    self.postMessage({error:error.message});
  }
};
