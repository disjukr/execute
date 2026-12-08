# Guest print boundary

This directory contains isolated building blocks: portable metadata, an
[opt-in printer identity provider](printer-profile.md), and an
[explicit document lifecycle](raster-document.md) that stages actual raster PDF
output when given a destination writer. None of these blocks registers a
printer, enables a comdlg32/Winspool override, or exposes test helper symbols as
Win32 APIs. Run the isolated AMD64 guest fixtures against a built runtime:

    ZIG=zig node lib/wine/print/test-metadata.mjs /path/to/runtime

It checks unaligned and truncated DEVMODEW spans, UTF-16 DEVNAMES offsets and
terminators, untouched output on failure, custom paper size, orientation, and
both PAGESETUPDLGW units, as well as scoped printer handles, ABI metadata layout,
and physical printer metrics. Driver-private bytes are bounded but not
interpreted. A backend supplies the profile; none of these components selects
a printer or provides defaults.

## Proposed end-to-end path

1. Introduce an explicitly configured browser PDF destination rather than a
   forwarded Windows printer. Provide a stable guest device ID, paper profiles,
   printable bounds, DPI, and capabilities. Without a configured destination,
   return the appropriate no-printer result. Lock input HGLOBAL blocks, bound
   reads with GlobalSize, and never interpret foreign private DEVMODE data.
   Final hDevMode and hDevNames remain caller-owned movable HGLOBALs. Change
   caller outputs only after both handles and the result are ready; free
   temporary HGLOBALs on cancel, allocation failure, or reset.
2. Implement guest Winspool handles over those profiles, scoped to the calling
   guest. GetPrinterDriverW should support only understood levels and honor
   its buffer-size query/retry contract. Strings in the returned structure
   must point inside the caller's guest buffer, not at native Windows memory
   or pretend host driver files. Keep this path separate from COM IFileDialog.
3. Extend the Wine GDI handle/physical-device layer with a printer device
   distinct from a window or memory bitmap DC. Use profile-specific
   GetDeviceCaps (printable/physical bounds and resolution); an information
   context is query-only. Retain the application's DC transforms, clips, fonts
   and object references. Implement StartDocW, repeated StartPage/EndPage, and
   EndDoc, with failure/abort and DeleteDC/guest teardown paths. Invoke
   SetAbortProc callbacks on the guest thread without holding DC/job locks.
   Do not report print success before the configured sink has accepted the job.
4. Capture raster pages through the guest renderer into a real multipage PDF.
   After EndPage, retain immutable page data; bound uncommitted page memory and
   release buffers after writing, cancellation, or abandonment. Base PDF page
   boxes on physical dimensions rather than CSS or screen pixels. Let the user
   select a guest output file/download; do not silently transmit a job to a
   host printer. Vector/text output can follow once the lifecycle is verified.

A real PrintDlgExW cancellation returns the corresponding dwResultAction;
capability failures must not be reported as successful cancellation. A canceled
PageSetupDlgW leaves extended error zero, unlike an actual failure. Resolve
absent unit flags using the guest locale. Do not invent a default device merely
to satisfy an eager import.

An integration fixture should select the configured destination, print two
visibly different pages with text and clipping, verify the PDF page boxes, and
render both pages. Separately test return-default with and without a
destination, small Winspool buffers, off-order calls, AbortDoc, failed
publication, cross-guest handles, and teardown while a dialog is pending.

Win32 contracts: [DEVMODEW](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodew),
[DEVNAMES](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-devnames),
[PAGESETUPDLGW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-pagesetupdlgw).
