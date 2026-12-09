import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { test } from 'node:test';
import { createPrintPageSurface, snapshotPrintPage } from './page-surface.mjs';
import { createRasterPrintService } from './raster-document.mjs';

const white = [255, 255, 255], red = [225, 40, 20], green = [20, 180, 60];
const blue = [10, 60, 220], yellow = [245, 195, 10];
const landscape = {
  width: 12, height: 6, paperWidthTenthMm: 254, paperHeightTenthMm: 127,
  printable: { left: 3, top: 1, right: 10, bottom: 5 },
  bottomUp: true, rowAlignment: 16,
};
const portrait = {
  width: 6, height: 12, paperWidthTenthMm: 127, paperHeightTenthMm: 254,
  printable: { left: 1, top: 3, right: 5, bottom: 10 }, rowAlignment: 8,
};

// Authored fixture renderer, not a replacement for guest GDI.
function paint(surface, [l, t, r, b], [red, green, blue]) {
  const { left, top, right, bottom } = surface.printable;
  for (let y = Math.max(t, top); y < Math.min(b, bottom); y++) {
    const row = surface.bottomUp ? bottom - 1 - y : y - top;
    for (let x = Math.max(l, left); x < Math.min(r, right); x++) {
      surface.pixels.set([blue, green, red, 0], row * surface.stride + (x - left) * 4);
    }
  }
}

function stage(onWrite) {
  let staged = [], published, canceled;
  const aborts = [];
  return {
    writer: {
      async write(bytes) {
        await onWrite?.(bytes);
        if (!canceled) staged.push(Buffer.from(bytes));
      },
      async close() { published = Buffer.concat(staged); staged = []; },
      async abort(reason) { canceled = true; staged = []; aborts.push(reason); },
    },
    published: () => published, pending: () => staged.length, aborts,
  };
}

function pixel(raster, x, y) {
  const i = (y * raster.width + x) * 4;
  return [...raster.rgba.subarray(i, i + 4)];
}

function rasterPixels(pdf, page, width, height) {
  // Render 6x and sample image-cell centers, not antialiased pixel boundaries.
  const scale = 6;
  const ppm = execFileSync('pdftoppm', ['-r', '72', '-f', String(page), '-l', String(page), '-'], {
    input: pdf,
  });
  const header = Buffer.from(`P6\n${width * scale} ${height * scale}\n255\n`);
  assert.deepEqual(ppm.subarray(0, header.length), header);
  assert.equal(ppm.length - header.length, width * height * scale * scale * 3);
  return (x, y) => {
    const dx = x * scale + scale / 2, dy = y * scale + scale / 2;
    const offset = header.length + (dy * width * scale + dx) * 3;
    return [...ppm.subarray(offset, offset + 3)];
  };
}

test('white padded BGRX backing becomes a separate opaque sheet with oriented pixels and white margins', () => {
  const surface = createPrintPageSurface(landscape);
  assert.equal(surface.stride, 32);
  assert.equal(surface.pixels.length, 128);
  assert.ok(surface.pixels.every(n => n === 255));
  paint(surface, [-5, -4, 7, 3], red);
  paint(surface, [8, 3, 20, 9], green);
  for (let row = 0; row < 4; row++) surface.pixels.fill(73, row * 32 + 28, row * 32 + 32);
  const snapshot = snapshotPrintPage(surface);
  surface.pixels.fill(0);
  assert.deepEqual(pixel(snapshot, 3, 1), [...red, 255]);
  assert.deepEqual(pixel(snapshot, 9, 4), [...green, 255]);
  for (const [x, y] of [[2, 1], [0, 0], [3, 0], [9, 5], [10, 4], [7, 4]]) {
    assert.deepEqual(pixel(snapshot, x, y), [...white, 255]);
  }
});

test('rejects oversized sheets, invalid layouts and forged surfaces', () => {
  for (const [input, options, error] of [
    [{...landscape, width: Number.MAX_SAFE_INTEGER}, undefined, /oversized/],
    [landscape, {maxPagePixels:71}, /oversized/],
    [{...landscape, rowAlignment:32}, undefined, /row layout/],
    [{...landscape, paperHeightTenthMm:0}, undefined, /positive paper/],
    [{...landscape, printable:{left:0, top:0, right:13, bottom:4}}, undefined, /printable rectangle/],
    [{...landscape, printable:{left:0, top:0, right:3, bottom:0}}, undefined, /printable rectangle/],
    [{
      ...landscape, width:1, height:4,
      printable:{left:0, top:0, right:1, bottom:4}, rowAlignment:16,
    }, {maxPagePixels:4}, /Oversized printable/],
  ]) assert.throws(() => createPrintPageSurface(input, options), error);
  assert.throws(() => snapshotPrintPage({...createPrintPageSurface(landscape)}), /private print page/);
});

test('actual PDF matches two oriented authored rasters despite renderer reuse during I/O', async () => {
  const dc = {}, first = createPrintPageSurface(landscape), second = createPrintPageSurface(portrait);
  paint(first, [-2, -2, 7, 3], red);
  paint(first, [7, 3, 12, 8], green);
  paint(second, [0, 0, 6, 7], blue);
  paint(second, [0, 8, 6, 15], yellow);
  const entered = Promise.withResolvers(), resume = Promise.withResolvers();
  let firstWrite = true;
  const out = stage(() => {
    if (firstWrite) { firstWrite = false; entered.resolve(); return resume.promise; }
  });
  const print = createRasterPrintService();
  const doc = print.beginDocument(dc, out.writer), page = print.beginPage(dc, doc);
  await assert.rejects(print.endSurfacePage({}, doc, page, {}), /matching print document/);
  const writing = print.endSurfacePage(dc, doc, page, first);
  await entered.promise;
  first.pixels.fill(0);
  resume.resolve();
  await writing;
  await print.endSurfacePage(dc, doc, print.beginPage(dc, doc), second);
  assert.equal(out.published(), undefined);
  assert.deepEqual(await print.endDocument(dc, doc), {pages:2, bytes:out.published().length});
  const pdf = out.published();
  const info = execFileSync('pdfinfo', ['-f', '1', '-l', '2', '-'], {input:pdf, encoding:'utf8'});
  assert.match(info, /^Pages:\s+2$/m);
  assert.match(info, /^Page\s+1 size:\s+72 x 36 pts/m);
  assert.match(info, /^Page\s+2 size:\s+36 x 72 pts/m);
  const a = rasterPixels(pdf, 1, 12, 6), b = rasterPixels(pdf, 2, 6, 12);
  for (const [get, x, y, expected] of [
    [a, 4, 1, red], [a, 8, 4, green], [a, 1, 2, white], [a, 11, 4, white],
    [b, 2, 4, blue], [b, 2, 9, yellow], [b, 2, 1, white], [b, 2, 11, white],
  ]) assert.deepEqual(get(x, y), expected, `${x},${y}`);
});

test('bad handoff, later write failure, and explicit abort discard staged pages', async () => {
  const dc = {}, print = createRasterPrintService(), good = createPrintPageSurface(landscape);
  paint(good, [3, 1, 5, 3], red);
  for (const outcome of ['surface', 'write', 'abort']) {
    const reason = new Error('fixture ' + outcome);
    let failWrite = false;
    const out = stage(() => { if (failWrite) throw reason; });
    const doc = print.beginDocument(dc, out.writer);
    await print.endSurfacePage(dc, doc, print.beginPage(dc, doc), good);
    assert.ok(out.pending() > 0);
    const next = print.beginPage(dc, doc);
    if (outcome === 'surface') {
      await assert.rejects(print.endSurfacePage(dc, doc, next, {}), /private print page/);
      assert.match(out.aborts[0]?.message, /private print page/);
    } else if (outcome === 'write') {
      failWrite = true;
      await assert.rejects(print.endSurfacePage(dc, doc, next, good), e => e === reason);
      assert.deepEqual(out.aborts, [reason]);
    } else {
      await print.abortDocument(dc, doc, reason);
      assert.deepEqual(out.aborts, [reason]);
      await assert.rejects(print.endSurfacePage(dc, doc, next, good), /matching print document/);
    }
    assert.equal(out.pending(), 0);
    assert.equal(out.published(), undefined);
    await assert.rejects(print.endDocument(dc, doc), /matching print document/);
  }
});
