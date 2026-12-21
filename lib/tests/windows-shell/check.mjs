import assert from "node:assert/strict";

export async function checkShellButtons({call, evaluate, until}) {
  const selector = 'document.querySelector("#shell button")';
  const sizes = deviceScaleFactor => call("Emulation.setDeviceMetricsOverride",
    {width:900, height:600, mobile:false, deviceScaleFactor});
  const key = (type, key, code, windowsVirtualKeyCode) =>
    call("Input.dispatchKeyEvent", {type, key, code, windowsVirtualKeyCode});
  const tab = async () => {
    for (const type of ["rawKeyDown", "keyUp"]) await key(type, "Tab", "Tab", 9);
  };
  const media = forced => call("Emulation.setEmulatedMedia", {features:[
    {name:"prefers-reduced-motion", value:"reduce"},
    {name:"forced-colors", value:forced ? "active" : "none"},
  ]});
  // Composite transparent pixels over the same COLOR_BTNFACE background.
  // Canvas pre-multiplies the near-transparent corners on readback.
  async function compare(button, state, focus = false) {
    const diff = await evaluate(`(() => {
      const b = document.querySelectorAll("#shell button")[${button}];
      const c = b.querySelector("canvas");
      const target = document.querySelector("body > canvas").getContext("2d")
        .getImageData(${focus ? 400 : (state - 1) * 80}, 24, 80, 24).data;
      const a = c.getContext("2d").getImageData(0,0,80,24).data;
      let max = 0;
      for (let i=0; i<a.length; i+=4) for (let channel=0; channel<3; channel++) {
        const color = Math.round(240 + (a[i+channel]-240)*a[i+3]/255);
        max = Math.max(max, Math.abs(color-target[i+channel]));
      }
      return [+b.dataset.state, b.matches(":focus-visible"), max];
    })()`);
    assert.deepEqual(diff.slice(0,2), [state, focus]);
    assert.ok(diff[2] <= 2, "Solid/guest channel error " + diff[2] + " for state " + state);
  }
  try {
    await media(false);
    await sizes(1);
    await until(() => evaluate(selector + '?.querySelector("canvas").width === 80'));
    await compare(0, 1);
    await compare(1, 4);
    await compare(2, 5);
    const point = await evaluate(`(() => {
      const rect = ${selector}.getBoundingClientRect();
      return {x:rect.left+10, y:rect.top+10};
    })()`);
    await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
    await compare(0, 2);
    await call("Input.dispatchMouseEvent", {type:"mousePressed", ...point, button:"left", buttons:1, clickCount:1});
    await compare(0, 3);
    await call("Input.dispatchMouseEvent", {type:"mouseReleased", ...point, button:"left", clickCount:1});
    await call("Input.dispatchMouseEvent", {type:"mouseMoved", x:1, y:1});
    await tab();
    assert.equal(await evaluate('document.activeElement.getAttribute("aria-label")'), "Default");
    for (const type of ["rawKeyDown", "keyUp"]) {
      await call("Input.dispatchKeyEvent", {type, key:"Tab", code:"Tab", windowsVirtualKeyCode:9, modifiers:8});
    }
    await compare(0, 1, true);
    await key("rawKeyDown", " ", "Space", 32);
    assert.equal(await evaluate(selector + ".dataset.state"), "3");
    await key("keyUp", " ", "Space", 32);
    assert.equal(await evaluate('document.querySelector("#shell").dataset.clicks'), "2");
    await sizes(1.5);
    await evaluate(selector + '.style.width = "112px"');
    await until(() => evaluate(selector + '.querySelector("canvas").width === 168'));
    assert.equal(await evaluate(selector + '.querySelector("canvas").height'), 36);
    await media(true);
    assert.equal(await evaluate(`getComputedStyle(${selector}.querySelector("canvas")).display`), "none");
    assert.equal(await evaluate(`getComputedStyle(${selector}).outlineStyle`), "dotted");
  } finally {
    await call("Emulation.setEmulatedMedia", {features:[]});
    await call("Emulation.clearDeviceMetricsOverride");
  }
  console.log("Solid/guest button pixels, pointer and keyboard input, DPI and forced colors passed");
}
