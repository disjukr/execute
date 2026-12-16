// SPDX-License-Identifier: GPL-2.0-or-later
// Run as a DevTools snippet with one fullscreen D3D9 game visible.
(async () => {
  const visible = canvas => canvas.isConnected && canvas.clientWidth && canvas.clientHeight;
  const games = [...document.querySelectorAll(".execute-window[data-fullscreen] > canvas")].filter(visible);
  if (games.length !== 1 || document.hidden) throw Error("Keep one fullscreen game visible");
  const [canvas] = games;
  const ctx = canvas.getContext("2d");
  if (!ctx || Object.hasOwn(ctx, "drawImage")) throw Error("Canvas unavailable or already being measured");

  const draw = ctx.drawImage;
  let frames = 0, interrupted = false;
  function count(image) {
    const result = Reflect.apply(draw, this, arguments);
    // publishLegacy9 copies one bitmap per delivered frame.
    if (image instanceof ImageBitmap && this.globalCompositeOperation === "copy") frames++;
    return result;
  }
  function interrupt() { interrupted = true; }
  const start = performance.now();
  ctx.drawImage = count;
  document.addEventListener("visibilitychange", interrupt);
  try {
    await new Promise(resolve => setTimeout(resolve, 15000));
    const seconds = (performance.now() - start) / 1000;
    if (interrupted || !visible(canvas) || ctx.drawImage !== count)
      throw Error("Measurement interrupted. Keep the same game visible for 15 seconds");
    const sample = { frames, seconds, fps: frames / seconds, width: canvas.width, height: canvas.height };
    console.table([sample]);
    return sample;
  } finally {
    document.removeEventListener("visibilitychange", interrupt);
    if (ctx.drawImage === count) delete ctx.drawImage;
  }
})();
