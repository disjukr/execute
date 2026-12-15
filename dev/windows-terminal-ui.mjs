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
      let pixels = "", prefix = "";
      const right = (y * width + width - 1) * 4;
      for (let x = 0; x < width; x++) {
        const i = (y * width + x) * 4;
        if (Math.abs(rgba[i] - rgba[right]) + Math.abs(rgba[i+1] - rgba[right+1]) +
            Math.abs(rgba[i+2] - rgba[right+2]) > 180) {
          pixels += x + ",";
          if (x < 48) prefix += x + ",";
        }
      }
      if (!pixels) continue;
      if (!rows.length || y > rows.at(-1).bottom + 1) rows.push({ top: y, pixels: "", prefix: "", end: 0 });
      const row = rows.at(-1);
      row.bottom = y;
      if (prefix) row.prefix += prefix + ";";
      row.pixels += (y - row.top) + "/" + pixels + ";";
      row.end = Math.max(row.end, Number(pixels.split(",").at(-2)));
    }
    return rows;
  })();
}

async function typeExpression(call, command) {
  const symbols = { ".": ["Period",190], " ": ["Space",32], "/": ["Slash",191], "*": ["Digit8",56,8], "\r": ["Enter",13] };
  for (const text of command + "\r") {
    const upper = text.toUpperCase();
    const [code, vk, modifiers = 0] = symbols[text] ?? [(/\d/.test(text) ? "Digit" : "Key") + upper, upper.charCodeAt(0)];
    const key = { key: text === "\r" ? "Enter" : text, code, modifiers, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk };
    await call("Input.dispatchKeyEvent", { type: "keyDown", ...key, text });
    await call("Input.dispatchKeyEvent", { type: "keyUp", ...key });
  }
}

async function click(call, x, y) {
  const point = {x:Math.round(x), y:Math.round(y)};
  await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
  await call("Input.dispatchMouseEvent", {type:"mousePressed", button:"left", buttons:1, clickCount:1, ...point});
  await call("Input.dispatchMouseEvent", {type:"mouseReleased", button:"left", buttons:0, clickCount:1, ...point});
}

function powerShellPrompt(lines) {
  // PowerShell may print a startup diagnostic in the gap after the
  // banner. Do not time that long line as the short default prompt.
  const prompt = lines.at(-1);
  const initial = lines.length === 3 || (lines.length === 4 && lines[2].end > lines[1].end);
  return initial && lines[2].top - lines[1].bottom > 12 &&
    prompt.end > 40 && prompt.end < lines[1].end && {prompt};
}

export async function checkTerminal({call, evaluate, poll, guestTimeoutMs, url, startup, powerShell, tabs}) {
  const title = powerShell ? "powershell" : "cmd.exe";
  const began = performance.now();
  startup?.mark("start");
  await call("Page.navigate", {url});
  const state = async () => {
    const current = await evaluate(`(() => {
      const error = document.querySelector("header [role=alert], header [role=status]")?.textContent;
      const frame = Array.from(document.querySelectorAll(".execute-window")).find(w =>
        w.clientWidth > 300 && w.textContent.toLowerCase().includes(${JSON.stringify(title)}));
      const r = frame?.querySelector(":scope > canvas")?.getBoundingClientRect();
      return { error, clientCaption: frame?.querySelector(":scope > .execute-caption")?.hidden,
        family: document.querySelector("main")?.dataset.guestPackage,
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
  const rows = async (full = false) => {
    const {rect} = await state();
    if (!rect) return [];
    const clip = {x:Math.max(0,Math.floor(rect.x)),y:Math.max(0,Math.floor(rect.y + 41)),
      width:Math.min(560,Math.floor(rect.width - 32)), height:full ? Math.floor(rect.height - 42) : tabs ? 260 : 180, scale:1};
    const {data} = await call("Page.captureScreenshot", {format:"png",clip});
    const output = await call("Runtime.evaluate", { returnByValue:true, awaitPromise:true,
      expression:"(" + textRows.toString() + ")(" + JSON.stringify(data) + ")" });
    if (output.exceptionDetails) throw Error(output.exceptionDetails.text);
    return output.result.value.filter(row => row.bottom - row.top > 4);
  };
  const screenshot = process.env.EXECUTE_TEST_GUEST_SCREENSHOT;
  try {
    await poll(`${title} prompt`, async () => {
      const lines = await rows();
      if (powerShell) return powerShellPrompt(lines);
      const i = lines.findIndex((row,i) => row.bottom - row.top >= 6 && row.end > 6 && row.end < 60 &&
        lines[i+1]?.end > row.end + 20);
      return i >= 0;
    }, guestTimeoutMs);
    startup?.mark("prompt");
    assert.ok((await state()).clientCaption, "Terminal owns its tab strip and caption");
    const ready = performance.now();
    await click(call, rect.x + rect.width/2, rect.y + rect.height/2);
    await typeExpression(call, powerShell ? "6*7" : "set /a 6*7");
    startup?.mark("sent");
    const hasResult = (lines,i) => {
      // Compare the command and the fresh prompt in this frame. The
      // window can move and its font can settle after the first prompt.
      const command = lines[i-1], number = lines[i], prompt = lines[i+1];
      return command && prompt && number.end > 6 && number.end < 60 &&
        prompt.end > 48 && prompt.prefix && command.prefix === prompt.prefix &&
        command.end > prompt.end + 14;
    };
    await poll("arithmetic result followed by a fresh prompt", async () => {
      const lines = await rows();
      return lines.some((line,i) => hasResult(lines,i) && (powerShell ||
        (i >= 2 && line.pixels === lines[i-2].pixels)));
    }, guestTimeoutMs);
    startup?.mark("result");
    const end = performance.now();
    if (powerShell) {
      // Start with no arguments. Only after the first result is visible,
      // let PowerShell resolve and launch a child by name. Its stdout
      // supplies a reference rendered by the same pseudoconsole.
      await typeExpression(call, "cmd /d /c echo 42");
      const first = await poll("PowerShell result matching the child output and a new prompt", async () => {
        const lines = await rows();
        const i = lines.findIndex((line,i) => i >= 3 && hasResult(lines,i) &&
          line.pixels === lines[i-2].pixels && lines[i-3].prefix === lines[i+1].prefix);
        return i >= 0 && {pixels:lines[i].pixels, prefixOfPrompt:lines[i+1].prefix};
      }, guestTimeoutMs);
      startup?.mark("child");
      if (tabs) {
        // At 96 DPI the first tab is 240px wide. Exercise the XAML tab
        // strip through the same hit testing and input queue as the user.
        const strip = (x) => click(call, rect.x + x, rect.y + 24);
        await strip(270);
        await poll("second PowerShell prompt", async () => powerShellPrompt(await rows()), guestTimeoutMs);
        startup?.mark("secondPrompt");
        await typeExpression(call, "8*9");
        const second = await poll("result in the new tab", async () => {
          const lines = await rows();
          const result = lines.find((line,i) => hasResult(lines,i));
          return result && result.pixels !== first.pixels && result;
        }, guestTimeoutMs);
        await typeExpression(call, "72");
        await poll("second tab rendering 72 twice", async () => {
          const lines = await rows();
          return lines.some((line,i) => i>=2 && hasResult(lines,i) && line.pixels === second.pixels &&
            lines[i-2].pixels === second.pixels);
        }, guestTimeoutMs);
        startup?.mark("secondResult");
        await typeExpression(call, "1..42");
        const scrolled = async () => {
          const lines = await rows(true);
          return lines.length >= 12 && lines.at(-2).pixels === first.pixels &&
            lines.at(-1).prefix === first.prefixOfPrompt &&
            lines.slice(-12,-1).every(row => row.end < 60);
        };
        await poll("PowerShell output scrolled to 42 and a new prompt", scrolled, guestTimeoutMs);
        startup?.mark("scrolled");
        const restored = async () => {
          const lines = await rows();
          return lines.some((line,i) => i>=2 && hasResult(lines,i) && line.pixels === first.pixels &&
            lines[i-2].pixels === first.pixels);
        };
        await strip(104);
        await poll("first terminal restored with its original output", restored, guestTimeoutMs);
        startup?.mark("restored");
        await strip(350);
        await poll("second terminal retained scrolled output", scrolled, guestTimeoutMs);
        await strip(467);
        await poll("closing the second tab restores the first", restored, guestTimeoutMs);
        startup?.mark("closed");
        await typeExpression(call, "9*9");
        await poll("input and rendering after switching back", async () => {
          const lines = await rows();
          return lines.some((line,i) => i>=4 && hasResult(lines,i) && lines[i-2].pixels === first.pixels &&
            lines[i-4].pixels === first.pixels && line.pixels !== first.pixels && line.pixels !== second.pixels);
        }, guestTimeoutMs);
        startup?.mark("restoredResult");
      }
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
