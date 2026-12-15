// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { writeFile } from "node:fs/promises";

// Sample the composited pixels, including child HWNDs and DComp surfaces.
// Compare an arithmetic result with the same number printed separately
// by the guest. Both must appear between distinct command prompts.
function textRows(data) {
  return (async () => {
    const image = new Image();
    image.src = "data:image/png;base64," + data;
    await image.decode();
    const { width, height } = image;
    const canvas = document.createElement("canvas");
    canvas.width = width;
    canvas.height = height;
    const ctx = canvas.getContext("2d");
    ctx.drawImage(image, 0, 0);
    const rgba = ctx.getImageData(0, 0, width, height).data;
    const rows = [];
    for (let y = 0; y < height; y++) {
      let pixels = "";
      const right = (y * width + width - 1) * 4;
      for (let x = 0; x < width; x++) {
        const i = (y * width + x) * 4;
        if (Math.abs(rgba[i] - rgba[right]) + Math.abs(rgba[i+1] - rgba[right+1]) +
            Math.abs(rgba[i+2] - rgba[right+2]) > 180) pixels += x + ",";
      }
      if (!pixels) continue;
      if (!rows.length || y > rows.at(-1).bottom + 3) rows.push({ top: y, pixels: "", end: 0 });
      const row = rows.at(-1);
      row.bottom = y;
      row.pixels += (y - row.top) + "/" + pixels + ";";
      row.end = Math.max(row.end, Number(pixels.split(",").at(-2)));
    }
    return rows;
  })();
}

async function typeExpression(call, command) {
  const symbols = { " ": ["Space",32], "/": ["Slash",191], "*": ["Digit8",56,8], "\r": ["Enter",13] };
  for (const text of command + "\r") {
    const upper = text.toUpperCase();
    const [code, vk, modifiers = 0] = symbols[text] ?? [(/\d/.test(text) ? "Digit" : "Key") + upper, upper.charCodeAt(0)];
    const key = { key: text === "\r" ? "Enter" : text, code, modifiers, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk };
    await call("Input.dispatchKeyEvent", { type: "keyDown", ...key, text });
    await call("Input.dispatchKeyEvent", { type: "keyUp", ...key });
  }
}

export async function checkTerminal({call, evaluate, poll, guestTimeoutMs, url, startup, powerShell}) {
  const title = powerShell ? "powershell" : "cmd.exe";
  const began = performance.now();
  startup?.mark("start");
  await call("Page.navigate", {url});
  const state = async () => {
    const current = await evaluate(`(() => {
      const error = document.querySelector("header [role=alert], header [role=status]")?.textContent;
      const frame = Array.from(document.querySelectorAll(".execute-window")).find(w =>
        w.clientWidth > 300 && w.textContent.toLowerCase().includes(${JSON.stringify(title)}));
      const r = frame?.getBoundingClientRect();
      return { error, family: document.querySelector("main")?.dataset.guestPackage,
        rect: r && {x:r.x, y:r.y, width:r.width, height:r.height} };
    })()`);
    if (current?.error) throw Error(current.error);
    return current;
  };
  const {family,rect} = await poll(`Windows Terminal with a ${title} tab`, async () => {
    const current = await state();
    return current?.rect && current;
  }, guestTimeoutMs);
  startup?.mark("display");
  assert.match(family, /^Microsoft\.WindowsTerminal(?:Preview)?_8wekyb3d8bbwe$/i);
  const rows = async () => {
    const {rect} = await state();
    if (!rect) return [];
    const clip = {x:Math.max(0,Math.floor(rect.x)),y:Math.max(0,Math.floor(rect.y + 70)),
      width:Math.min(560,Math.floor(rect.width - 32)), height:180, scale:1};
    const {data} = await call("Page.captureScreenshot", {format:"png",clip});
    const output = await call("Runtime.evaluate", { returnByValue:true, awaitPromise:true,
      expression:"(" + textRows.toString() + ")(" + JSON.stringify(data) + ")" });
    if (output.exceptionDetails) throw Error(output.exceptionDetails.text);
    return output.result.value.filter(row => row.bottom - row.top > 4);
  };
  const screenshot = process.env.EXECUTE_TEST_GUEST_SCREENSHOT;
  try {
    const initial = await poll(`${title} prompt`, async () => {
      const lines = await rows();
      if (powerShell) {
        // With the default Windows PowerShell profile the first two rows
        // are the banner. A blank row separates the prompt from the banner.
        const prompt = lines.at(-1);
        return lines.length >= 3 && prompt.top - lines.at(-2).bottom > 12 &&
          prompt.end > 40 && {prompt};
      }
      const i = lines.findIndex((row,i) => row.bottom - row.top >= 6 && row.end > 6 && row.end < 60 &&
        lines[i+1]?.end > row.end + 20);
      return i >= 0 && {reference: lines[i], prompt: lines[i+1]};
    }, guestTimeoutMs);
    startup?.mark("prompt");
    const ready = performance.now();
    const point = {x:Math.round(rect.x + rect.width/2), y:Math.round(rect.y + rect.height/2)};
    for (const type of ["mouseMoved","mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent", {type, button:"left", clickCount:1, ...point});
    await typeExpression(call, powerShell ? "6*7" : "set /a 6*7");
    startup?.mark("sent");
    const hasResult = (lines,i) => {
      const number = lines[i], prompt = lines[i+1];
      return i >= 1 && prompt && number.end > 6 && number.end < 60 &&
        number.top > initial.prompt.bottom && Math.abs(prompt.end - initial.prompt.end) <= 12 &&
        lines[i-1].end > prompt.end + 14;
    };
    await poll("arithmetic result followed by a fresh prompt", async () => {
      const lines = await rows();
      return lines.some((line,i) => hasResult(lines,i) && (powerShell ||
        (i >= 2 && line.pixels === lines[i-2].pixels &&
          Math.abs(line.end - initial.reference.end) <= 2)));
    }, guestTimeoutMs);
    startup?.mark("result");
    const end = performance.now();
    if (powerShell) {
      // Start with no arguments. Only after the first result is visible,
      // let PowerShell resolve and launch a child by name. Its stdout
      // supplies a reference rendered by the same pseudoconsole.
      await typeExpression(call, "cmd /d /c echo 42");
      await poll("PowerShell result matching the child output and a new prompt", async () => {
        const lines = await rows();
        return lines.some((line,i) => i >= 2 && hasResult(lines,i) &&
          line.pixels === lines[i-2].pixels && lines[i-2].top > initial.prompt.bottom);
      }, guestTimeoutMs);
      startup?.mark("child");
    }
    const frames = await evaluate("window.framesGPU");
    assert.deepEqual(frames.errors, []);
    assert.ok(frames["Execute glyph mask"] && frames["Execute D2D bitmap"], "Terminal WebGPU text and backgrounds");
    console.log("Terminal keyboard arithmetic passed", JSON.stringify({promptMs: Math.round(ready-began),
      commandMs: Math.round(end-ready), glyphs:frames["Execute glyph mask"], bitmaps:frames["Execute D2D bitmap"],
      uploaded:frames.uploads, readbacks:frames.readbacks}));
  } finally {
    if (screenshot) {
      const {data} = await call("Page.captureScreenshot", {format:"png"});
      await writeFile(screenshot,Buffer.from(data,"base64"));
    }
  }
}
