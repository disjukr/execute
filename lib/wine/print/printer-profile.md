# Explicit guest PDF printer identity and metadata

`printer-profile.c` is an isolated, read-only Winspool metadata provider.
It is not linked as a guest Winspool DLL, does not register a printer or
default, and never accesses Windows print services or the host filesystem.

- The embedding caller owns one provider per guest, initially zeroed. It
  may explicitly configure one local virtual PDF identity (stable nonzero
  device ID, well-formed UTF-16 canonical name, portrait paper dimensions
  and printable margins in tenths of millimeters, positive X/Y DPI). It can
  instead supply no profile, in which case every open fails. Configuration
  takes an immutable copy and cannot change while the provider is active.
- Serialized open/close uses the canonical name and opaque typed handles
  bound to provider identity, epoch, and generation. Multiple handles to the
  same profile are distinct. Closed, cross-provider and prior-epoch handles
  are rejected. A runtime adapter must own the Windows guest HANDLE mapping,
  validate guest buffers and names, use canonical name comparison matching
  Windows, enforce access checks, and serialize calls to this C core.
- `GetPrinterW` level 4 metadata carries a local name and attributes with no
  server. `GetPrinterDriverW` level 1 carries the virtual Raster PDF driver
  name only. Both support byte-size probing, leave short buffers untouched,
  and put NUL-terminated strings inside the caller's correctly aligned guest
  memory. Higher levels reject: there are no native printer driver files
  to report. The specific driver level used by real Notepad is not confirmed.
- The typed `DEVMODEW` query supplies the defined portrait paper dimensions
  and independent X/Y resolution, no private bytes. The physical metric
  query converts the whole sheet and printable rectangle to pixel
  coordinates using the respective DPI. It does not create a GDI context.
- To attach this to the raster PDF service, provide an opt-in destination
  transaction and a printer DC that snapshots real full-sheet RGBA pages.
  Do not claim any Winspool/GDI printing capability until those calls reach
  that actual destination. This provider alone only verifies metadata.

Run from the repository root with a built Execute runtime:

    ZIG=zig node lib/wine/print/test-metadata.mjs /path/to/runtime

The driver and printer layouts are verified from an actual AMD64 Windows
guest executable, including Korean UTF-16 names, exact size queries, bad
alignment, short buffer preservation, metric output at asymmetric DPI and
handle exhaustion/reuse, shutdown and cross-provider ownership.

Contracts: [GetPrinterW](https://learn.microsoft.com/en-us/windows/win32/printdocs/getprinter),
[GetPrinterDriverW](https://learn.microsoft.com/en-us/windows/win32/printdocs/getprinterdriver),
[DRIVER_INFO_1W](https://learn.microsoft.com/en-us/windows/win32/printdocs/driver-info-1).
