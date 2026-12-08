import {
  approveTranslation, compilerBytes, digest, exact, maxOutputBytes, maxShaderBytes, reject,
  validBytes, validId,
} from "./worker-contract.js";

let compiler, renderer, pending, active = false, lastId = 0;

async function initialize(wasm, port) {
  if (renderer || !validBytes(wasm, compilerBytes) || wasm.byteLength !== compilerBytes ||
      !(port instanceof MessagePort)) throw Error("Invalid compiler initialization");
  const actual = [...new Uint8Array(await crypto.subtle.digest("SHA-256", wasm))]
      .map(byte => byte.toString(16).padStart(2, "0")).join("");
  if (actual !== digest) throw Error("Compiler SHA-256 mismatch");
  const module = await WebAssembly.compile(wasm);
  if (WebAssembly.Module.imports(module).length !== 0) throw Error("Unexpected compiler imports");
  compiler = (await WebAssembly.instantiate(module)).exports;
  renderer = port;
  renderer.onmessage = ({data}) => {
    if (!pending || data?.id !== pending.id) return;
    const {resolve, fail} = pending;
    pending = null;
    if (exact(data, ["id", "ready"]) && typeof data.ready === "string") resolve(data.ready);
    else if (exact(data, ["id", "error"]) && typeof data.error === "string") fail(Error(data.error));
    else fail(Error("Invalid renderer response"));
  };
}

function install(id, plan, translation) {
  return new Promise((resolve, fail) => {
    pending = {id, resolve, fail};
    try {
      renderer.postMessage({id, compiler: digest, plan, translation});
    } catch (error) {
      pending = null;
      fail(error);
    }
  });
}

function compile(vs, ps) {
  if (!compiler) throw Error("Compiler not initialized");
  if (!validBytes(vs, maxShaderBytes) || !validBytes(ps, maxShaderBytes)) {
    throw Error("DXBC size exceeds fixture bounds");
  }
  for (const [stage, data] of [vs, ps].entries()) {
    const at = compiler.reserve(stage, data.byteLength);
    if (!at) throw Error("Compiler staging allocation failed");
    new Uint8Array(compiler.memory.buffer, at, data.byteLength).set(new Uint8Array(data));
  }
  // The pinned Wine MRT case matches raw register locations, not names.
  const status = compiler.compile(0);
  const length = compiler.output_len();
  if (length <= 0 || length > maxOutputBytes) throw Error("Compiler output exceeds fixture bounds");
  const output = JSON.parse(new TextDecoder().decode(
    new Uint8Array(compiler.memory.buffer, compiler.output_ptr(), length)));
  if (status !== 0) throw Error(output.error ?? "Iridia rejected shader pair");
  const {vertex, fragment, vertexBindings, fragmentBindings} = output;
  return {vertex, fragment, vertexBindings, fragmentBindings};
}

self.onmessage = async ({data}) => {
  const id = data?.id;
  if (!validId(id) || id <= lastId) return reject(self, id, "Invalid compiler request ID");
  lastId = id;
  if (active) return reject(self, id, "Compiler queue is full");
  active = true;
  try {
    if (data.op === "initialize" && exact(data, ["id", "op", "wasm", "port"])) {
      await initialize(data.wasm, data.port);
    } else if (data.op === "compile" && exact(data, ["id", "op", "vs", "ps", "plan"])) {
      const translation = compile(data.vs, data.ps);
      approveTranslation(data.plan, translation);
      const ready = await install(id, data.plan, translation);
      if (ready !== data.plan) throw Error("Renderer returned the wrong pipeline slot");
      self.postMessage({id, ok: true, ready});
      return;
    } else {
      throw Error("Unsupported compiler request");
    }
    self.postMessage({id, ok: true});
  } catch (error) {
    reject(self, id, error);
  } finally {
    active = false;
  }
};
