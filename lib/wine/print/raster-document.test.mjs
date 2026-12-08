import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { test } from 'node:test';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createRasterPrintService } from './raster-document.mjs';

function stage(overrides = {}) {
  let staged = [], value;
  const events = [];
  const writer = {
    async write(bytes) {
      await overrides.write?.(bytes);
      staged.push(Buffer.from(bytes));
    },
    async close() {
      events.push('close');
      await overrides.close?.();
      value = Buffer.concat(staged);
      staged = [];
    },
    async abort(reason) {
      events.push(reason);
      staged = [];
      await overrides.abort?.();
    },
  };
  return { writer, events, published: () => value };
}

function solid(r, g, b) {
  return {
    width: 1, height: 1,
    rgba: Uint8Array.of(r, g, b, 255),
    paperWidthTenthMm: 254, paperHeightTenthMm: 508,
  };
}

async function append(print, dc, doc, raster = solid(255, 0, 0)) {
  await print.endPage(dc, doc, print.beginPage(dc, doc), raster);
}

test('independent DC jobs commit only on EndDoc; Poppler renders both completed pages', async t => {
  const print = createRasterPrintService();
  const a = {}, b = {}, first = stage(), second = stage();
  const d1 = print.beginDocument(a, first.writer);
  const d2 = print.beginDocument(b, second.writer);
  await Promise.all([append(print, a, d1), append(print, b, d2)]);
  await append(print, a, d1, solid(0, 0, 255));
  assert.equal(first.published(), undefined);
  assert.equal(second.published(), undefined);
  const out = await print.endDocument(a, d1);
  assert.deepEqual(out, { pages: 2, bytes: first.published().byteLength });
  assert.equal(second.published(), undefined);
  await print.abortDocument(b, d2);
  assert.equal(second.published(), undefined);
  const dir = await mkdtemp(join(tmpdir(), 'execute-print-'));
  t.after(() => rm(dir, {recursive:true, force:true}));
  const path = join(dir, 'print.pdf');
  await writeFile(path, first.published());
  assert.match(execFileSync('pdfinfo', [path], {encoding:'utf8'}), /^Pages:\s+2$/m);
  for (const [page, expected] of [[1, [255, 0, 0]], [2, [0, 0, 255]]]) {
    const image = execFileSync('pdftoppm', ['-r', '1', '-f', String(page), '-l', String(page), path]);
    const header = Buffer.from('P6\n1 2\n255\n');
    assert.deepEqual(image.subarray(0, header.length), header);
    assert.deepEqual([...image.subarray(header.length)], [...expected, ...expected]);
  }
});

test('rejects mismatched ownership, reused destination and stale/duplicate pages', async () => {
  const print = createRasterPrintService(), other = createRasterPrintService();
  const a = {}, b = {}, out = stage(), next = stage();
  const doc = print.beginDocument(a, out.writer);
  assert.throws(() => print.beginDocument(a, next.writer), /already owns/);
  assert.throws(() => print.beginDocument(b, out.writer), /already belongs/);
  assert.throws(() => other.beginPage(a, doc), /matching/);
  assert.throws(() => other.beginDocument(b, out.writer), /already belongs/);
  assert.throws(() => print.beginPage(b, doc), /matching/);
  const page = print.beginPage(a, doc);
  assert.throws(() => print.beginPage(a, doc), /current state/);
  await assert.rejects(print.endDocument(a, doc), /not ready/);
  await assert.rejects(print.endPage(a, doc, {}, solid(0, 0, 0)), /matching open/);
  await print.endPage(a, doc, page, solid(0, 0, 0));
  const second = print.beginPage(a, doc);
  await assert.rejects(print.endPage(a, doc, page, solid(0, 0, 0)), /matching open/);
  await print.endPage(a, doc, second, solid(0, 0, 0));
  await print.endDocument(a, doc);
  const newer = print.beginDocument(a, next.writer);
  assert.throws(() => print.beginPage(a, doc), /matching/);
  await print.abortDocument(a, newer);
  assert.throws(() => print.beginDocument(a, out.writer), /already belongs/);
});

test('empty document, rejected raster and failed writer cannot publish staged pages', async () => {
  const print = createRasterPrintService({maxPagePixels: 1}), dc = {};
  const empty = stage();
  await assert.rejects(print.endDocument(dc, print.beginDocument(dc, empty.writer)), /without completed pages/);
  assert.equal(empty.events.length, 1);
  const invalid = stage(), id = print.beginDocument(dc, invalid.writer);
  await append(print, dc, id);
  await assert.rejects(append(print, dc, id, { ...solid(0, 0, 0), width: 2 }), /oversized raster/);
  assert.equal(invalid.published(), undefined);
  assert.equal(invalid.events.length, 1);
  const ioError = new Error('write failed'), failed = stage({write() {throw ioError;}});
  await assert.rejects(append(print, dc, print.beginDocument(dc, failed.writer)), e => e === ioError);
  assert.deepEqual(failed.events, [ioError]);
  assert.equal(failed.published(), undefined);
  const commitError = new Error('close failed'), rejectClose = stage({close() {throw commitError;}});
  const rejected = print.beginDocument(dc, rejectClose.writer);
  await append(print, dc, rejected);
  await assert.rejects(print.endDocument(dc, rejected), e => e === commitError);
  assert.deepEqual(rejectClose.events, ['close', commitError]);
  assert.equal(rejectClose.published(), undefined);
});

test('signal cancellation rolls back in-flight append and keeps ownership until it unwinds', async () => {
  const print = createRasterPrintService(), dc = {}, stop = new AbortController();
  const entered = Promise.withResolvers(), resume = Promise.withResolvers();
  const out = stage({write() {entered.resolve(); return resume.promise;}});
  const doc = print.beginDocument(dc, out.writer, {signal: stop.signal});
  const operation = append(print, dc, doc);
  await entered.promise;
  const reason = new Error('guest quit');
  stop.abort(reason);
  await print.abortDocument(dc, doc);
  assert.throws(() => print.beginDocument(dc, stage().writer), /already owns/);
  resume.resolve();
  await assert.rejects(operation, e => e === reason);
  assert.equal(out.published(), undefined);
  assert.deepEqual(out.events, [reason]);
  const clean = stage(), retry = print.beginDocument(dc, clean.writer);
  await print.abortDocument(dc, retry);
});

test('signal preflight, explicit page abort, and no false cancellation once commit starts', async () => {
  const print = createRasterPrintService(), dc = {}, out = stage();
  const failed = new Error('already stopped');
  assert.throws(() => print.beginDocument(dc, out.writer, {signal: AbortSignal.abort(failed)}), e => e === failed);
  assert.deepEqual(out.events, []);
  const doc = print.beginDocument(dc, out.writer);
  const page = print.beginPage(dc, doc);
  await print.abortDocument(dc, doc, failed);
  await assert.rejects(print.endPage(dc, doc, page, solid(0, 0, 0)), /matching print document/);
  assert.deepEqual(out.events, [failed]);
  const stop = new AbortController(), entered = Promise.withResolvers(), reset = Promise.withResolvers();
  const staged = stage({close() {entered.resolve(); return reset.promise;}});
  const last = print.beginDocument(dc, staged.writer, {signal: stop.signal});
  await append(print, dc, last);
  const pending = print.endDocument(dc, last);
  await entered.promise;
  stop.abort();
  await assert.rejects(print.abortDocument(dc, last), /commit already started/);
  assert.equal(staged.published(), undefined);
  reset.resolve();
  assert.equal((await pending).pages, 1);
  assert.ok(staged.published());
  assert.deepEqual(staged.events, ['close']);
});

test('cancellation while EndDoc stages the trailer never starts publication', async () => {
  const print = createRasterPrintService(), dc = {};
  const entered = Promise.withResolvers(), resume = Promise.withResolvers();
  let finishing = false;
  const out = stage({write() {if (finishing) {entered.resolve(); return resume.promise;}}});
  const doc = print.beginDocument(dc, out.writer);
  await append(print, dc, doc);
  finishing = true;
  const pending = print.endDocument(dc, doc);
  await entered.promise;
  const reason = new Error('cancel before commit');
  await print.abortDocument(dc, doc, reason);
  resume.resolve();
  await assert.rejects(pending, e => e === reason);
  assert.equal(out.published(), undefined);
  assert.deepEqual(out.events, [reason]);
});
