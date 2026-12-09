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
not examine mapping memory, reference counts, failed `DllMain`, or unload.

```sh
node build.mjs /tmp/execute-import-retry-fixture
CHROME=/path/to/chromium node check-browser.mjs /path/to/runtime /tmp/execute-import-retry-fixture
```

On baseline `82914d1` the control passes (guest exit 42), but the first failed
load still publishes both module names and the second returns the same error
without asking for corrected B (guest exit 43). Use `--known-gap` to assert
that exact historical behavior. The default asserts the corrected behavior
and is expected to fail on that baseline.
