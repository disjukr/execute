import assert from "node:assert/strict";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

// Observe the browser's ordinary process messages. A packaged launcher can
// return zero after its editor child has already failed.
export async function checkNotepad(path, { call, evaluate, url, poll, startup }) {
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
  startup?.mark("start");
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
  // The host verifies the registration and exact manifest entry point.
  // Wait for launch before treating the absence of a package as conclusive.
  const mode = await poll("editor launch", async () => {
    await reportExit();
    return evaluate(`document.querySelector("main > *") &&
      (document.querySelector("main").dataset.guestPackage ? "packaged" : "classic")`);
  });
  if (mode === "packaged") {
    await checkPackagedEditor(path, { call, evaluate, poll, reportExit, startup });
    return mode;
  }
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
  assert.ok(await evaluate(`(() => {
    const frame = window.notepadEditor.closest(".execute-window");
    const caption = frame.querySelector(".execute-caption").getBoundingClientRect();
    const menu = frame.querySelector("nav");
    const layer = frame.querySelector(":scope > .execute-child-clip");
    const radius = parseFloat(getComputedStyle(frame).borderBottomLeftRadius);
    const expected = Math.max(0, radius - frame.clientLeft);
    if (getComputedStyle(layer).overflow !== "hidden" ||
        parseFloat(getComputedStyle(layer).borderBottomLeftRadius) !== expected ||
        parseFloat(getComputedStyle(layer).borderBottomRightRadius) !== expected) return false;
    const aligned = () => {
      const bar = menu.getBoundingClientRect();
      const client = frame.querySelector(":scope > canvas").getBoundingClientRect();
      const clip = layer.getBoundingClientRect();
      const edit = window.notepadEditor.getBoundingClientRect();
      return bar.height > 0 && bar.top >= caption.bottom && edit.top >= bar.bottom - 1 &&
        ["left","top","width","height"].every(k => Math.abs(client[k]-clip[k]) < 0.5);
    };
    if (!caption.height || !aligned() || !document.elementFromPoint(caption.x+20,caption.y+10)
        ?.closest(".execute-caption")) return false;
    // A host tab can change its inherited styles without a guest WM_SIZE.
    const padding = menu.style.paddingBlock;
    try {
      menu.style.paddingBlock = "8px";
      return aligned();
    } finally {
      menu.style.paddingBlock = padding;
    }
  })()`), "Notepad's child layer must follow the client bounds when the menu reflows");
  async function clickLabel(selector) {
    const xy = await evaluate(`(() => {
      const frame = window.notepadEditor.closest(".execute-window");
      const node = frame.querySelector(${JSON.stringify(selector)});
      const r = node.getBoundingClientRect();
      return {x: r.left + Math.min(16, r.width/2), y: r.top + r.height/2};
    })()`);
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent", {type, button:"left", clickCount:1, ...xy});
  }
  const hasClientFocus = () => evaluate(`(() => {
    const frame = window.notepadEditor.closest(".execute-window");
    const active = document.activeElement;
    return !frame.editContext && active instanceof HTMLCanvasElement &&
      frame.contains(active) && (!window.EditContext || !!active.editContext);
  })()`);
  await clickLabel(".execute-title");
  assert.ok(await hasClientFocus(), "Caption must leave IME input on the guest client");
  await clickLabel("nav summary");
  assert.ok(await evaluate(`(() => {
    const frame = window.notepadEditor.closest(".execute-window");
    const label = frame.querySelector("nav details[open] > summary");
    return label && !label.editContext && !frame.editContext &&
      !label.contains(getSelection()?.anchorNode);
  })()`), "Opening the menu must not put a browser caret in its label");
  await clickLabel("nav summary");
  await poll("menu returns input to the guest client", hasClientFocus);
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
  // The classic status bar can be turned off. When present, its text is
  // localized, so compare the rendered glyphs instead of assuming English.
  const statusInk = () => evaluate(`(() => {
    const editor = window.notepadEditor;
    const bar = [...editor.closest(".execute-window").querySelectorAll(".execute-child canvas")]
      .find(c => c !== editor && c.width === editor.width && c.height <= 32 &&
        c.getBoundingClientRect().height > 0);
    if (!bar) return null;
    const {data} = bar.getContext("2d").getImageData(0, 0, bar.width, bar.height);
    let hash = 0;
    for (let i=0; i<data.length; i+=4)
      if (data[i]<120 && data[i+1]<120 && data[i+2]<120 && data[i+3]>150)
        hash = (Math.imul(hash,31) + i) | 0;
    return hash;
  })()`);
  const initialStatus = await statusInk();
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
  if (initialStatus !== null) {
    assert.notEqual(initialStatus, 0, "Notepad status bar has no text");
    await poll("Notepad caret position update", async () => {
      await reportExit();
      const current = await statusInk();
      return current && current !== initialStatus;
    });
  }
  console.log("Notepad editor accepted input", { path, text, before, after });
  return mode;
}

// The first client frames can be black and white horizontal bands, followed
// by an empty rounded panel. Wait for several rows with glyph-like detail
// before sending input. The typing and deletion checks remain independent.
export function hasPackagedContent(pixels, width) {
  if (!Number.isInteger(width) || width <= 0 || pixels.length % width) return false;
  let detailed = 0;
  for (let row = 0; row < pixels.length; row += width) {
    let edges = 0;
    for (let x = 1; x < width; ++x) {
      if (Math.abs(pixels[row + x] - pixels[row + x - 1]) >= 45 && ++edges === 6) {
        if (++detailed === 4) return true;
        break;
      }
    }
  }
  return false;
}

async function checkPackagedEditor(path, {call, evaluate, poll, reportExit, startup}) {
  const artifacts = process.env.EXECUTE_TEST_NOTEPAD_SCREENSHOTS;
  if (artifacts) await mkdir(artifacts, {recursive: true});
  const save = async (name, frame) => {
    if (artifacts) await writeFile(join(artifacts, name + ".png"), Buffer.from(frame.data, "base64"));
  };
  const findClient = () => poll("visible packaged Notepad client", async () => {
    await reportExit();
    return evaluate(`(() => {
      const clients = Array.from(document.querySelectorAll(".execute-window > canvas"))
        .filter(canvas => {
          const title = canvas.closest(".execute-window").querySelector(".execute-title")?.textContent;
          const box = canvas.getBoundingClientRect();
          return /Notepad/i.test(title) && canvas.checkVisibility() &&
            box.left >= 0 && box.top >= 0 && box.width >= 300 && box.height >= 240;
        });
      if (clients.length !== 1) return null;
      window.notepadEditor = clients[0];
      const box = clients[0].getBoundingClientRect();
      return {x: Math.ceil(box.left), y: Math.ceil(box.top)};
    })()`);
  });
  const rect = await findClient().catch(async error => {
    if (artifacts) await save("desktop", await call("Page.captureScreenshot", {format: "png"}));
    throw error;
  });
  startup?.mark("client");
  const point = {x: rect.x + 52, y: rect.y + 185};

  // Capture the compositor output, including the XAML island and translucent
  // input children. The main canvas backing store alone misses those layers.
  const clip = {x: rect.x + 6, y: rect.y + 40, width: 285, height: 168, scale: 1};
  const snapshot = async (loading=false, region=clip) => {
    await reportExit();
    const visible = await evaluate(`(() => {
      const canvas = window.notepadEditor;
      if (!canvas?.isConnected || !canvas.checkVisibility()) return false;
      const box = canvas.getBoundingClientRect();
      return Math.ceil(box.left) === ${rect.x} && Math.ceil(box.top) === ${rect.y};
    })()`);
    if (!visible) {
      // Process teardown may remove the canvas before delivering processClosed.
      await sleep(250);
      await reportExit();
      if (loading) {
        Object.assign(rect,await findClient());
        Object.assign(point,{x:rect.x+52,y:rect.y+185});
        Object.assign(clip,{x:rect.x+6,y:rect.y+40});
        return null;
      }
      assert.fail("Packaged editor moved or closed during input verification");
    }
    const {data} = await call("Page.captureScreenshot", {format: "png", clip: region});
    const reply = await call("Runtime.evaluate", {awaitPromise: true, returnByValue: true,
      expression: `(async () => {
        const img = new Image();
        img.src = 'data:image/png;base64,${data}';
        await img.decode();
        const canvas = document.createElement('canvas');
        canvas.width = ${region.width};
        canvas.height = ${region.height};
        const ctx = canvas.getContext('2d');
        ctx.drawImage(img, 0, 0, canvas.width, canvas.height);
        const rgba = ctx.getImageData(0, 0, canvas.width, canvas.height).data;
        const luminance = [];
        for (let i=0; i<rgba.length; i+=4)
          luminance.push((rgba[i]+2*rgba[i+1]+rgba[i+2])>>2);
        return luminance;
      })()`});
    if (reply.exceptionDetails) throw Error("Cannot decode packaged editor screenshot");
    return {data, pixels: reply.result.value};
  };
  function difference({pixels: before}, {pixels: after}) {
    let count = 0, left = clip.width, top = clip.height, right = -1, bottom = -1;
    for (let i=0; i<before.length; ++i) {
      if (Math.abs(before[i]-after[i]) < 45) continue;
      const x = i % clip.width, y = Math.floor(i / clip.width);
      ++count;
      left = Math.min(left, x);
      right = Math.max(right, x);
      top = Math.min(top, y);
      bottom = Math.max(bottom, y);
    }
    return {count, width: right-left+1, height: bottom-top+1};
  }
  const press = async (key, code, windowsVirtualKeyCode, text) => {
    for (const type of ["keyDown", "keyUp"])
      await call("Input.dispatchKeyEvent", {type, key, code, windowsVirtualKeyCode,
        ...(type === "keyDown" && text ? {text} : {})});
  };
  const text = "execute42";
  let waiting, captureAt=0;
  try {
    await poll("packaged Notepad client paints its content", async () => {
      waiting = await snapshot(true);
      if (!waiting) return false;
      if (artifacts && Date.now()>=captureAt) {
        captureAt=Date.now()+10000;
        await save("desktop",await call("Page.captureScreenshot",{format:"png"}));
      }
      if (!hasPackagedContent(waiting.pixels, clip.width)) return false;
      // WinUI can publish the toolbar before the first tab and status frame.
      const tab = await snapshot(true, {...clip, y: rect.y, height: 40});
      return tab && hasPackagedContent(tab.pixels, clip.width);
    });
  } finally {
    if (waiting) await save("client", waiting);
  }
  const checkChrome = async () => assert.ok(await evaluate(`(() => {
    const client = window.notepadEditor;
    const box = client.getBoundingClientRect();
    const frame = client.closest(".execute-window");
    const icon = frame.querySelector(".execute-app-icon").getBoundingClientRect();
    const controls = [...frame.querySelectorAll(".execute-caption [data-control]:not([hidden])")];
    const islands = [...frame.querySelectorAll(".execute-child canvas")].filter(c=>c.checkVisibility())
      .map(c=>c.getBoundingClientRect());
    const strip = islands.find(r=>r.left>box.left && r.top<box.top+16 && r.width>=200);
    const toolbar = islands.find(r=>r.width===box.width && r.top>box.top && r.top<box.top+60);
    return strip && toolbar && strip.height===32 && strip.top>=box.top+8 &&
      strip.bottom===toolbar.top && Math.abs(box.top-frame.getBoundingClientRect().top)<=1 &&
      icon.width>0 && icon.top>=box.top && icon.bottom<=box.top+40 &&
      controls.length===3 && controls.every(button=>{
        const r=button.getBoundingClientRect();
        return r.top>=box.top && r.bottom<=box.top+40 &&
          button.contains(document.elementFromPoint(r.left+r.width/2,r.top+r.height/2));
      });
  })()`), "WinUI caption controls must share the tab row and be clickable");
  startup?.mark("display");
  await checkChrome();
  assert.ok(await evaluate(`window.notepadEditor.parentElement.contains(
    document.elementFromPoint(${point.x}, ${point.y}))`), "Packaged editor client is occluded");
  for (const type of ["mousePressed", "mouseReleased"])
    await call("Input.dispatchMouseEvent", {type, button: "left", clickCount: 1, ...point});
  // Require a settled compositor first and allow one blinking caret during
  // the test. A repaint, title change, or moving cursor cannot explain a
  // line of glyphs that disappears after deleting precisely the typed text.
  // Exclude the toolbar. Its hover/format state is independent of the text.
  clip.y+=40;
  clip.height-=40;
  let previous = await snapshot();
  const before = await poll("settled packaged editor pixels", async () => {
    const current = await snapshot();
    const {count} = difference(previous, current);
    previous = current;
    return count <= 45 && current;
  });
  await save("before", before);
  const footer = {...clip, height: 20,
    y: await evaluate("Math.floor(window.notepadEditor.getBoundingClientRect().bottom)-25")};
  const tab = {...clip, x:rect.x+52, y:rect.y+9, width:125, height:20};
  const margin = await snapshot(false,{...clip,x:rect.x+8,y:rect.y+8,width:12,height:12});
  assert.ok(margin.pixels.some(v=>v>0), "DWM tab strip is solid black");
  const initialTab = await snapshot(false, tab);
  const initialFooter = await poll("packaged Notepad status text", async () => {
    const frame = await snapshot(false, footer);
    return hasPackagedContent(frame.pixels,footer.width) && frame;
  });
  const gpuCounts = () => evaluate(`window.framesGPU && ({
    glyphs:window.framesGPU["Execute glyph mask"] || 0,
    reads:window.framesGPU.readbacks
  })`);
  const caretX = () => evaluate(`(() => {
    const bar = window.notepadEditor.parentElement.querySelector(".execute-caret > div");
    if (!bar || getComputedStyle(bar).visibility !== "visible") return null;
    const r = bar.getBoundingClientRect();
    const c = window.notepadEditor.getBoundingClientRect();
    return r.height>0 && r.top>=c.top+73 && r.bottom<c.bottom-32 ? r.left-c.left : null;
  })()`);
  const initialCaret = await poll("visible RichEdit insertion point", caretX);
  startup?.mark("keys");
  const gpuBefore = await gpuCounts();
  const chromeChanges = async () => ({
    tab:difference(initialTab,await snapshot(false,tab)).count,
    footer:difference(initialFooter,await snapshot(false,footer)).count,
  });
  for (const key of text) {
    const upper = key.toUpperCase();
    await press(key, /[a-z]/.test(key) ? "Key"+upper : "Digit"+key, upper.charCodeAt(0), key);
  }
  let afterFrame;
  let after;
  try {
    after = await poll("composed packaged editor text", async () => {
      afterFrame = await snapshot();
      const change = difference(before, afterFrame);
      return change.count >= 100 && change.width >= 35 && change.width <= 200 &&
        change.height >= 6 && change.height <= 30 && change;
    });
  } catch (error) {
    if (artifacts) await save("desktop", await call("Page.captureScreenshot", {format: "png"}));
    throw error;
  } finally {
    if (afterFrame) await save("typed", afterFrame);
  }
  startup?.mark("typed");
  await poll("RichEdit caret advances past typed glyphs", async () => (await caretX())>initialCaret+35);
  if (gpuBefore) {
    const gpuAfter = await gpuCounts();
    assert.ok(gpuAfter.glyphs>gpuBefore.glyphs && gpuAfter.reads>gpuBefore.reads,
      "Editor input must submit a glyph mask and read the blended tile back");
  }
  const changed = await poll("packaged tab and status update", async () => {
    const delta = await chromeChanges();
    return delta.tab>=50 && delta.footer>=25 && delta;
  });
  if (startup) return startup.mark("updated");
  if (artifacts) await save("editor", await call("Page.captureScreenshot", {format:"png"}));
  for (let i=0; i<text.length; ++i) await press("Backspace", "Backspace", 8);
  let restoredFrame;
  let restored;
  try {
    restored = await poll("packaged editor restored after deleting marker", async () => {
      restoredFrame = await snapshot();
      const change = difference(before, restoredFrame);
      return change.count <= 45 && change;
    });
  } finally {
    if (restoredFrame) await save("deleted", restoredFrame);
  }
  await poll("RichEdit caret restored", async () => (await caretX())===initialCaret);
  const reset = await poll("packaged tab and status restored", async () => {
    const delta = await chromeChanges();
    return delta.tab<30 && delta.footer<20 && delta;
  });
  if (artifacts) await save("restored", await call("Page.captureScreenshot", {format:"png"}));
  // Exercise the actual resize grip and compare the restored layout with
  // the 690 x 557 desktop reference at 96 DPI.
  const rightTools = async () => {
    const x=await evaluate("Math.floor(window.notepadEditor.getBoundingClientRect().right)-34");
    return snapshot(false,{...clip,x,y:rect.y+47,width:28,height:21});
  };
  const settings = await rightTools();
  assert.ok(hasPackagedContent(settings.pixels,28),"Settings icon missing before resize");
  const grip = await evaluate(`(() => {
    const c=window.notepadEditor, frame=c.closest(".execute-window");
    const r=frame.querySelector("[data-resize-edge=se]").getBoundingClientRect();
    return {x:r.left+r.width/2,y:r.top+r.height/2,dx:690-frame.offsetWidth,dy:557-frame.offsetHeight};
  })()`);
  for (const type of ["mousePressed","mouseMoved","mouseReleased"]) {
    const move=type!=="mousePressed";
    await call("Input.dispatchMouseEvent",{type,x:grip.x+(move?grip.dx:0),y:grip.y+(move?grip.dy:0),
      buttons:type==="mouseReleased"?0:1,button:"left",clickCount:1});
  }
  await poll("resized packaged editor and status bar", async () => {
    await reportExit();
    const ready = await evaluate(`(() => {
      const c=window.notepadEditor, box=c.getBoundingClientRect();
      return box.width===688 && box.height===555 &&
        [...c.parentElement.querySelectorAll(".execute-child canvas")].some(el=>{
          const r=el.getBoundingClientRect();
          return r.width===box.width && r.bottom===box.bottom && r.height===32;
        });
    })()`);
    if (!ready) return false;
    const bar=await snapshot(false,{...footer,y:rect.y+555-25});
    // HWNDs can already have their final size while the compositor is
    // presenting the previous, clipped toolbar and status surface.
    if (!hasPackagedContent(bar.pixels,footer.width)) return false;
    const tools=await rightTools();
    return difference(settings,tools).count<25 && hasPackagedContent(tools.pixels,28);
  });
  await checkChrome();
  if (artifacts) await save("resized", await call("Page.captureScreenshot", {format:"png",
    clip:{x:rect.x-1,y:rect.y-1,width:690,height:557,scale:1}}));
  console.log("Packaged Notepad editor accepted and deleted input", {path, text, after, changed, restored, reset});
}
