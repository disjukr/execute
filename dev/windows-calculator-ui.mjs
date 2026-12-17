// SPDX-License-Identifier: MIT
import { writeFile } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";

// The packaged standard view starts at 320 x 500 logical pixels. Read the
// result line independently of the expression shown above it.
export async function checkCalculator({ call, evaluate, poll, guestTimeoutMs, startup }) {
  const start = performance.now();
  const frame = () => evaluate(`(() => {
    const canvas = [...document.querySelectorAll("canvas")].find(c =>
      c.width === 320 && c.height === 500 && c.getBoundingClientRect().width);
    if (!canvas) return;
    const ctx = canvas.getContext("2d");
    const { data } = ctx.getImageData(0, 110, 320, 48);
    const ink = [];
    for (let i = 0; i < data.length; i += 4)
      if (data[i+3] > 128 && data[i] < 128) ink.push(i / 4);
    const rect = canvas.getBoundingClientRect();
    const ready = ctx.getImageData(16, 6, 20, 20).data.some((v,i) => i % 4 === 0 && v < 150);
    const labels = [[43,375], [121,423], [199,375], [43,325]].every(([x,y]) => {
      const pixels = ctx.getImageData(x-10,y-12,20,24).data;
      let dark = 0;
      for (let i = 0; i < pixels.length; i += 4)
        if (pixels[i+3] > 128 && pixels[i] < 128) dark++;
      return dark > 10;
    });
    return { labels, x: rect.x, y: rect.y, width: rect.width, height: rect.height, ready,
      ink: ink.length > 100 && ink.length < 3000 ? ink : null };
  })()`);
  const path = process.env.EXECUTE_TEST_GUEST_SCREENSHOT;
  const capture = async () => {
    if (!path) return;
    const screenshot = await call("Page.captureScreenshot", { format: "png" });
    await writeFile(path, Buffer.from(screenshot.data, "base64"));
  };
  const view = await poll("Calculator display", async () => {
    const error = await evaluate('document.querySelector("[role=alert]")?.textContent');
    if (error) throw Error(error);
    const f = await frame();
    return f?.ready && f.ink && f;
  }, guestTimeoutMs);
  startup?.mark("display");
  const click = async (x, y) => {
    for (const type of ["mouseMoved", "mousePressed", "mouseReleased"])
      await call("Input.dispatchMouseEvent", { type, button: "left", clickCount: 1,
        x: view.x + x * view.width / 320, y: view.y + y * view.height / 500 });
    await sleep(250);
  };
  // Activating the window changes the background under antialiased edges.
  const same = (a, b) => {
    const mask = new Set(a);
    const overlap = b.filter(i => mask.has(i)).length;
    return 2 * overlap / (a.length + b.length) > 0.97;
  };
  const display = async (label, matches) => {
    console.log("Waiting for Calculator display", label);
    return poll(label, async () => {
      const ink = (await frame())?.ink;
      return ink && Math.max(...ink.map(i => i % 320)) >= 298 && matches(ink) && ink;
    }, Math.min(guestTimeoutMs, 60_000)).finally(capture);
  };

  console.log("Calculator first display (ms)", Math.round(performance.now() - start));
  // Compare the actual glyph and selected mode in the guest canvas. A
  // working hit target alone doesn't imply that ShapeVisual was painted.
  const navigation = () => evaluate(`(() => {
    const c = document.querySelector(".execute-window[data-application-frame] canvas");
    if (!c) return;
    const ctx = c.getContext("2d");
    const icon = ctx.getImageData(16, 48, 16, 16).data;
    let bars = 0, previous = false;
    for (let y = 0; y < 16; y++) {
      let dark = 0;
      for (let x = 0; x < 16; x++) {
        const i = (y*16+x)*4;
        if (icon[i] < 130 && icon[i+3] >= 65) dark++;
      }
      if (dark >= 10 && !previous) bars++;
      previous = dark >= 10;
    }
    const marker = ctx.getImageData(5, 136, 1, 1).data;
    const gear = ctx.getImageData(16, 468, 16, 16).data;
    const gap = ctx.getImageData(34, 468, 11, 24).data;
    const settings = gear.some((v,i) => i%4 === 0 && v < 160 && gear[i+3] > 128) &&
      gap.every(v => v > 225);
    // The gap between the currency icon and its text covers the digit 4.
    const background = ctx.getImageData(34, 367, 12, 16).data;
    const covered = background.every((v,i) => v > 225);
    // Blank space beside Settings crosses the blurred left edge of '='.
    // Compare patches to tolerate rounding and require grain on the flat side.
    const patch = x => ctx.getImageData(x, 470, 8, 8).data.filter((_, i) => i%4 === 0);
    const mean = pixels => pixels.reduce((sum, v) => sum + v, 0) / pixels.length;
    const flat = patch(130), middle = mean(patch(208)), edge = mean(patch(237));
    // The blue key remains visible through the rounded corner of the mask.
    const corner = ctx.getImageData(254, 495, 1, 1).data;
    const acrylic = corner[2] - corner[0] > 100 &&
      mean(flat) > middle + 4 && middle > edge + 8 && edge > 140 &&
      Math.max(...flat) - Math.min(...flat) >= 2;
    return { bars, selected: marker[2]-marker[0] > 100, covered, settings, acrylic };
  })()`);
  await poll("three menu bars", async () => (await navigation())?.bars === 3, 15000);
  startup?.mark("click");
  await click(24, 56);
  await poll("Calculator navigation pane", async () => {
    const state = await navigation();
    return state?.selected && state.covered && state.settings && state.acrylic;
  }, 20000).finally(capture);
  startup?.mark("menu");
  // The menu pixels can arrive before the first GPU acrylic submission.
  // Keep the visual timing independent of the separate GPU assertion.
  if (process.env.EXECUTE_TEST_WEBGPU)
    await poll("GPU acrylic submission", () => evaluate('window.framesGPU["Execute acrylic"] > 0'), 5000);
  if (startup) return;
  if (path) {
    const screenshot = await call("Page.captureScreenshot", { format: "png" });
    await writeFile(path + ".menu.png", Buffer.from(screenshot.data, "base64"));
  }
  if (process.env.EXECUTE_TEST_WEBGPU === "loss") {
    await evaluate(`(() => {
      const canvas = document.querySelector(".execute-window[data-application-frame] canvas");
      const ctx = canvas.getContext("2d");
      const draw = ctx.drawImage;
      ctx.drawImage = function(source, ...args) {
        if (source instanceof OffscreenCanvas && source.getContext("2d")) window.canvasRecovered = true;
        return draw.call(this, source, ...args);
      };
      window.compositionDevice.destroy();
    })()`);
    await poll("Canvas repaint after WebGPU device loss", async () =>
      await evaluate("window.canvasRecovered") && (await navigation())?.acrylic, 5000);
    console.log("Canvas recovery passed");
  }
  await click(24, 56);
  await poll("closed navigation pane", async () => {
    const state = await navigation();
    return state?.bars === 3 && !state.selected && (await frame())?.labels;
  }, 20000);
  console.log("Guest Calculator navigation passed");
  const span = ink => {
    const xs = ink.map(i => i % 320);
    return Math.max(...xs) - Math.min(...xs) + 1;
  };
  // The inactive window can have dark pixels across the whole result line.
  // Compare the C-key result to a zero sampled in the same active window.
  const zero = await display("0", ink => span(ink) < 30);
  await click(43, 375); // 4
  await display("4", ink => span(ink) < 30 && !same(ink, zero));
  await click(121, 423); // 2
  const expected = await display("42", ink => span(ink) > 40 && span(ink) < 55);
  await click(199, 226); // C
  await display("clear", ink => same(ink, zero));
  await click(199, 375); // 6
  const six = await display("6", ink => span(ink) < 30 && !same(ink, zero));
  await click(277, 325); // multiply
  await click(43, 325); // 7
  await display("7", ink => span(ink) < 30 && !same(ink, six));
  await click(277, 473); // equals
  await display("6 × 7 matches 42", ink => same(ink, expected));
  await poll("visible number key labels", async () => (await frame())?.labels, 5000);
  console.log("Guest Calculator UI passed (6 × 7 matched typed 42)");

  const root = ".execute-window[data-application-frame]";
  async function button(selector) {
    const point = await poll(selector, () => evaluate(`(() => {
      const r = document.querySelector(${JSON.stringify(selector)})?.getBoundingClientRect();
      if (r?.width && r.height) return { x: r.x + r.width/2, y: r.y + r.height/2 };
    })()`), 5000);
    for (const type of ["mouseMoved", "mousePressed", "mouseReleased"])
      await call("Input.dispatchMouseEvent", { type, button: "left", clickCount: 1, ...point });
    await sleep(350);
  }
  const size = () => evaluate(`(() => {
    const w = document.querySelector("${root}");
    return w && !w.hidden ? w.querySelector("canvas").width : 0;
  })()`);
  await button(root + " [data-control=minimize]");
  await poll("minimized frame", async () => !(await size()), 5000);
  await button(".execute-task");
  await poll("restored frame", async () => await size() === 320, 5000);
  await button(root + " [data-control=maximize]");
  await poll("maximized guest canvas", async () => await size() > 320, 15000);
  // A resized canvas can still contain the stretched 320px frame. Wait for
  // XAML to make room for the history pane to the right of the equals key.
  await poll("wide Calculator layout", () => evaluate(`(() => {
    const c = document.querySelector("${root} canvas");
    if (!c || c.width < 800) return false;
    const row = c.getContext("2d").getImageData(0, c.height-20, c.width, 1).data;
    let last = -1;
    for (let x = 0; x < c.width; x++)
      if (row[x*4+2] - row[x*4] > 100) last = x;
    return last > 320 && last < c.width - 150;
  })()`), 30000);
  await button(root + " [data-control=restore]");
  await poll("restored guest canvas", async () => await size() === 320, 15000);
  await poll("restored result", async () => {
    const f = await frame();
    return f?.labels && f.ink && same(f.ink, expected);
  }, 15000);
  await button(root + " [data-control=close]");
  await poll("closed frame", async () => !(await size()), 15000);
  const outcome = await poll("Calculator process exit", () =>
    evaluate('document.querySelector("header [role=alert], header [role=status]")?.textContent'), 15000);
  if (outcome !== "Guest exited with code 0.") throw Error(outcome);
  console.log("Guest Calculator frame controls passed");
}
