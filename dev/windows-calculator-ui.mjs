// SPDX-License-Identifier: MIT
import { writeFile } from "node:fs/promises";
import { setTimeout as sleep } from "node:timers/promises";

// The packaged standard view starts at 320 x 500 logical pixels. Read the
// result line independently of the expression shown above it.
export async function checkCalculator({ call, evaluate, poll, guestTimeoutMs }) {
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
    return { x: rect.x, y: rect.y, width: rect.width, height: rect.height, ready,
      ink: ink.length > 100 && ink.length < 3000 ? ink : null };
  })()`);
  const path = process.env.EXECUTE_TEST_GUEST_SCREENSHOT;
  const capture = async () => {
    if (!path) return;
    const screenshot = await call("Page.captureScreenshot", { format: "png" });
    await writeFile(path, Buffer.from(screenshot.data, "base64"));
  };
  const view = await poll("Calculator display", async () => {
    const f = await frame();
    return f?.ready && f.ink && f;
  }, guestTimeoutMs);
  const click = async (x, y) => {
    for (const type of ["mouseMoved", "mousePressed", "mouseReleased"])
      await call("Input.dispatchMouseEvent", { type, button: "left", clickCount: 1,
        x: view.x + x * view.width / 320, y: view.y + y * view.height / 500 });
    await sleep(1800);
  };
  // Activating the window changes the background under antialiased edges.
  const same = (a, b) => {
    const mask = new Set(a);
    const overlap = b.filter(i => mask.has(i)).length;
    return 2 * overlap / (a.length + b.length) > 0.97;
  };
  const display = async (label, matches) => {
    console.log("Waiting for Calculator display", label);
    // Leave the pressed key before sampling the resting state of the window.
    await call("Input.dispatchMouseEvent", { type: "mouseMoved",
      x: view.x + view.width / 2, y: view.y + 60 });
    return poll(label, async () => {
      const ink = (await frame())?.ink;
      return ink && matches(ink) && ink;
    }, Math.min(guestTimeoutMs, 60_000)).finally(capture);
  };

  // Compare completed entries. The guest may coalesce consecutive paints.
  const span = ink => {
    const xs = ink.map(i => i % 320);
    return Math.max(...xs) - Math.min(...xs) + 1;
  };
  await click(43, 375); // 4
  await click(121, 423); // 2
  const expected = await display("42", ink => span(ink) > 40 && span(ink) < 55);
  await click(199, 226); // C
  await click(199, 375); // 6
  await click(277, 325); // multiply
  await click(43, 325); // 7
  await display("single operand", ink => span(ink) < 30 && !same(ink, view.ink));
  await click(277, 473); // equals
  await display("6 × 7 matches 42", ink => same(ink, expected));
  console.log("Guest Calculator UI passed (6 × 7 matched typed 42)");
}
