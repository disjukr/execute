import {approveTranslation, exact, reject, validBytes, validId} from "./worker-contract.js";
import {compilePair} from "./pair.js";

let renderer, pending, active = false, lastId = 0;

function initialize(port) {
  if (renderer || !(port instanceof MessagePort)) throw Error("Invalid compiler initialization");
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
      renderer.postMessage({id, plan, translation});
    } catch (error) {
      pending = null;
      fail(error);
    }
  });
}

self.onmessage = async ({data}) => {
  const id = data?.id;
  if (!validId(id) || id <= lastId) return reject(self, id, "Invalid compiler request ID");
  lastId = id;
  if (active) return reject(self, id, "Compiler queue is full");
  active = true;
  try {
    if (data.op === "initialize" && exact(data, ["id", "op", "port"])) {
      initialize(data.port);
    } else if (data.op === "compile" && exact(data, ["id", "op", "vs", "ps", "plan"])) {
      if (!renderer) throw Error("Compiler not initialized");
      if (!validBytes(data.vs) || !validBytes(data.ps)) throw Error("Invalid DXBC");
      const translation = compilePair(data.vs, data.ps);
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
