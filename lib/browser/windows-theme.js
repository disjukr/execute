// @ts-check
// GetSysColor defaults from the same light desktop as the controls.
export const systemColors = /** @type {const} */ ({
  COLOR_SCROLLBAR: 0xc8c8c8,
  COLOR_BACKGROUND: 0x000000,
  COLOR_ACTIVECAPTION: 0x99b4d1,
  COLOR_INACTIVECAPTION: 0xbfcddb,
  COLOR_MENU: 0xf0f0f0,
  COLOR_WINDOW: 0xffffff,
  COLOR_WINDOWFRAME: 0x646464,
  COLOR_MENUTEXT: 0x000000,
  COLOR_WINDOWTEXT: 0x000000,
  COLOR_CAPTIONTEXT: 0x000000,
  COLOR_ACTIVEBORDER: 0xb4b4b4,
  COLOR_INACTIVEBORDER: 0xf4f7fc,
  COLOR_APPWORKSPACE: 0xababab,
  COLOR_HIGHLIGHT: 0x0078d7,
  COLOR_HIGHLIGHTTEXT: 0xffffff,
  COLOR_BTNFACE: 0xf0f0f0,
  COLOR_BTNSHADOW: 0xa0a0a0,
  COLOR_GRAYTEXT: 0x6d6d6d,
  COLOR_BTNTEXT: 0x000000,
  COLOR_INACTIVECAPTIONTEXT: 0x000000,
  COLOR_BTNHIGHLIGHT: 0xffffff,
  COLOR_3DDKSHADOW: 0x696969,
  COLOR_3DLIGHT: 0xe3e3e3,
  COLOR_INFOTEXT: 0x000000,
  COLOR_INFOBK: 0xffffe1,
  COLOR_ALTERNATEBTNFACE: 0x000000,
  COLOR_HOTLIGHT: 0x0066cc,
  COLOR_GRADIENTACTIVECAPTION: 0xb9d1ea,
  COLOR_GRADIENTINACTIVECAPTION: 0xd7e4f2,
  COLOR_MENUHILIGHT: 0x3399ff,
  COLOR_MENUBAR: 0xf0f0f0,
});

// Windows 11 26300, Aero NormalColor. See dev/windows-shell-reference.
// RGB, in device pixels. The push button has a transparent 1px gutter.
// Its border and content inset stay fixed even for a 144 DPI theme handle.
export const pushButton = /** @type {const} */ ({
  part: 1,
  content: 3,
  sizing: [6, 5],
  natural: [13, 11],
  minimum: [6, 6],
  fillHint: 0xf4f4f4,
  borderHint: 0x8e8f8f,
  // PBS_NORMAL, HOT, PRESSED, DISABLED, DEFAULTED, DEFAULTED_ANIMATING.
  // The last two states share their static appearance.
  states: [
    { fill: 0xfdfdfd, border: 0xd0d0d0, bottom: 0xbababa, text: 0x000000 },
    { fill: 0xe0eef9, border: 0x0078d4, bottom: 0x006bbe, text: 0x000000 },
    { fill: 0xcce4f7, border: 0x005499, bottom: 0x005499, text: 0x000000 },
    { fill: 0xf9f9f9, border: 0xe9e9e9, bottom: 0xe9e9e9, text: 0x838383 },
    { fill: 0xfdfdfd, border: 0x0078d4, bottom: 0x006bbe, text: 0x000000 },
  ],
  transitions: [
    [0, 225, 150, 150, 225, 0],
    [225, 0, 150, 150, 225, 0],
    [225, 225, 0, 0, 225, 0],
    [375, 0, 0, 0, 375, 0],
    [225, 225, 150, 150, 0, 1000],
    [0, 0, 0, 0, 0, 0],
  ],
});

/** @param {number} a @param {number} b @param {number} t */
function blend(a, b, t) {
  let result = 0;
  for (const shift of [0, 8, 16]) {
    const from = a >> shift & 255, to = b >> shift & 255;
    result |= Math.round(from + (to - from) * t) << shift;
  }
  return result;
}

// Approximate the two concentric rounded edges with sixteenths of a
// device pixel. The clockwise side of a corner has slightly more coverage.
// ARGB is straight alpha. Only the center row/column stretch with the HWND.
export const edge = 5;

/**
 * @param {typeof pushButton.states[number]} colors
 * @param {number} x @param {number} y
 */
function pixel({fill, border, bottom}, x, y) {
  const dx = Math.min(x, edge * 2 - x) - 1, dy = Math.min(y, edge * 2 - y) - 1;
  const near = Math.min(dx, dy), far = Math.max(dx, dy);
  if (near < 0 || far === 0) return 0;
  const clockwise = ((x < edge) === (y < edge)) === (dx > dy);
  let alpha = 255, rgb = Number(fill);
  if (near === 0) {
    if (far === 1) alpha = 32;
    if (far === 2) alpha = clockwise ? 191 : 175;
    if (far === 3 && clockwise) alpha = 239;
    rgb = y === edge * 2 - 1 ? blend(border, bottom, Math.min(1, far / 4 + 0.375)) : border;
  } else if (near === 1 && far < 4) {
    if (far === 1) alpha = 239;
    rgb = blend(border, fill, far === 1 ? 0 : far === 2 ? (clockwise ? 8 : 9) / 16 : 15 / 16);
  }
  return (alpha << 24 | rgb) >>> 0;
}

/** @param {number} state One-based PBS_* value */
export function buttonFrame(state) {
  const colors = pushButton.states[state === 6 ? 4 : state - 1] ?? pushButton.states[0];
  const span = 2 * edge + 1;
  return Uint32Array.from({length: span * span}, (_, i) => pixel(colors, i % span, Math.floor(i / span)));
}
