// Private BGRX print raster handoff; no Win32 DC, renderer, or destination.
const surfaces = new WeakSet();
const defaultPixelLimit = 64_000_000;
const positive = value => Number.isSafeInteger(value) && value > 0;

export function createPrintPageSurface({
  width, height, paperWidthTenthMm, paperHeightTenthMm, printable,
  bottomUp = false, rowAlignment = 4,
}, { maxPagePixels = defaultPixelLimit } = {}) {
  if (!positive(maxPagePixels) || maxPagePixels > defaultPixelLimit ||
      !positive(width) || !positive(height) || width > Math.floor(maxPagePixels / height)) {
    throw new RangeError('Invalid or oversized print page surface');
  }
  if (!positive(paperWidthTenthMm) || !positive(paperHeightTenthMm)) {
    throw new RangeError('Expected positive paper dimensions in tenths of mm');
  }
  const { left, top, right, bottom } = printable ?? {};
  if (![left, top, right, bottom].every(Number.isSafeInteger) ||
      left < 0 || top < 0 || right <= left || bottom <= top ||
      right > width || bottom > height) {
    throw new RangeError('Expected a non-empty printable rectangle inside the physical sheet');
  }
  if (![4, 8, 16].includes(rowAlignment) || typeof bottomUp !== 'boolean') {
    throw new TypeError('Unsupported BGRX row layout');
  }
  const stride = Math.ceil(((right - left) * 4) / rowAlignment) * rowAlignment;
  const rows = bottom - top;
  if (rows > Math.floor((maxPagePixels * 4) / stride)) {
    throw new RangeError('Oversized printable BGRX backing');
  }
  const pixels = new Uint8Array(stride * rows).fill(255);
  const surface = Object.freeze({
    width, height, paperWidthTenthMm, paperHeightTenthMm,
    printable: Object.freeze({ left, top, right, bottom }),
    bottomUp, stride, pixels,
  });
  surfaces.add(surface);
  return surface;
}

export function snapshotPrintPage(surface) {
  if (!surfaces.has(surface)) throw new TypeError('Expected a private print page surface');
  const {
    width, height, paperWidthTenthMm, paperHeightTenthMm, pixels, stride, bottomUp,
    printable: { left, top, right, bottom },
  } = surface;
  const rows = bottom - top;
  if (pixels.length !== stride * rows) throw new TypeError('Invalid printable BGRX backing');
  const rgba = new Uint8Array(width * height * 4).fill(255);
  for (let row = 0; row < rows; row++) {
    const source = (bottomUp ? rows - 1 - row : row) * stride;
    const dest = ((top + row) * width + left) * 4;
    for (let x = 0; x < right - left; x++) {
      const src = source + x * 4, dst = dest + x * 4;
      rgba[dst] = pixels[src + 2];
      rgba[dst + 1] = pixels[src + 1];
      rgba[dst + 2] = pixels[src];
      // The fourth BGRX byte is not alpha; the whole sheet stays opaque.
    }
  }
  return { width, height, rgba, paperWidthTenthMm, paperHeightTenthMm };
}
