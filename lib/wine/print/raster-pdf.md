# Explicit raster PDF destination

The createRasterPdfSink(writer, options) function makes a PDF from
caller-provided whole-sheet raster pages. The caller owns destination selection,
preview and permissions, the printer DC, page geometry/margins, and any guest
file publication. No printer is registered or selected here. No web/host API is
called to print, upload, or save a file.

- A page contains pixel width and height, packed top-down straight-alpha rgba,
  and paperWidthTenthMm / paperHeightTenthMm. The printer raster layer
  normalizes BGRX, bottom-up buffers, and page layout before handing them over.
  Paper size controls the PDF MediaBox independently of raster DPI.
- Keep the input immutable until appendPage resolves. Pages are streamed using
  bounded RGB chunks and the writer's backpressure. Alpha is composited onto
  white paper. Browser CompressionStream supplies lossless Flate when present;
  the "none" compression mode or its absence uses uncompressed image data.
  This is a raster PDF, not selectable text or an EMF/vector recording.
- The writer exposes asynchronous write(bytes), close(), and abort(reason).
  The destination adapter must discard partial data on abort; successful close
  is the publication boundary. Only one append or finish can be in flight.
  Cancellation remains possible before close starts, not during or after an
  irreversible close. A zero-page or failed job is not committed.
- The optional maxPagePixels and maxPages limit resources accepted from a guest,
  not physical printer capabilities. The sink retains object offsets and page
  references, not entire prior page images.

Run with pdfinfo and pdftoppm on PATH:

    node --test lib/wine/print/raster-pdf.test.mjs

The tests independently render compressed and uncompressed PDFs and check two
differently oriented page boxes, RGB and alpha pixels, object offsets, staging
chunk size, invalid input, failures, and cancellation. The same module has also
been exercised in headless Chromium with a browser WritableStream and rendered
by Poppler.
