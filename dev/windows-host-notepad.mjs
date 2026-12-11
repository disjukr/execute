import assert from "node:assert/strict";
import { setTimeout as sleep } from "node:timers/promises";

// Observe the browser's ordinary process messages. A packaged launcher can
// return zero after its editor child has already failed.
export async function checkNotepad(path, { call, evaluate, url, poll }) {
  await call("Page.enable");
  await call("Page.addScriptToEvaluateOnNewDocument", { source: `(() => {
    window.notepadExits = [];
    window.Worker = class extends Worker {
      constructor(...args) {
        super(...args);
        this.addEventListener("message", ({data}) => {
          if (data?.kind === "processClosed")
            window.notepadExits.push({ pid: data.pid, code: data.code, error: data.error });
          if (data?.kind === "drained") window.notepadDone = true;
        });
      }
    };
  })()` });
  await call("Page.navigate", { url });
  const reportExit = async () => {
    const { done, exits, error } = await evaluate(`({
      done: window.notepadDone, exits: window.notepadExits,
      error: document.querySelector("header [role=alert]")?.textContent
    })`);
    if (done || error) {
      const status = (exits ?? []).map(e => "PID " + e.pid + " 0x" + e.code.toString(16) +
        (e.error ? " " + e.error : "")).join(", ");
      throw Error("Editor unavailable for " + path + " " + (status || error));
    }
  };
  const point = await poll("visible Notepad editor", async () => {
    const editor = await evaluate(`(() => {
      const candidates = [...document.querySelectorAll(".execute-child canvas")]
        .filter(c => c.getBoundingClientRect().height > 40);
      const canvas = candidates.sort((a,b) => b.width*b.height - a.width*a.height)[0];
      if (!canvas) return null;
      canvas.focus();
      window.notepadEditor = canvas;
      const rect = canvas.getBoundingClientRect();
      return { x: rect.left + 12, y: rect.top + 12 };
    })()`);
    if (!editor) await reportExit();
    return editor;
  });
  for (const type of ["mousePressed","mouseReleased"])
    await call("Input.dispatchMouseEvent", { type, button: "left", clickCount: 1, ...point });
  const ink = () => evaluate(`(() => {
    const c = window.notepadEditor;
    if (!c.isConnected) return -1;
    const {data} = c.getContext("2d").getImageData(0, 0, Math.min(350,c.width), Math.min(120,c.height));
    let count=0;
    for (let i=0; i<data.length; i+=4)
      if (data[i]<120 && data[i+1]<120 && data[i+2]<120 && data[i+3]>150) count++;
    return count;
  })()`);
  await sleep(750);
  const before = await ink();
  assert.ok(before >= 0, "Editor closed before typing");
  const text = "execute42";
  for (const key of text) {
    const code = /[a-z]/.test(key) ? "Key"+key.toUpperCase() : "Digit"+key;
    const windowsVirtualKeyCode = key.toUpperCase().charCodeAt(0);
    for (const type of ["keyDown","keyUp"])
      await call("Input.dispatchKeyEvent", { type, key, code, windowsVirtualKeyCode,
        ...(type==="keyDown" ? {text:key} : {}) });
  }
  const after = await poll("typed text in Notepad", async () => {
    await reportExit();
    const count = await ink();
    return count > before + 50 && count;
  });
  console.log("Notepad editor accepted input", { path, text, before, after });
}
