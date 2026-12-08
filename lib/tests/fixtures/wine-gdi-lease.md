# Full-Wine initial Worker font lease fixture

Run `lib/tests/full-wine-gdi-memory.mjs` with `CHROME` and the pinned Wine PE
directories configured. Its normal synchronous outline/raster and worker
ownership probes run unchanged. This extra Chromium branch uses the full
pinned GDI32, not the compact GDI32 font-session fixtures.

The test dependency's real `DLL_PROCESS_ATTACH` opens only an explicitly
scoped virtual file. The browser broker verifies the actual process ID and
binds the envelope to the chosen fixture session ID. The read/close must
happen before the app entry sentinel. The app contains no font image and
does not import a registration API. It verifies the selected font identity
and copied bytes, retires the registration, draws real transparent text
into its own BGRX DIB, and emits the proof sentinel only after checking
ink, the counter, borders and deselection.

The browser tests a valid lease, absence, malformed font data, a foreign
session ID, a foreign PID, and a fresh valid lease afterward. The fixture
IDs and digest are checks, not authentication. These are isolated initial
Worker tests: no default hydration, descendant Worker support, global
enumeration, `GdiWaitForTextReady`, or Notepad readiness is implied.
