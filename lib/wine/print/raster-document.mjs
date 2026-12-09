import { createRasterPdfSink } from './raster-pdf.mjs';
import { snapshotPrintPage } from './page-surface.mjs';

// A writer is the one-shot transaction, even across guest print services.
const usedWriters = new WeakSet();

function requireToken(value, label) {
  if ((typeof value !== 'object' && typeof value !== 'function') || value === null) {
    throw new TypeError('Expected an opaque ' + label + ' token');
  }
}

function token() {
  return Object.freeze(Object.create(null));
}

// One instance per guest/print service. The bridge owns DC tokens and maps them
// to its native guest handles. No DC, destination, or printer is registered here.
export function createRasterPrintService(pdfOptions) {
  const active = new WeakMap();

  function current(dc, document) {
    const job = active.get(dc);
    if (!job || job.document !== document) throw new Error('No matching print document for this DC');
    return job;
  }

  function releaseIfDone(job) {
    if (job.pending || !['aborted', 'completed'].includes(job.state)) return;
    job.signal?.removeEventListener('abort', job.onCancel);
    active.delete(job.dc);
  }

  function rollback(job, reason) {
    job.state = 'aborting';
    job.page = undefined;
    job.cancelReason = reason;
    job.rollback = job.sink.abort(reason).finally(() => {
      job.state = 'aborted';
      releaseIfDone(job);
    });
    return job.rollback;
  }

  async function fail(job, error) {
    try {
      await (job.rollback ?? rollback(job, error));
    } catch { /* A failed rollback must not replace the caller's print error. */ }
  }

  function beginDocument(dc, writer, { signal } = {}) {
    requireToken(dc, 'device context');
    requireToken(writer, 'destination writer');
    if (active.has(dc)) throw new Error('Device context already owns a print document');
    if (usedWriters.has(writer)) throw new Error('Destination writer already belongs to a print document');
    if (signal !== undefined && !(signal instanceof AbortSignal)) throw new TypeError('Expected an AbortSignal');
    signal?.throwIfAborted();
    for (const method of ['write', 'close', 'abort']) {
      if (typeof writer[method] !== 'function') throw new TypeError('Expected a transactional PDF byte writer');
    }

    signal?.throwIfAborted();

    const job = { dc, document: token(), state: 'document', signal, pageCount: 0 };
    job.sink = createRasterPdfSink({
      write: bytes => writer.write(bytes),
      close() {
        // There is no asynchronous gap between this transition and starting commit.
        job.state = 'committing';
        return writer.close();
      },
      abort: reason => writer.abort(reason),
    }, pdfOptions);
    job.onCancel = () => {
      if (job.state === 'committing' || job.state === 'completed' || job.rollback) return;
      rollback(job, signal.reason).catch(() => {});
    };
    signal?.addEventListener('abort', job.onCancel, { once: true });
    active.set(dc, job);
    usedWriters.add(writer);
    return job.document;
  }

  function beginPage(dc, document) {
    const job = current(dc, document);
    if (job.state !== 'document') throw new Error('Print document cannot begin a page in its current state');
    job.page = token();
    job.state = 'page';
    return job.page;
  }

  async function stagePage(dc, document, page, prepare) {
    const job = current(dc, document);
    if (job.state !== 'page' || job.page !== page) throw new Error('No matching open print page');
    job.state = 'writing-page';
    job.pending = true;
    try {
      await job.sink.appendPage(prepare());
      if (job.rollback) throw job.cancelReason;
      job.page = undefined;
      job.pageCount++;
      job.state = 'document';
    } catch (error) {
      const reason = job.rollback ? job.cancelReason : error;
      await fail(job, reason);
      throw reason;
    } finally {
      job.pending = false;
      releaseIfDone(job);
    }
  }

  function endPage(dc, document, page, raster) {
    return stagePage(dc, document, page, () => raster);
  }

  function endSurfacePage(dc, document, page, surface) {
    // Check the job and page before allocating a whole sheet, then copy it
    // synchronously before the writer can yield or the renderer can repaint.
    return stagePage(dc, document, page, () => snapshotPrintPage(surface));
  }

  async function endDocument(dc, document) {
    const job = current(dc, document);
    if (job.state !== 'document') throw new Error('Print document is not ready to end');
    job.state = 'finishing';
    job.pending = true;
    try {
      if (!job.pageCount) throw new Error('Cannot commit a print document without completed pages');
      const summary = await job.sink.finish();
      job.state = 'completed';
      return summary;
    } catch (error) {
      const reason = job.rollback ? job.cancelReason : error;
      await fail(job, reason);
      throw reason;
    } finally {
      job.pending = false;
      releaseIfDone(job);
    }
  }

  async function abortDocument(dc, document, reason = new Error('Print document canceled')) {
    const job = current(dc, document);
    if (job.state === 'committing' || job.state === 'completed') throw new Error('Print commit already started');
    await (job.rollback ?? rollback(job, reason));
  }

  return { beginDocument, beginPage, endPage, endSurfacePage, endDocument, abortDocument };
}
