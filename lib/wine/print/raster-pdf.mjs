// Raster-only PDF 1.4 writer. No implicit destinations, host printing, or I/O.
const utf8 = new TextEncoder();
const binaryHeader = Uint8Array.of(0x25, 0xe2, 0xe3, 0xcf, 0xd3, 0x0a);
const maxOffset = 9_999_999_999; // Width of a classic PDF cross-reference entry.
const chunkPixels = 8192;

function positiveInteger(value) {
  return Number.isSafeInteger(value) && value > 0;
}

function paperPoints(tenthMm) {
  if (!positiveInteger(tenthMm)) throw new RangeError('Expected positive paper dimensions in tenths of mm');
  const points = (tenthMm * 72) / 254;
  if (points < 3 || points > 14400) throw new RangeError('Paper dimensions are outside the PDF 1.4 page range');
  return String(Number(points.toFixed(6)));
}

function preparePage(page, pixelLimit) {
  const { width, height, rgba, paperWidthTenthMm, paperHeightTenthMm } = page;
  if (!positiveInteger(width) || !positiveInteger(height) || width > Math.floor(pixelLimit / height)) {
    throw new RangeError('Invalid or oversized raster page');
  }
  const count = width * height;
  if (!(rgba instanceof Uint8Array || rgba instanceof Uint8ClampedArray) || rgba.byteLength !== count * 4) {
    throw new TypeError('Expected a packed top-down RGBA image for the entire sheet');
  }
  return {
    width, height, rgba, count,
    widthPt: paperPoints(paperWidthTenthMm),
    heightPt: paperPoints(paperHeightTenthMm),
  };
}

function* rgbChunks({ rgba, count }) {
  for (let first = 0; first < count; first += chunkPixels) {
    const run = Math.min(count - first, chunkPixels);
    const rgb = new Uint8Array(run * 3);
    for (let i = 0, src = first * 4; i < rgb.length; i += 3, src += 4) {
      const alpha = rgba[src + 3];
      if (alpha === 255) {
        rgb[i] = rgba[src];
        rgb[i + 1] = rgba[src + 1];
        rgb[i + 2] = rgba[src + 2];
      } else {
        const white = 255 * (255 - alpha) + 127;
        rgb[i] = Math.floor((rgba[src] * alpha + white) / 255);
        rgb[i + 1] = Math.floor((rgba[src + 1] * alpha + white) / 255);
        rgb[i + 2] = Math.floor((rgba[src + 2] * alpha + white) / 255);
      }
    }
    yield rgb;
  }
}

/*
 * The caller selects the writer/destination and keeps each page immutable
 * until appendPage resolves. The writer consumes Uint8Array chunks and its
 * close() commits the document; abort() drops an uncommitted document.
 * Only one append/finish operation may be pending at a time.
 */
export function createRasterPdfSink(writer, {
  maxPagePixels = 64_000_000,
  maxPages = 4096,
  compression = 'auto',
} = {}) {
  for (const method of ['write', 'close', 'abort']) {
    if (typeof writer?.[method] !== 'function') throw new TypeError('Expected a transactional PDF byte writer');
  }
  if (!positiveInteger(maxPagePixels) || maxPagePixels > Math.floor(Number.MAX_SAFE_INTEGER / 4) ||
      !positiveInteger(maxPages) || !['auto', 'none'].includes(compression)) {
    throw new RangeError('Invalid raster PDF limits or compression mode');
  }
  const deflate = compression === 'auto' && typeof CompressionStream === 'function';
  const offsets = [0, 0, 0];
  const pages = [];
  let offset = 0, state = 'open', busy = false, abortTask;

  function checkOpen() {
    if (state !== 'open') throw new Error('PDF sink is not open');
    if (busy) throw new Error('Another PDF operation is already in progress');
  }

  async function write(bytes) {
    if (state !== 'open') throw new Error('PDF write canceled');
    if (offset + bytes.length > maxOffset) throw new RangeError('PDF exceeds its cross-reference offset width');
    await writer.write(bytes);
    if (state !== 'open') throw new Error('PDF write canceled');
    offset += bytes.length;
  }

  const string = value => write(utf8.encode(value));

  async function beginObject(id) {
    offsets[id] = offset;
    await string(id + ' 0 obj\n');
  }

  async function object(id, contents) {
    await beginObject(id);
    await string(contents + '\nendobj\n');
  }

  function abort(reason) {
    if (abortTask) return abortTask;
    if (state === 'committing' || state === 'closed') {
      return Promise.reject(new Error('PDF commit already started'));
    }
    state = 'aborted';
    abortTask = Promise.resolve().then(() => writer.abort(reason));
    return abortTask;
  }

  async function execute(work) {
    busy = true;
    try {
      return await work();
    } catch (error) {
      if (state === 'committing') state = 'open';
      try { await abort(error); } catch { /* Preserve the original I/O error. */ }
      throw error;
    } finally {
      busy = false;
    }
  }

  async function imageBytes(page) {
    if (!deflate) {
      for (const bytes of rgbChunks(page)) await write(bytes);
      return;
    }
    const chunks = rgbChunks(page);
    const input = new ReadableStream({
      pull(controller) {
        const next = chunks.next();
        if (next.done) controller.close();
        else controller.enqueue(next.value);
      },
    });
    const reader = input.pipeThrough(new CompressionStream('deflate')).getReader();
    let done = false;
    try {
      while (!done) {
        const next = await reader.read();
        done = next.done;
        if (!done) await write(next.value);
      }
    } finally {
      if (!done) await reader.cancel().catch(() => {});
      reader.releaseLock();
    }
  }

  async function appendPage(page) {
    checkOpen();
    if (pages.length >= maxPages) throw new RangeError('PDF page limit reached');
    const prepared = preparePage(page, maxPagePixels);
    const { width, height, widthPt, heightPt } = prepared;
    await execute(async () => {
      if (!pages.length) {
        await string('%PDF-1.4\n');
        await write(binaryHeader);
      }
      const image = offsets.length, length = image + 1, commands = image + 2, sheet = image + 3;
      const filter = deflate ? ' /Filter /FlateDecode' : '';
      await beginObject(image);
      await string('<< /Type /XObject /Subtype /Image /Width ' + width + ' /Height ' + height +
        ' /ColorSpace /DeviceRGB /BitsPerComponent 8' + filter + ' /Length ' + length + ' 0 R >>\nstream\n');
      const start = offset;
      await imageBytes(prepared);
      const bytes = offset - start;
      await string('\nendstream\nendobj\n');
      await object(length, String(bytes));
      const stream = 'q\n' + widthPt + ' 0 0 ' + heightPt + ' 0 0 cm\n/Im0 Do\nQ\n';
      await object(commands, '<< /Length ' + stream.length + ' >>\nstream\n' + stream + 'endstream');
      await object(sheet, '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 ' + widthPt + ' ' + heightPt +
        '] /Resources << /XObject << /Im0 ' + image + ' 0 R >> >> /Contents ' + commands + ' 0 R >>');
      if (state !== 'open') throw new Error('PDF write canceled');
      pages.push(sheet);
    });
  }

  async function finish() {
    checkOpen();
    if (!pages.length) {
      const error = new Error('Cannot commit an empty PDF');
      try { await abort(error); } catch {}
      throw error;
    }
    return execute(async () => {
      await object(1, '<< /Type /Catalog /Pages 2 0 R >>');
      await beginObject(2);
      await string('<< /Type /Pages /Count ' + pages.length + ' /Kids [');
      for (let i = 0; i < pages.length; i += 128) {
        await string(pages.slice(i, i + 128).map(id => id + ' 0 R ').join(''));
      }
      await string('] >>\nendobj\n');
      const xref = offset;
      await string('xref\n0 ' + offsets.length + '\n0000000000 65535 f \n');
      for (let i = 1; i < offsets.length; i += 128) {
        await string(offsets.slice(i, i + 128).map(position => String(position).padStart(10, '0') + ' 00000 n \n').join(''));
      }
      await string('trailer\n<< /Size ' + offsets.length + ' /Root 1 0 R >>\nstartxref\n' + xref + '\n%%EOF\n');
      if (state !== 'open') throw new Error('PDF write canceled');
      state = 'committing';
      await writer.close();
      state = 'closed';
      return { pages: pages.length, bytes: offset };
    });
  }

  return { appendPage, finish, abort };
}
