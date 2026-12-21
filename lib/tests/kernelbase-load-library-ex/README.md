# Guest KernelBase LoadLibraryExW

The fixture exercises the AMD64 loader through ordinary KernelBase and
API-set imports. The process can select the application directory, directories
registered through `AddDllDirectory` or `SetDllDirectory`, and System32.
`SetDefaultDllDirectories` applies to subsequent unqualified searches.
An explicit `LoadLibraryExW` search mask overrides it. The default-directories
mask includes all three groups. A fully qualified path with
`LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR` puts the loaded DLL's directory first
when resolving its dependencies.
With `LOAD_LIBRARY_SEARCH_SYSTEM32`, a fully qualified drive path selects
that file directly. Its unqualified dependencies still use System32.

Each added directory has a separate cookie, including repeated additions
of the same path. Removing the final cookie excludes that directory from
later searches. The browser tests use the same basename in application,
user and system directories and check transitive imports under the selected
mask. The fixture supplies its own DLL images in memory.

For a bare name, the altered search has no directory to substitute and
uses the regular guest search. For an absolute drive path, the explicitly
loaded DLL's directory takes the place of the application directory when
resolving its static dependencies. Relative paths containing directory
separators remain unsupported with this flag.
Other search modes and unsupported flag combinations
are rejected explicitly. A non-NULL reserved file field is invalid. The
guest loader's existing MAX_PATH name bound and trailing ASCII-space rule
apply. A fixture DLL loaded with `LOAD_LIBRARY_AS_DATAFILE` exposes its
embedded resource through a tagged handle that is released with `FreeLibrary`.
The probe checks that the DLL and its dependency stay out of the executable
module list and that its exported function cannot be resolved.

The two authored AMD64 EXEs import through actual KernelBase and the
libraryloader API set. The same basename resolves to two distinct guest
libraries, each linked to same-named but different helper implementations.
An absolute altered-search-path load binds a fresh static dependency to the
copy next to the explicitly loaded DLL, ahead of a competing app-directory copy.
The fixtures ensure DllMain has run exactly once for a shared module identity,
validate errors and NTSTATUS, and insert a real restricted dependency miss
after its user-directory counterpart is loaded; it must remain a miss.
The browser tests use actual process and broker Workers with an authored
in-memory catalog. The Node test also records all mount requests and shows
there is neither repeated mapping nor fallback.

```sh
D=lib/tests/kernelbase-load-library-ex
node "$D/build.mjs" /tmp/execute-load-library-ex-fixtures
node "$D/check.mjs" /path/to/old /tmp/execute-load-library-ex-fixtures stock
node "$D/check.mjs" /path/to/new /tmp/execute-load-library-ex-fixtures
CHROME=chromium node "$D/check-browser.mjs" /path/to/old /tmp/execute-load-library-ex-fixtures stock
CHROME=chromium node "$D/check-browser.mjs" /path/to/new /tmp/execute-load-library-ex-fixtures
node "$D/compare-ordinals.mjs" /path/to/old /path/to/new
```
