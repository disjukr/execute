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
      let pixels = "", prefix = "", colored = 0, run = 0, inkEnd = 0;
      const right = (y * width + width - 1) * 4;
      for (let x = 0; x < width; x++) {
        const i = (y * width + x) * 4;
        if (Math.abs(rgba[i] - rgba[right]) + Math.abs(rgba[i+1] - rgba[right+1]) +
            Math.abs(rgba[i+2] - rgba[right+2]) > 180) {
          pixels += x + ",";
          if (Math.abs(rgba[i+2]-rgba[i]) > 50) colored++;
          if (x < 48) prefix += x + ",";
          // A blinking 1–2 pixel caret after a space must not look
          // like a new glyph to the composition checks.
          if (++run >= 3) inkEnd = x;
        } else run = 0;
      }
      if (!pixels) continue;
      if (!rows.length || y > rows.at(-1).bottom + 1) rows.push({ top: y, pixels: "", prefix: "", end: 0 });
      const row = rows.at(-1);
      row.bottom = y;
      row.inkEnd = Math.max(row.inkEnd || 0, inkEnd);
      row.colored = (row.colored || 0) + colored;
      if (prefix) row.prefix += prefix + ";";
      row.pixels += (y - row.top) + "/" + pixels + ";";
      row.end = Math.max(row.end, Number(pixels.split(",").at(-2)));
    }
    return rows;
  })();
}

async function typeExpression(call, command, enter = true) {
  const symbols = { ".": ["Period",190], " ": ["Space",32], "/": ["Slash",191], "*": ["Digit8",56,8], "\r": ["Enter",13] };
  for (const text of enter ? command + "\r" : command) {
    const upper = text.toUpperCase();
    const [code, vk, modifiers = 0] = symbols[text] ?? [(/\d/.test(text) ? "Digit" : "Key") + upper, upper.charCodeAt(0)];
    const key = { key: text === "\r" ? "Enter" : text, code, modifiers, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk };
    await call("Input.dispatchKeyEvent", { type: "keyDown", ...key, text });
    await call("Input.dispatchKeyEvent", { type: "keyUp", ...key });
  }
}

async function cancelLine(call) {
  const ctrl = {key:"Control", code:"ControlLeft", windowsVirtualKeyCode:17, nativeVirtualKeyCode:17, modifiers:2};
  const key = {key:"c", code:"KeyC", windowsVirtualKeyCode:67, nativeVirtualKeyCode:67, modifiers:2};
  await call("Input.dispatchKeyEvent", {type:"rawKeyDown", ...ctrl});
  await call("Input.dispatchKeyEvent", {type:"keyDown", ...key, text:"\u0003"});
  await call("Input.dispatchKeyEvent", {type:"keyUp", ...key});
  await call("Input.dispatchKeyEvent", {type:"keyUp", ...ctrl, modifiers:0});
}

async function clipboardShortcut(call, letter) {
  const key = (type,key,code,vk,modifiers) => call("Input.dispatchKeyEvent", {
    type,key,code,windowsVirtualKeyCode:vk,nativeVirtualKeyCode:vk,modifiers,
  });
  await key("rawKeyDown","Control","ControlLeft",17,2);
  await key("rawKeyDown","Shift","ShiftLeft",16,10);
  await key("rawKeyDown",letter,"Key"+letter,letter.charCodeAt(0),10);
  await key("keyUp",letter,"Key"+letter,letter.charCodeAt(0),10);
  await key("keyUp","Shift","ShiftLeft",16,2);
  await key("keyUp","Control","ControlLeft",17,0);
}

// Use the guest clipboard through Terminal's selection and shortcuts.
// No access to the browser or host clipboard is needed.
async function checkClipboard(call, poll, rect, rows, captureRows, timeout) {
  const before = await rows(true), result = before.at(-2);
  const point = {x:rect.x + result.end - 5, y:rect.y + 41 + Math.floor((result.top+result.bottom)/2)};
  await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
  for (const clickCount of [1,2]) {
    await call("Input.dispatchMouseEvent", {type:"mousePressed", ...point, button:"left", buttons:1, clickCount});
    await call("Input.dispatchMouseEvent", {type:"mouseReleased", ...point, button:"left", buttons:0, clickCount});
  }
  // Selected cell backgrounds can touch a blinking caret or a glyph in
  // the adjacent row. Sample just the padding above these two digits.
  const padding = {x:Math.floor(rect.x), y:Math.floor(rect.y+41+result.top)-2,
    width:48, height:2, scale:1};
  await poll("double-click selects the result", async () =>
    (await captureRows(padding)).some(line => line.end >= result.end), timeout);
  await clipboardShortcut(call,"C");
  await poll("copy clears the selection", async () =>
    (await rows(true)).at(-2)?.pixels === result.pixels, timeout);
  await typeExpression(call,"echo ",false);
  await clipboardShortcut(call,"V");
  await poll("paste inserts both digits on the command line", async () => {
    const lines = await rows(true);
    return lines.length === before.length && lines.at(-1).end > before.at(-1).end + 54;
  }, timeout);
  await typeExpression(call,"");
  await poll("CMD prints the copied result", async () => {
    const lines = await rows(true);
    return lines.length === before.length+2 && lines.at(-2).pixels === result.pixels &&
      lines.at(-1).prefix === before.at(-1).prefix;
  }, timeout);
}

async function click(call, x, y) {
  const point = {x:Math.round(x), y:Math.round(y)};
  await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
  await call("Input.dispatchMouseEvent", {type:"mousePressed", button:"left", buttons:1, clickCount:1, ...point});
  await call("Input.dispatchMouseEvent", {type:"mouseReleased", button:"left", buttons:0, clickCount:1, ...point});
}

function powerShellPrompt(lines) {
  // A PSReadLine startup diagnostic must not be accepted as a prompt.
  const prompt = lines.at(-1);
  return lines.length === 3 && lines[2].top - lines[1].bottom > 12 &&
    prompt.end > 40 && prompt.end < lines[1].end && {prompt};
}

async function checkCaption(call, evaluate, poll, state, captureRows, timeoutMs) {
  const {rect} = await state();
  const x=rect.x+550, y=rect.y+22;
  // Move by the same amount a user drags, including both intermediate
  // motion and the final coordinates after pointer capture.
  const drag = (type,dx,dy,buttons) => call("Input.dispatchMouseEvent", {
    type, x:x+dx, y:y+dy, button:"left", buttons, clickCount:1,
  });
  await drag("mouseMoved",0,0,0);
  await drag("mousePressed",0,0,1);
  await drag("mouseMoved",16,10,1);
  await drag("mouseReleased",16,10,0);
  const matches = (r,expected) => r && Object.keys(expected).every(k=>r[k]===expected[k]);
  const moved = {...rect,x:rect.x+16,y:rect.y+10};
  await poll("guest caption dragged", async () => matches((await state()).rect,moved), timeoutMs);
  const button = (r,offset) => click(call, r.x+r.width-offset, r.y+22);
  // The desktop changes the canvas size before XAML lays out its buttons.
  // Wait for the guest glyph at the new location before clicking again.
  const hasZoomButton = async r => {
    const marks = await captureRows({x:r.x+r.width-79,y:r.y+5,width:21,height:28,scale:1});
    return marks.some(line => line.top>0 && line.bottom<27 && line.bottom-line.top>=5 && line.end>=12);
  };
  await button(moved,69);
  const max = await poll("guest caption maximized", async () => {
    const {rect} = await state();
    return rect && rect.width>moved.width && await hasZoomButton(rect) && rect;
  }, timeoutMs);
  await button(max,69);
  const restored = async () => matches((await state()).rect,moved) && await hasZoomButton(moved);
  await poll("pre-maximize position",restored,timeoutMs);
  await button(moved,115);
  const task = await poll("minimized Terminal and its taskbar button", async () => {
    if ((await state()).rect) return;
    return evaluate(`(() => {
      const r=document.querySelector(".execute-task")?.getBoundingClientRect();
      return r?.width && {x:r.x+r.width/2,y:r.y+r.height/2};
    })()`);
  }, timeoutMs);
  await click(call,task.x,task.y);
  await poll("restored Terminal at the dragged position",restored,timeoutMs);
  return moved;
}

export async function checkTerminal({call, evaluate, poll, guestTimeoutMs, url, startup, powerShell, tabs, menu, panes}) {
  const title = powerShell ? "powershell" : "cmd.exe";
  const began = performance.now();
  startup?.mark("start");
  await call("Page.navigate", {url});
  const state = async () => {
    const current = await evaluate(`(() => {
      const error = document.querySelector("header [role=alert], header [role=status]")?.textContent;
      const frame = Array.from(document.querySelectorAll(".execute-window")).find(w =>
        w.clientWidth > 300 && (w.textContent.toLowerCase().includes(${JSON.stringify(title)}) ||
          (${!!menu} && w.textContent.toLowerCase().includes("powershell"))));
      const r = frame?.querySelector(":scope > canvas")?.getBoundingClientRect();
      const area = frame?.parentElement.getBoundingClientRect();
      return { error, opening: frame?.getAnimations().some(a => a.id === "window-open"),
        onScreen: r && r.left >= area.left && r.top >= area.top, clientCaption: frame?.querySelector(":scope > .execute-caption")?.hidden,
        family: document.querySelector("main")?.dataset.guestPackage,
        rect: r && {x:r.x, y:r.y, width:r.width, height:r.height} };
    })()`);
    if (current?.error) throw Error(current.error);
    return current;
  };
  const {family} = await poll(`Windows Terminal with a ${title} tab`, async () => {
    const current = await state();
    return current?.rect && current;
  }, guestTimeoutMs);
  startup?.mark("display");
  assert.match(family, /^Microsoft\.WindowsTerminal(?:Preview)?_8wekyb3d8bbwe$/i);
  const captureRows = async clip => {
    const {data} = await call("Page.captureScreenshot", {format:"png",clip});
    const output = await call("Runtime.evaluate", { returnByValue:true, awaitPromise:true,
      expression:"(" + textRows.toString() + ")(" + JSON.stringify(data) + ")" });
    if (output.exceptionDetails) throw Error(output.exceptionDetails.text);
    return output.result.value;
  };
  const rows = async (full = false, profileMenu = false, pane = panes && "right") => {
    const {rect} = await state();
    if (!rect) return [];
    const clip = {x:Math.max(0,Math.floor(rect.x)),y:Math.max(0,Math.floor(rect.y + 41)),
      width:Math.min(560,Math.floor(rect.width - 32)), height:full ? Math.floor(rect.height - 42) : tabs ? 260 : 180, scale:1};
    if (profileMenu) { clip.x=Math.floor(rect.x+295); clip.width=225; }
    if (pane) {
      clip.width = Math.floor(rect.width / 2) - 40;
      if (pane === "right") clip.x = Math.floor(rect.x + rect.width / 2) + 6;
    }
    return (await captureRows(clip)).filter(row => row.bottom - row.top > 4);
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
    const visible = await poll("settled Terminal frame",async () => {
      const current = await state();
      return current.rect && !current.opening && current;
    }, guestTimeoutMs);
    const {rect} = visible;
    assert.ok(visible.clientCaption, "Terminal owns its tab strip and caption");
    assert.ok(visible.onScreen, "Terminal's first column and tab strip are on screen");
    const ready = performance.now();
    const focus = async fraction => {
      await click(call, rect.x + rect.width*fraction, rect.y + rect.height/2);
      if (panes) {
        // A click is queued asynchronously. Wait for XAML to draw the caret
        // at the target prompt before sending a burst of keyboard input.
        const side = fraction < 0.5 ? "left" : "right";
        await poll(`${side} pane has a caret`, async () => {
          const prompt = (await rows(false, false, side)).at(-1);
          return prompt && prompt.bottom - prompt.top >= 16;
        }, guestTimeoutMs);
      }
    };
    const compose = text => call("Input.imeSetComposition", {
      text, selectionStart:text.length, selectionEnd:text.length,
    });
    await focus(panes ? 0.75 : 0.5);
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
    const arithmetic = await poll("arithmetic result followed by a fresh prompt", async () => {
      const lines = await rows();
      return lines.find((line,i) => hasResult(lines,i) && (powerShell ||
        (i >= 2 && line.pixels === lines[i-2].pixels)));
    }, guestTimeoutMs);
    startup?.mark("result");
    const end = performance.now();
    if (panes) {
      const left = () => rows(false, false, "left");
      const matches = (lines, i) => lines.length === i+2 && hasResult(lines,i) &&
        lines[i].pixels === lines[0].pixels;
      const split = async () => {
        const marks = await captureRows({x:Math.floor(rect.x + rect.width / 2)-12,
          y:Math.floor(rect.y + rect.height / 2), width:24, height:32, scale:1});
        return marks.some(r => r.top===0 && r.bottom===31);
      };
      assert.ok(await split(), "the two terminals have a vertical divider");
      assert.equal((await left()).length, 2, "typing in the right pane leaves the left prompt alone");
      const empty = (await rows()).at(-1);
      await compose("가");
      await poll("right pane has inline IME text", async () => {
        const prompt = (await rows()).at(-1);
        return prompt?.prefix === empty.prefix && prompt.end >= empty.end + 10;
      },guestTimeoutMs);
      await focus(0.25);
      await compose("");
      await poll("unfocused pane cleared the composition",async () => {
        const lines = await rows();
        return matches(lines,2) && Math.abs(lines.at(-1).end-empty.end) < 7;
      },guestTimeoutMs);
      await typeExpression(call, "set /a 8*9");
      const first = await poll("72 in the left pane", async () => {
        const lines = await left();
        return matches(lines,2) && lines[2];
      }, guestTimeoutMs);
      assert.ok(matches(await rows(),2), "left input did not affect the right pane");
      startup?.mark("leftResult");
      // Let the console host recall and run the previous command.
      for (const type of ["rawKeyDown", "keyUp"])
        await call("Input.dispatchKeyEvent", {type, key:"ArrowUp", code:"ArrowUp", windowsVirtualKeyCode:38,
          nativeVirtualKeyCode:38});
      await typeExpression(call, "");
      await poll("Up and Enter repeated 72 in the left pane", async () =>
        matches(await left(),4), guestTimeoutMs);
      startup?.mark("history");
      await focus(0.75);
      await typeExpression(call, "exit");
      await poll("remaining pane fills the window after exit", async () => {
        const lines = await left();
        return lines[4]?.pixels === first.pixels && matches(lines,4) &&
          !(await split()) && !(await rows()).length;
      }, guestTimeoutMs);
      await typeExpression(call, "set /a 8*9");
      await poll("resized pane accepts input", async () => matches(await left(),6), guestTimeoutMs);
      startup?.mark("resizedResult");
    }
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
    if (menu) {
      const moved = await checkCaption(call, evaluate, poll, state, captureRows, guestTimeoutMs);
      startup?.mark("frameRestored");
      // The chevron is an animated XAML shape. A missing Offset leaves
      // only a clipped dot in the top left corner of its 12 px viewport.
      await poll("centered profile chevron", async () => {
        const marks = await captureRows({x:moved.x+293,y:moved.y+18,width:12,height:12,scale:1});
        return marks.some(r => r.top>=2 && r.bottom<11 && r.bottom-r.top>=3 && r.end>=8);
      },guestTimeoutMs);
      await click(call,moved.x+301,moved.y+24);
      startup?.mark("menuClick");
      await poll("visible profile menu",async () => {
        // Read a vertical slice through the labels, away from console output.
        const lines = await rows(false, true);
        return lines.length>=3 && lines[0].top<22 && lines[2].top-lines[0].top>48;
      },guestTimeoutMs);
      startup?.mark("menu");
      await click(call,moved.x+365,moved.y+61);
      await poll("PowerShell opened from the profile menu",async () =>
        powerShellPrompt(await rows()),guestTimeoutMs);
      startup?.mark("profilePrompt");
      // WinUI queries BitmapIcon.ShowAsMonochrome before it copies the
      // PowerShell profile's multicolor icon from the menu to the tab.
      const icon = await captureRows({x:moved.x+254,y:moved.y+14,width:21,height:21,scale:1});
      assert.ok(icon.some(r => r.colored>30), "PowerShell tab keeps its icon colors");
      await typeExpression(call, "8*9");
      const result = await poll("calculation in the selected profile",async () => {
        const lines=await rows();
        return lines.find((line,i)=>hasResult(lines,i));
      },guestTimeoutMs);
      await typeExpression(call, "72");
      await poll("selected profile result matches 72",async () => {
        const lines=await rows();
        return lines.some((line,i)=>i>=2 && hasResult(lines,i) && line.pixels===result.pixels &&
          lines[i-2].pixels===result.pixels);
      },guestTimeoutMs);
      startup?.mark("profileResult");
    }
    if (!panes && !tabs && !menu) {
      // Exercise Chrome's real composition events. Compare the rendered output
      // with a separate direct commit, including a supplementary character.
      const insert = text => call("Input.insertText", {text});
      // CMD can echo two replacement glyphs while the command itself
      // still sees the intact surrogate pair. Align the rightmost glyph
      // against the command output independently of the prompt's width.
      const lastGlyph = row => row.pixels.split(";").map(line =>
        line.split("/")[1]?.split(",").map(Number)
          .filter(x => x > row.end - 13).map(x => row.end - x).join(",")
      ).filter(Boolean).join(";");
      const echo = async (composeText) => {
        const before = await rows(true);
        await insert("echo ");
        if (composeText) {
          // Watch the live TSF preview, including its dashed underline.
          // A failed EndDraw can blank the viewport until the next commit.
          const prompt = (label,ready) => poll(label, async () => {
            const lines=await rows(true), line=lines.at(-1);
            return lines.length===before.length && line?.prefix===before.at(-1).prefix &&
              ready(line) && line;
          },guestTimeoutMs);
          // PowerShell leaves a space after '>'. Require the fourth
          // letter in both shells before sending composition updates.
          const echoStart=before.at(-1).inkEnd+(powerShell ? 9 : 0);
          const initial=await prompt("echo before composition",line=>line.inkEnd>=echoStart+28);
          await compose("ㄷ");
          const first=await prompt("visible Korean preedit",line=>line.inkEnd>=initial.inkEnd+10);
          await compose("");
          await prompt("cancelled preedit disappears",line=>line.inkEnd===initial.inkEnd);
          await compose("ㅎ");
          await compose("하");
          await prompt("replacement syllable in the same cells",line=>
            Math.abs(line.inkEnd-first.inkEnd)<=3 && line.pixels!==first.pixels);
          await insert("한");
          await compose("그");
          await insert("글");
          await insert("😀");
        } else await insert("한글😀");
        await typeExpression(call, "");
        return poll("Unicode echo and a fresh prompt", async () => {
          const lines = await rows(true), output = lines.at(-2);
          if (lines.length !== before.length+2 || lines.at(-1).prefix !== before.at(-1).prefix ||
              output.end <= 40 || output.end >= 68) return;
          assert.equal(lastGlyph(lines.at(-3)),lastGlyph(output),"input and output show the same emoji");
          return output.pixels;
        }, guestTimeoutMs);
      };
      const composed = await echo(true);
      assert.equal(await echo(false), composed, "only committed text reaches the shell");
      startup?.mark("composition");
      const before = await rows(true);
      await typeExpression(call, "123", false);
      await cancelLine(call);
      await poll("Ctrl+C cancels the pending input", async () => {
        const lines = await rows(true);
        return lines.length === before.length+1 && lines.at(-1).prefix === before.at(-1).prefix &&
          lines.at(-2).end > lines.at(-1).end+14;
      }, guestTimeoutMs);
      await typeExpression(call, powerShell ? "6*7" : "set /a 6*7");
      await poll("the shell accepts a new expression after Ctrl+C", async () => {
        const lines = await rows(true);
        return lines.length === before.length+3 && hasResult(lines, lines.length-2) &&
          lines.at(-2).pixels === arithmetic.pixels;
      }, guestTimeoutMs);
      startup?.mark("cancel");
      if (!powerShell) {
        await checkClipboard(call,poll,rect,rows,captureRows,guestTimeoutMs);
        startup?.mark("clipboard");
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
  if (!powerShell && !menu && !panes && !tabs) {
    await typeExpression(call,"exit");
    await poll("last shell and Terminal exit cleanly", async () => {
      const result = await evaluate(`(() => ({
        alert: document.querySelector("header [role=alert]")?.innerText,
        status: document.querySelector("header [role=status]")?.innerText,
        task: !!document.querySelector(".execute-task"),
        visible: [...document.querySelectorAll(".execute-window")].some(w=>w.offsetWidth),
      }))()`);
      if (result.alert) throw Error(result.alert);
      return !result.task && !result.visible && result.status==="Guest exited with code 0.";
    },guestTimeoutMs);
    startup?.mark("exit");
  }
}
