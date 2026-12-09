# Ordinary AMD64 DLL import failure and retry

The authored executable calls ordinary Win32 `LoadLibraryW` twice in the
same guest process. The root DLL (A) has a real eager PE import of
`retry-child.dll!RetryValue` (B). Initially a valid B DLL at that path exposes
a different symbol. On a subsequent read the ordinary in-memory filesystem
provider offers a corrected B at the *same* path. The root source bytes are
identical on both attempts. A control process loads the correct pair at once.

Strict expectation: the failed first load returns NULL and
`ERROR_PROC_NOT_FOUND` (127); neither newly introduced DLL is visible by a
borrowed module-name lookup. A second load succeeds; calling A's public probe
returns a sentinel that A observed during its own attach, and B sets it only
when it attaches. No failure-path handle is called or released. The test does
not examine mapping memory, internal reference counts, failed `DllMain`,
or unload.

A third process explicitly loads valid incomplete B before trying A. B's
public test exports confirm the attach sentinel and save a disposable owner
cookie. A must still fail with NULL / error 127, without publishing A's
name, rereading B, or disturbing the existing live B. After the failed
load, B must still resolve to the earlier owned handle and report the same
cookie through its public export. B resets that state on process detach,
so an unload/reload is not mistaken for retaining the original B.

```sh
node build.mjs /tmp/execute-import-retry-fixture
CHROME=/path/to/chromium node check-browser.mjs /path/to/runtime /tmp/execute-import-retry-fixture
```

On baseline `82914d1` the control passes (guest exit 42), but the first failed
load still publishes both module names and the second returns the same error
without asking for corrected B (guest exit 43). With B preloaded, stock
`7661519` returns 127 and leaves B live with its cookie, but still publishes
A (guest exit 44). Use `--known-gap` to assert these stock results. The
default asserts the corrected behavior and is expected to fail on stock.
