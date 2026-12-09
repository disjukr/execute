# Opt-in guest raster print lifecycle

The runtime may instantiate `createRasterPrintService(pdfOptions)` once per
guest. This module does not install a printer, attach a GDI DC to the
runtime, or open a destination. The caller supplies a fresh transactional
writer selected by the user or embedding application; it stages bytes privately
through `write`, atomically publishes only on successful `close`, and discards
everything on `abort`. A concurrent or rejected I/O operation must not make
staged data visible. A writer instance is single-use across guest services.

- `beginDocument(dc, writer, { signal }?)` binds one document to a private DC
  identity (an object supplied by the bridge, not a guest handle number).
- `beginPage(dc, document)` returns an opaque page identity. Only that DC,
  document and page may complete it. A DC cannot open a second document while
  an operation or its rollback is still running.
- `await endPage(dc, document, page, raster)` stages a completed sheet. Supply an
  immutable whole-sheet packed top-down straight-alpha RGBA snapshot, plus
  pixel size and paper size in tenths of millimeters. Keep the snapshot
  immutable until EndPage settles; processing applies backpressure. The GDI
  bridge must first normalize bottom-up or BGRX raster surfaces and apply page
  geometry and margins. No completed page may be used twice.
- For a BGRX renderer, `createPrintPageSurface` creates a white backing for the
  printable rectangle only. Sheet pixels and physical paper sizes are supplied
  separately. The caller draws within the rectangle using its offset, stride
  and row direction; the surface does not implement GDI drawing or app clip
  state. `endSurfacePage` checks job/page ownership, copies the printable
  pixels onto a white whole sheet, then passes that independent snapshot to
  the same transaction as `endPage`. The unused BGRX byte is never alpha.
  The mutable backing need not remain unchanged after the call starts.
  This adapter does not define a printer DC, call a host printer or pick an
  output sink.
- `await endDocument(dc, document)` is the sole publication path: it requires at
  least one completed page and no unfinished page. It returns page/byte
  counts. Invalid raster, limits, sink failure, or a zero-page finish rolls
  back the entire document. Calls with mismatched/stale handles fail without
  disturbing the legitimate job.
- `await abortDocument(dc, document, reason?)` or the supplied AbortSignal
  cancels before publication starts, even during page writing or trailer
  preparation. The adapter must permit abort while a staging write is in
  flight. After the call to the writer's irreversible `close` begins, abort
  cannot claim to roll back. A failed `close` must not expose partial output.

A guest GDI adapter still needs to provide a real printer raster DC, allocate
handle identities and paper metrics, marshal the page snapshot, and translate
errors/statuses. To safely dispose a DC, it has to cancel its document, await
in-flight operations, then release its DC identity. No default device, spooler,
print dialog or host forwarding is configured here.

Run from the repository root with Poppler on PATH:

    node --test lib/wine/print/{page-surface,raster-document,raster-pdf}.test.mjs
