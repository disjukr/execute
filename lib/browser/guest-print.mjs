import { createProfileRasterContext } from "../wine/print/profile-raster-context.mjs";

// One launch-owned virtual queue. Jobs are isolated by process and guest DC.
export function guestPrint(provider, signal) {
  const { name, xDpi, yDpi, paperWidthTenthMm, paperHeightTenthMm, margins } = provider;
  if (typeof name !== "string" || !name || name.length >= 32 || /[\\/\0]/.test(name) ||
      typeof provider.openPDF !== "function") throw new TypeError("Invalid guest printer");
  const profile = { xDpi, yDpi, paperWidthTenthMm, paperHeightTenthMm, margins: { ...margins } };
  const rasterOptions = { maxPagePixels: 4_000_000 };
  createProfileRasterContext(profile, rasterOptions); // Validate before creating workers.
  const record = new ArrayBuffer(104);
  const view = new DataView(record);
  view.setBigUint64(0, 1n, true);
  for (let i = 0; i < name.length; i++) view.setUint16(8 + 2 * i, name.charCodeAt(i), true);
  [paperWidthTenthMm, paperHeightTenthMm, margins.left, margins.top, margins.right, margins.bottom]
    .forEach((value, i) => view.setInt32(72 + 4 * i, value, true));
  view.setInt16(96, xDpi, true);
  view.setInt16(98, yDpi, true);

  const jobs = new Map();
  async function discard(key, job, reason) {
    if (jobs.get(key) !== job) return;
    jobs.delete(key);
    if (job.document) await job.context.abortDocument(job.document, reason);
  }
  function close(pid, reason) {
    for (const [key, job] of jobs)
      if (pid === undefined || job.pid === pid) void discard(key, job, reason).catch(() => {});
  }
  signal.addEventListener("abort", () => close(undefined, signal.reason), { once: true });
  return {
    close,
    async request(pid, { action, dc, title, bytes }) {
      if (signal.aborted) return { status: 1223 };
      if (action === 0) return { status: 0, profile: new Uint8Array(record) };
      const key = pid + ":" + dc;
      const job = jobs.get(key);
      if (action === 1) {
        if (job || !dc || jobs.size >= 16 || typeof title !== "string") return { status: 87 };
        const context = createProfileRasterContext(profile, rasterOptions);
        const opening = { pid, context };
        jobs.set(key, opening);
        let writer;
        try {
          writer = await provider.openPDF(title, signal);
          if (!writer || signal.aborted || jobs.get(key) !== opening) {
            await writer?.abort(signal.reason);
            if (jobs.get(key) === opening) jobs.delete(key);
            return { status: 1223 };
          }
          opening.document = context.beginDocument(writer);
          return { status: 0 };
        } catch (error) {
          if (jobs.get(key) === opening) jobs.delete(key);
          try { await writer?.abort(error); } catch {}
          return { status: 29 };
        }
      }
      if (!job?.document) return { status: 6 };
      try {
        if (action === 2) {
          if (!(bytes instanceof Uint8Array)) return { status: 87 };
          const { page, pixels } = await job.context.beginPage(job.document);
          if (pixels.length !== bytes.length) throw Error("Guest printable area mismatch");
          pixels.set(bytes);
          await job.context.endPage(job.document, page);
        } else if (action === 3) {
          await job.context.endDocument(job.document);
          jobs.delete(key);
        } else if (action === 4) {
          await discard(key, job, Error("Guest aborted the print job"));
        } else return { status: 87 };
        return { status: 0 };
      } catch {
        await discard(key, job, Error("Guest print job failed")).catch(() => {});
        return { status: 29 };
      }
    },
  };
}
