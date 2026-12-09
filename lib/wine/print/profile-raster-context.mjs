import { createPrintPageSurface } from './page-surface.mjs';
import { createRasterPrintService } from './raster-document.mjs';

const maxShort = 0x7fff, maxRasterPixels = 64_000_000;
const toPixels = (tenthMm, dpi) => Math.floor((tenthMm * dpi + 127) / 254);

function axis(size, lead, trail, dpi) {
  // Match the fixed portrait profile's physical axis constraints and nearest
  // pixel conversion in printer-profile.c; no user-supplied DEVMODE parsing.
  if (![size, lead, trail, dpi].every(Number.isSafeInteger) ||
      size < 11 || size > maxShort || dpi <= 0 || dpi > maxShort ||
      lead < 0 || trail < 0 || lead + trail >= size || (size - lead - trail) * dpi < 254) {
    throw new RangeError('Invalid fixed print profile axis');
  }
  const pixels = toPixels(size, dpi), start = toPixels(lead, dpi), end = toPixels(size - trail, dpi);
  if (end <= start || end > pixels) throw new RangeError('Invalid fixed print profile pixel bounds');
  return { pixels, start, end };
}

function profileLayout(profile, maxPagePixels) {
  const { paperWidthTenthMm, paperHeightTenthMm, margins, xDpi, yDpi } = profile ?? {};
  const { left, top, right, bottom } = margins ?? {};
  const x = axis(paperWidthTenthMm, left, right, xDpi), y = axis(paperHeightTenthMm, top, bottom, yDpi);
  if (!Number.isSafeInteger(maxPagePixels) || maxPagePixels <= 0 || maxPagePixels > maxRasterPixels ||
      x.pixels > Math.floor(maxPagePixels / y.pixels)) {
    throw new RangeError('Fixed print profile exceeds its raster bound');
  }
  return Object.freeze({
    width: x.pixels, height: y.pixels,
    printable: Object.freeze({ left: x.start, top: y.start, right: x.end, bottom: y.end }),
    paperWidthTenthMm, paperHeightTenthMm, xDpi, yDpi,
  });
}

// One private, fixed-profile logical context. The embedding still owns its
// actual guest HDC and supplies the already-selected destination writer.
export function createProfileRasterContext(profile, { maxPagePixels = maxRasterPixels, ...pdfOptions } = {}) {
  const layout = profileLayout(profile, maxPagePixels);
  const print = createRasterPrintService({ ...pdfOptions, maxPagePixels });
  const dc = {};
  let live;

  function current(document) {
    if (!live || live.document !== document) throw new Error('No matching profile print document');
    return live;
  }

  function clear(job) {
    if (live === job) live = undefined;
  }

  function beginDocument(writer) {
    const document = print.beginDocument(dc, writer);
    live = { document };
    return document;
  }

  async function beginPage(document) {
    const job = current(document);
    if (job.page || job.finishing) throw new Error('Profile print document cannot begin a page now');
    const page = print.beginPage(dc, document);
    try {
      const surface = createPrintPageSurface(layout, { maxPagePixels });
      job.page = { page, surface, writing:false };
      return Object.freeze({ page, pixels:surface.pixels, stride:surface.stride });
    } catch (error) {
      try { await print.abortDocument(dc, document, error); }
      catch { /* A failed abort cannot replace the initiating error. */ }
      clear(job);
      throw error;
    }
  }

  async function endPage(document, page) {
    const job = current(document);
    const owned = job.page;
    if (!owned || owned.page !== page || owned.writing) throw new Error('No matching open profile print page');
    owned.writing = true;
    try {
      await print.endSurfacePage(dc, document, page, owned.surface);
      job.page = undefined;
    } catch (error) {
      clear(job);
      throw error;
    }
  }

  async function endDocument(document) {
    const job = current(document);
    if (job.page || job.finishing) throw new Error('Profile print document is not ready to end');
    job.finishing = true;
    try { return await print.endDocument(dc, document); }
    finally { clear(job); }
  }

  async function abortDocument(document, reason) {
    const job = current(document);
    await print.abortDocument(dc, document, reason);
    clear(job);
  }

  return Object.freeze({ layout, beginDocument, beginPage, endPage, endDocument, abortDocument });
}
