import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { test } from 'node:test';
import { createProfileRasterContext } from './profile-raster-context.mjs';

// 72 x 108 PDF points with intentionally asymmetric device resolution.
const profile = () => ({
  paperWidthTenthMm: 254, paperHeightTenthMm: 381, xDpi: 18, yDpi: 16,
  margins: { left:42, top:63, right:28, bottom:32 },
});
const geometry = {
  width:18, height:24, printable:{left:3,top:4,right:16,bottom:22},
  paperWidthTenthMm:254, paperHeightTenthMm:381, xDpi:18, yDpi:16,
};

function transaction(onWrite) {
  let staged = [], output, aborted;
  let abortCount = 0;
  return {
    writer: {
      async write(bytes) {
        await onWrite?.();
        if (!aborted) staged.push(Buffer.from(bytes));
      },
      async close() { output=Buffer.concat(staged); staged=[]; },
      async abort(reason) { abortCount++; aborted=reason; staged=[]; },
    },
    result: () => ({ output, aborted, abortCount, staged:staged.length }),
  };
}

function ink(raster, [r, g, b]) {
  for (let i = 0; i < raster.pixels.length; i += 4) raster.pixels.set([b, g, r, 0], i);
}

test('fixed geometry matches native profile rounding, and configuration never aliases mutable caller data', async () => {
  const source = profile();
  const print = createProfileRasterContext(source);
  source.xDpi = 72;
  source.margins.left = 0;
  assert.deepEqual(print.layout, geometry);
  assert.ok(Object.isFrozen(print.layout));
  assert.ok(Object.isFrozen(print.layout.printable));
  assert.throws(() => createProfileRasterContext({...profile(), xDpi:32768}), /profile axis/);
  assert.throws(() => createProfileRasterContext({...profile(), paperWidthTenthMm:10}), /profile axis/);
  assert.throws(() => createProfileRasterContext({...profile(), margins:{...profile().margins, left:240}}), /profile axis/);
  assert.throws(() => createProfileRasterContext({...profile(), xDpi:1, margins:{...profile().margins, left:180}}), /profile axis/);
  assert.throws(() => createProfileRasterContext(profile(), {maxPagePixels:431}), /raster bound/);
  const out = transaction(), doc = print.beginDocument(out.writer);
  const raster = await print.beginPage(doc);
  assert.equal(raster.stride, (16-3)*4);
  assert.equal(raster.pixels.length, raster.stride * (22-4));
  assert.ok(raster.pixels.every(n => n === 255));
  ink(raster, [30, 120, 210]);
  await print.endPage(doc, raster.page);
  assert.equal(out.result().output, undefined);
  assert.equal((await print.endDocument(doc)).pages, 1);
  const bytes = out.result().output;
  const info = execFileSync('pdfinfo', ['-'], {input:bytes, encoding:'utf8'});
  assert.match(info, /^Page size:\s+72 x 108 pts/m);
});

test('only this context’s exact open page can produce its PDF; stale pages cannot finish a new document', async () => {
  const first = createProfileRasterContext(profile()), second = createProfileRasterContext(profile());
  const a = transaction(), b = transaction();
  const d1 = first.beginDocument(a.writer), d2 = second.beginDocument(b.writer);
  const p1 = await first.beginPage(d1), p2 = await second.beginPage(d2);
  ink(p1, [0, 0, 255]);
  ink(p2, [255, 0, 0]);
  await assert.rejects(first.endPage(d2, p1.page), /matching profile print document/);
  await assert.rejects(first.endPage(d1, p2.page), /matching open profile print page/);
  await assert.rejects(first.endPage(d1, {}), /matching open profile print page/);
  await assert.rejects(first.endDocument(d1), /not ready/);
  await first.endPage(d1, p1.page);
  await assert.rejects(first.endPage(d1, p1.page), /matching open profile print page/);
  await first.endDocument(d1);
  assert.ok(a.result().output);
  assert.deepEqual(b.result(), {output:undefined, aborted:undefined, abortCount:0, staged:0});
  await second.abortDocument(d2, new Error('unused destination'));
  const c = transaction(), d3 = first.beginDocument(c.writer), p3 = await first.beginPage(d3);
  await assert.rejects(first.endPage(d3, p1.page), /matching open profile print page/);
  await first.endPage(d3, p3.page);
  await first.endDocument(d3);
  assert.ok(c.result().output);
});

test('in-flight abort never publishes and old completion cannot corrupt a fresh job', async () => {
  const print = createProfileRasterContext(profile());
  const entered = Promise.withResolvers(), resume = Promise.withResolvers();
  const pending = transaction(() => { entered.resolve(); return resume.promise; });
  const doc = print.beginDocument(pending.writer), raster = await print.beginPage(doc);
  ink(raster, [0, 0, 255]);
  const writing = print.endPage(doc, raster.page);
  await entered.promise;
  await assert.rejects(print.endPage(doc, raster.page), /matching open profile print page/);
  const reason = new Error('canceled while staging');
  await print.abortDocument(doc, reason);
  assert.throws(() => print.beginDocument(transaction().writer), /already owns/);
  assert.deepEqual(pending.result(), {output:undefined, aborted:reason, abortCount:1, staged:0});
  resume.resolve();
  await assert.rejects(writing, e => e === reason);
  await assert.rejects(print.endDocument(doc), /matching profile print document/);
  const next = transaction(), newDoc = print.beginDocument(next.writer);
  const newRaster = await print.beginPage(newDoc);
  await print.endPage(newDoc, newRaster.page);
  assert.deepEqual(await print.endDocument(newDoc), {pages:1, bytes:next.result().output.length});
});
