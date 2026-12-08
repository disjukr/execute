// Run with node --test; Poppler independently renders the resulting PDF bytes.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { createRasterPdfSink } from './raster-pdf.mjs';

const red = [255, 0, 0, 255], green = [0, 255, 0, 255], blue = [0, 0, 255, 255];
const yellow = [255, 255, 0, 255], transparent = [0, 12, 91, 0], gray = [0, 0, 0, 128];
const portrait = {
  width: 2, height: 2, paperWidthTenthMm: 254, paperHeightTenthMm: 508,
  rgba: Uint8Array.of(...red, ...green, ...blue, ...yellow),
};
const landscape = {
  width: 2, height: 2, paperWidthTenthMm: 508, paperHeightTenthMm: 254,
  rgba: Uint8ClampedArray.of(...gray, ...blue, ...transparent, ...green),
};

function memoryWriter() {
  const chunks = [];
  return {
    chunks, committed: false, aborted: [],
    async write(bytes) {
      assert.equal(this.committed, false);
      assert.equal(this.aborted.length, 0);
      chunks.push(bytes);
    },
    async close() { this.committed = true; },
    async abort(reason) { this.aborted.push(reason); chunks.length = 0; },
    bytes() { return Buffer.concat(chunks); },
  };
}

function verifyXref(pdf) {
  const text = pdf.toString('latin1');
  const match = text.match(/startxref\n(\d+)\n%%EOF\n$/);
  assert.ok(match);
  const lines = text.slice(Number(match[1])).split('\n');
  assert.equal(lines[0], 'xref');
  const count = Number(lines[1].split(' ')[1]);
  assert.equal(count, 11); // Catalog, pages tree and four objects for each page, plus the free entry.
  for (let id = 1; id < count; ++id) {
    const entry = lines[2 + id];
    assert.match(entry, /^\d{10} 00000 n $/);
    assert.equal(text.slice(Number(entry.slice(0, 10))).split('\n')[0], id + ' 0 obj');
  }
}

function ppm(path) {
  const bytes = readFileSync(path);
  const header = /^P6\n(\d+) (\d+)\n255\n/.exec(bytes.subarray(0, 60).toString('ascii'));
  assert.ok(header, 'Expected P6 raster from Poppler');
  const width = Number(header[1]), height = Number(header[2]);
  const data = bytes.subarray(header[0].length);
  assert.equal(data.length, width * height * 3);
  return {
    width, height,
    get(x, y) {
      const at = (y * width + x) * 3;
      return Array.from(data.subarray(at, at + 3));
    },
  };
}

for (const compression of ['none', 'auto']) {
  test('valid PDF with differently oriented, independently rendered pages (' + compression + ')', async () => {
    const writer = memoryWriter();
    const document = createRasterPdfSink(writer, { compression });
    await document.appendPage(portrait);
    await document.appendPage(landscape);
    const result = await document.finish();
    const pdf = writer.bytes();
    assert.ok(writer.committed);
    assert.deepEqual(result, { pages: 2, bytes: pdf.length });
    assert.equal(pdf.includes(Buffer.from('/FlateDecode')), compression === 'auto' && typeof CompressionStream === 'function');
    verifyXref(pdf);
    await assert.rejects(document.finish(), /not open/);

    const out = mkdtempSync(join(tmpdir(), 'execute-raster-pdf-'));
    try {
      const file = join(out, 'portrait-landscape.pdf'), render = join(out, 'render');
      writeFileSync(file, pdf);
      const info = execFileSync('pdfinfo', ['-f', '1', '-l', '2', '-box', file], { encoding: 'utf8' });
      assert.match(info, /^Pages:\s+2$/m);
      assert.match(info, /^Page\s+1 size:\s+72 x 144 pts/m);
      assert.match(info, /^Page\s+2 size:\s+144 x 72 pts/m);
      execFileSync('pdftoppm', ['-r', '72', file, render]);

      const first = ppm(render + '-1.ppm'), second = ppm(render + '-2.ppm');
      assert.deepEqual([first.width, first.height], [72, 144]);
      assert.deepEqual([second.width, second.height], [144, 72]);
      assert.deepEqual(first.get(18, 36), red.slice(0, 3));
      assert.deepEqual(first.get(54, 36), green.slice(0, 3));
      assert.deepEqual(first.get(18, 108), blue.slice(0, 3));
      assert.deepEqual(first.get(54, 108), yellow.slice(0, 3));
      assert.deepEqual(second.get(36, 18), [127, 127, 127]);
      assert.deepEqual(second.get(108, 18), blue.slice(0, 3));
      assert.deepEqual(second.get(36, 54), [255, 255, 255]);
      assert.deepEqual(second.get(108, 54), green.slice(0, 3));
    } finally {
      rmSync(out, { recursive: true, force: true });
    }
  });
}

test('invalid page cannot write data and a valid page can still be submitted', async () => {
  const writer = memoryWriter();
  const document = createRasterPdfSink(writer, { maxPages: 1, maxPagePixels: 4 });
  await assert.rejects(document.appendPage({ ...portrait, width: 3 }), /oversized/);
  await assert.rejects(document.appendPage({ ...portrait, rgba: new Uint8Array(15) }), /RGBA/);
  await assert.rejects(document.appendPage({ ...portrait, paperWidthTenthMm: 0 }), /paper/);
  assert.equal(writer.chunks.length, 0);
  await document.appendPage(portrait);
  await assert.rejects(document.appendPage(landscape), /page limit/);
  const result = await document.finish();
  assert.equal(result.pages, 1);
  assert.equal(writer.aborted.length, 0);
});

test('uncompressed conversion applies backpressure and bounds staging writes', async () => {
  const writer = memoryWriter();
  let writing = false, longest = 0, fullChunks = 0;
  writer.write = async bytes => {
    assert.equal(writing, false);
    writing = true;
    await Promise.resolve();
    writing = false;
    longest = Math.max(longest, bytes.length);
    if (bytes.length === 8192 * 3) ++fullChunks;
  };
  const document = createRasterPdfSink(writer, { maxPagePixels: 32_768, compression: 'none' });
  await document.appendPage({ ...portrait, width: 32, height: 1024, rgba: new Uint8Array(32_768 * 4) });
  await document.finish();
  assert.equal(longest, 8192 * 3);
  assert.equal(fullChunks, 4);
});

test('write/close failures abort the transaction and carry through the original error', async () => {
  for (const failingMethod of ['write', 'close']) {
    const writer = memoryWriter(), error = new Error('PDF sink I/O failure');
    writer[failingMethod] = async () => { throw error; };
    const document = createRasterPdfSink(writer);
    const attempt = failingMethod === 'write' ? document.appendPage(portrait) :
      document.appendPage(portrait).then(() => document.finish());
    await assert.rejects(attempt, error);
    assert.equal(writer.committed, false);
    assert.equal(writer.chunks.length, 0);
    assert.deepEqual(writer.aborted, [error]);
    await assert.rejects(document.finish(), /not open/);
  }
});

test('empty job never publishes a document; in-progress append can be canceled', async () => {
  const empty = memoryWriter(), document = createRasterPdfSink(empty);
  await assert.rejects(document.finish(), /empty/);
  assert.equal(empty.committed, false);
  assert.equal(empty.chunks.length, 0);
  assert.equal(empty.aborted.length, 1);

  let release;
  const pendingWriter = memoryWriter();
  pendingWriter.write = async () => new Promise(resolve => { release = resolve; });
  const pending = createRasterPdfSink(pendingWriter);
  const append = pending.appendPage(portrait);
  await assert.rejects(pending.appendPage(landscape), /in progress/);
  await assert.rejects(pending.finish(), /in progress/);
  const reason = new Error('Canceled by caller');
  await pending.abort(reason);
  release();
  await assert.rejects(append, /canceled/);
  assert.deepEqual(pendingWriter.aborted, [reason]);
  assert.equal(pendingWriter.committed, false);
});

test('commit is an explicit boundary: late abort cannot claim rollback', async () => {
  const writer = memoryWriter();
  let release, started;
  const entered = new Promise(resolve => { started = resolve; });
  writer.close = async () => {
    await new Promise(resolve => { release = resolve; started(); });
    writer.committed = true;
  };
  const document = createRasterPdfSink(writer);
  await document.appendPage(portrait);
  const finishing = document.finish();
  await entered;
  await assert.rejects(document.abort(new Error('Too late')), /commit already started/);
  release();
  await finishing;
  assert.equal(writer.committed, true);
  assert.equal(writer.aborted.length, 0);
});
