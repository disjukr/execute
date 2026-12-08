# Opt-in property-sheet header and page ownership only

The explicit `EXECUTE_PAGE_SHEET_ADMISSION_FIXTURE` build extends the existing
COMCTL page registry with a **private reservation object**, not an HWND or a
`PropertySheetW` implementation. The ordinary page-only DLL and its named
Create/Destroy APIs do not advertise these private exports. The public
dialog prerequisite remains red; see
[`comctl32-sheet-prereq`](../comctl32-sheet-prereq/README.md).

This profile validates the captured AMD64 96-byte modal header form: original
`HPROPSHEETPAGE` array, `nStartPage=0`, no sheet callback, ordinary owner
with known current guest thread/parent/top-level focus, a declared instance
and integer resource icon, literal caption, and
`PSH_NOCONTEXTHELP | PSH_USEICONID` with optional `PSH_NOAPPLYNOW`. It rejects
descriptor arrays, wild/stale page tokens, duplicate pages, foreign owner
thread, unused watermark/header inputs, and over-limit pages using the SDK's
MAXPROPPAGES bound. Header values and caption are copied synchronously from
readable authored guest buffers. No module icon/resource is resolved or
loaded and no real sheet window is created.

The same page registry lock first verifies the entire array and then reserves
every page together. Failed admission reserves none. Public Destroy
cannot steal reserved or adopted handles. Closing an unadopted reservation
rolls back to the caller with no RELEASE notification. An explicit private
adoption request revalidates its real owner first. Closing an adopted
reservation detaches the entire list before running guest RELEASE callbacks
in reverse order with no registry lock held. Both typed IDs and leases are
session/process local and nonreused; this fixture does not infer ownership
rules for native constructor failure or project its semantics onto arbitrary
Win32 property sheets.

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME --expect-no-reservation
```

Actual AMD64 callbacks prove no phantom ADDREF/RELEASE across reserve+rollback,
exact reverse once-only RELEASE at adoption teardown, and safe reentry after
all pages are already detached. A separate real guest thread is denied access
to the reservation and its pages. The original caller caption/array are
mutated while the adopted values stay owned. The actual owner is
destroyed before adoption, which makes adoption fail and leaves exactly one
caller RELEASE after rollback. The owner window in the probe is real but is
not modal, and there is no simulated DLGPROC, PSN_APPLY veto, native window,
host operation, public export, or install path.
