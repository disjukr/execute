# Scoped guest Shell32 ordinal 778 probe

This is an explicit AMD64 diagnostic variant of the full guest Shell32. The
ordinary Execute build, DLL selection, Windows registry, and Notepad/COMDLG32
are unchanged. The diagnostic builds the same normal Shell32 source, pinned
Wine fragments, and peers, and adds ordinal #778 without a named alias.
It uses the selected guest Propsys, not a native host COM service.

There is no eager dependency on Propsys. Only after selecting a configured
nonempty property string with the required `prop:` prefix does the ordinal
lazily load guest `propsys.dll` and find the named parser. A successful
loader reference is retained for the process, so returned COM vtables stay
valid beyond the call. Missing and malformed association values do not load
the module; the parser's own errors are propagated unchanged. Chromium and
Node prove old Shell exports still work when no Propsys is supplied.
The PE comparison checks that the existing named/ordinal ABI is preserved,
with an additional kernel32 `LoadLibraryW` import but no added dependency DLL.

The paired test Propsys capsule implements the parser and key-store interfaces;
it is not a blanket replacement for the installed application's other
Propsys imports. For an installed-app diagnostic, explicitly select this
Shell32 and leave the rest of its tested DLL routing intact first. Record
other missing imports separately.

## Verified native seam

On the inspected Windows 11 10.0.26100.9949, Shell32 ordinal 778 forwards to
`Windows.Storage.dll!AssocGetPropListForExt` (named export #91). Its AMD64
call site and callee agree on `HRESULT (PCWSTR, REFPROPERTYKEY, REFIID, void **)`.
The callee clears the output, validates the complete key, creates an
association object initialized with `ASSOCF_INIT_DEFAULTTOSTAR`, queries its
internal string interface, and passes the selected text and requested IID to
Propsys. PreviewDetails uses property key
`{c9944a21-a406-48fe-8225-aec7e24c211b}, 8`, registry value
`PreviewDetails`, then secondary value `Details` on lookup failure. This
internal string interface is distinct from both public `IQueryAssociations`
and the result interface.

The installed COMDLG32 caller requests
`IPropertyKeyStore {75bd59aa-f23b-4963-aba4-0b355752a91b}`. Its helper reads
the returned source via `GetKeyCount` and `GetKeyAt`, builds a separate store
(Propsys ordinal 408), and queries individual property descriptions, so a
public `IPropertyDescriptionList` pointer is not an interchangeable substitute.
The AMD64 fixture separately verifies real typed reads and cross-interface COM
identity/lifetime. Its consumer probe also composes the same Shell and Propsys
capsules in one process: it resolves the selected module's named
`PSGetPropertyDescription` and ordinal #408, makes a separate empty mutable
store, and consumes a second association source through the exact typed key
store. Following the inspected normal-key path at COMDLG32 RVA 0x34f60, it
queries `GetTypeFlags(PDTF_ISINNATE)`, releases each description, then checks
membership before appending. The ordered source contains Title, Size, Title,
Author and DateModified; the retained sink contains only Title then Author
after the source is released. This is proof for that scoped producer/consumer
contract, not execution of native COMDLG, its special cases, or any dialog UI.

Official references: [Microsoft Windows SDK ABI bindings](https://raw.githubusercontent.com/microsoft/windows-rs/master/crates/libs/windows/src/Windows/Win32/UI/Shell/mod.rs#L33722),
[association arrays](https://learn.microsoft.com/en-us/windows/win32/shell/fa-associationarray),
[registered property lists](https://learn.microsoft.com/en-us/windows/win32/properties/building-property-handlers-property-lists).

## Supported guest subset

Opens only explicitly provided guest HKCR classes using KEY_QUERY_VALUE. An
ordinary extension uses its registered default ProgID, then
`SystemFileAssociations\.extension`, then `*`; an explicit ProgID uses
that class then `*`. It checks all those classes for `PreviewDetails`
before considering `Details`, and passes the selected terminated REG_SZ
unchanged to Propsys. Missing values fall through; denial, malformed data, and
a failure from the selected parser do not. This intentionally does not claim
native HRESULT parity for absent/denied/malformed associations or implement
the internal association object, modern UserChoice activation, perceived
types, other selector keys, registry merging, expansion, property handlers,
or native profile defaults. It never invokes a handler or writes registry data.

## Reproduction

With a standard Execute runtime build, the Zig executable on PATH, and a
separately built guest Propsys capsule with IPropertyKeyStore and
`PSGetPropertyDescription`:

```sh
node lib/wine/shell-associations/build.js /tmp/shell-associations
node lib/tests/shell-associations/check.mjs RUNTIME /tmp/shell-associations PROPSYS_DLL
CHROME=/path/to/chromium node lib/tests/shell-associations/check-browser.mjs RUNTIME /tmp/shell-associations PROPSYS_DLL
```

The build writes the full diagnostic `shell32.dll` and its fixture EXE to
the explicitly supplied output directory. Do not point it at a shipping
assets directory. Use an isolated diagnostic launch catalog to map that file as
logical `shell32.dll`. Do not replace the native COMDLG32 or rewrite default
module selection to try this probe.

The Node test verifies the ordinary Shell32 still fails its ordinal binding and
the explicit variant works through real AMD64 guest ABI. The Chromium test
uses the actual browser process group and guest registry provider with a
fixture map. Both exercise lazy loading from the explicit DLL catalog and
from a higher-priority fixture-backed system path over the ordinary loader
transport. Neither test executes the installed Windows DLLs or reads the
Windows registry.

## Explicit three-provider composition

The existing diagnostic builder accepts both options together; it emits one
Shell32 PE with #778, named #317, #903, #71 and the fixture-only retire
export. The ordinary/default Shell stays unchanged. The PE contract tests
compare all other named and ordinal exports and all declared imports
against their ordinary or association-only sibling. COMCTL and Propsys
are resolved only where their individual contracts require.

```sh
node lib/wine/shell-associations/build.js /tmp/shell-combined --storage-recent --image-lists
node lib/wine/shell-associations/build.js /tmp/shell-associations
node lib/wine/property-system/build.js /tmp/guest-propsys
node lib/wine/comctl32-capsule/build.mjs /tmp/guest-comctl.dll --alpha-draw
node lib/tests/shell-associations/check.mjs RUNTIME /tmp/shell-combined /tmp/guest-propsys/propsys.dll --combined
CHROME=/path/to/chromium node lib/tests/shell-associations/check-browser.mjs RUNTIME /tmp/shell-combined /tmp/guest-propsys/propsys.dll /tmp/guest-comctl.dll GDI_ALPHA_PE
node lib/tests/shell-associations/check-storage-recent.mjs RUNTIME /tmp/shell-associations /tmp/shell-combined --image-lists
CHROME=/path/to/chromium node lib/tests/shell-associations/check-browser.mjs RUNTIME /tmp/shell-combined --storage-recent
CHROME=/path/to/chromium node lib/wine/comctl32-capsule/check.mjs RUNTIME /tmp/guest-comctl.dll /tmp/shell-combined/shell32.dll --compact-alpha GDI_ALPHA_PE
```

Here `RUNTIME` is a matching guest test build and `GDI_ALPHA_PE` is its
`assets/gdi32-compact-alpha-fixture.dll`, built with
`--with-tests --with-compact-gdi-alpha-fixture`. Never supply installed or
tripwire DLLs. The ownership probe retains the same genuine 32/16px
borrowed pair and an explicit IImageList reference during both #778
association-to-Propsys consumer routes in Chromium. It verifies checked
dimensions/counts, no premature Propsys loading, borrowed destruction
denial, live identity through the consumer sequence, and correct final
retirement/refcount. The separate COMCTL probe draws the pair through
ordinary ImageList_Draw into actual compact HWNDs and checks exact pixels
of the same combined Shell PE. The #903 test runs independently against
that same Shell with its existing opt-in sink and confirms that disabled,
denied, child and canceled activity do not enter guest recent history.

This only composes those known providers; it does not install a default
DLL or boot native Notepad. The audited native COMDLG eager Shell imports
still require #2000, #921, #787, #761, #77, #850 and #95; in particular the
scalar warning precursor does not implement the #2000 native dialog and
link policy, and #71 does not provide #77's whole icon cache behavior.
The specific compact alpha COMCTL used here still lacks #16, #341,
PropertySheetW, CreateToolbarEx and InitCommonControlsEx. The six-property
Propsys subset is not proof of native metadata or every delayed import.

## Scoped date defaults: named native ordinal 317

The opt-in build also exposes `SHAddDefaultPropertiesByExt(PCWSTR,IPropertyStore*)`
with the inspected native named ordinal 317. The installed COMDLG32 has three
sites that pass an extension and an existing property store; their callers
ignore the HRESULT, but the guest implementation returns real failure and
does not take that as permission to pretend to work.

This slice supports only the two documented date defaults:
`System.Document.DateCreated` and `System.Photo.DateTaken`. An explicitly
configured guest HKCR extension chooses a ProgID's `SetDefaultsFor`;
only a missing value falls back to the wildcard. The selected list must
contain just supported bare canonical names. A list containing
`System.Author` (or any other unsupported member) fails before calling the
store instead of inventing a user identity or applying partial defaults.
The standard guest's loaded compact NTDLL UTC clock is required, as is a
loaded guest COM variant-clear routine. The diagnostic does not send an
unrecognized system call through a filesystem-supplied NTDLL. Compact
clock identity comes from the current runtime's registered built-in
module source convention; it is not a trust assertion about arbitrary PE
images.

Each missing property receives the live UTC `VT_FILETIME`. Existing
properties are preserved, caller-owned GetValue results are cleared, and
actual failed GetValue/SetValue calls propagate. The function never calls
Commit and does not write registry/filesystem data or modify the host
profile. This does not implement Windows desktop association overrides,
identity or the entire native Property System. Native scope references:
[SHAddDefaultPropertiesByExt](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl/nf-shobjidl-shadddefaultpropertiesbyext),
[IPropertyStore GetValue](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertystore-getvalue),
[IPropertyStore SetValue](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertystore-setvalue).

```sh
node lib/tests/shell-associations/check-default-properties.mjs RUNTIME DIAGNOSTIC
CHROME=/path/to/chromium node lib/tests/shell-associations/check-browser.mjs RUNTIME DIAGNOSTIC --defaults
```

The date fixture is a typed guest IPropertyStore and verifies the documented
keys, values, retained prior objects, callback counts and no Commit. Node
pins the existing browser clock boundary to a known leap-day UTC FILETIME;
Chromium uses its live configured clock. Use `--no-clock` with an older
runtime for the expected clean-failure probe. The diagnostic's `tests/`
directory contains allocator/clock-provenance fixture peers, not modules to
load into the installed application.

## Explicit guest storage-recent diagnostic: unnamed ordinal 903

The optional storage variant adds Shell32 ordinal 903 to the ordinary
association diagnostic, without changing its other exports/imports. The native
COMDLG32 call forwards an absolute PIDL, a parsing-path string, and six more
arguments to a Windows.Storage thunk. The two observed tail tuples are
`(NULL,NULL,1,2,0,TRUE)` and `(NULL,NULL,0,3,0,TRUE)`. The mode numbers are
opaque: native dialog state sets a mode at construction and can increment it
later; this is not a claim that 2/3 always mean Open/Save. Windows COMDLG32
checks `FOS_DONTADDTORECENT` before invoking the thunk. There is no shell
transport, file-type registration, Explorer, native profile or host MRU
implementation here.

The private path needs **both** a separately built diagnostic DLL and an
explicit per-launch sink in the internal `runProcessGroup` test options.
The default runtime and the default association diagnostic do not export
ordinal 903. Installing the optional DLL for a loader-only smoke **does not**
enable storing files. The shipping launch wrapper and public Execute props
never supply this sink; presence of an ordinary Recent Documents callback is
not sufficient.

With opt-in, the caller must be in the initial guest process, the PIDL must
use the supported physical representation and agree case-insensitively with
the provided absolute path, and the already scoped file provider must verify
that the item is an existing regular `.txt` file. Child processes, unsupported
paths or modes, missing/denied/unavailable metadata, directories, unknown
extensions, and cancellation never enter the store. The separate private
in-memory store deduplicates by path and mode and keeps both mode tags. It
does not mutate the ordinary desktop MRU or write registry/filesystem state.

```sh
node lib/build.js /tmp/execute-runtime --with-tests
node lib/wine/shell-associations/build.js /tmp/shell-associations
node lib/wine/shell-associations/build.js /tmp/shell-storage --storage-recent
node lib/tests/shell-associations/check-storage-recent.mjs /tmp/execute-runtime /tmp/shell-associations /tmp/shell-storage
CHROME=/path/to/chromium node lib/tests/shell-associations/check-browser.mjs /tmp/execute-runtime /tmp/shell-storage --storage-recent
```

For a real installed app's loader-only diagnostic, use an isolated catalog
to map `/tmp/shell-storage/shell32.dll` as logical `shell32.dll`, keep the
original native COMDLG32, and do not set `testStorageRecent`. The test
fixture illustrates the only opt-in sink if actually exercising update
delivery in an isolated guest. The loader smoke does not prove that an
arbitrary native PIDL shape or full Windows Recent Items behavior is supported.

For a separate opt-in behavior smoke, first provide one disposable, existing
text file through the already-authorized diagnostic filesystem. The following
is internal browser-harness code, not a public Execute component option.
`module`, `catalog`, `exe`, `write` and `launchOptions` are the selected
diagnostic runtime, its native-app module catalog, and its existing launch
configuration; `diagnosticFiles` is the preconfigured scoped provider.
The callback both limits the stat to the test path and independently checks
that no alternate path is accepted by the in-memory sink:

```js
import { runProcessGroup } from "/diagnostic/process-group.js";
import { storageRecentStore } from "/diagnostic/storage-recent-store.mjs";

const disposable = "C:\\ExecuteFixture\\recent-smoke.txt";
const ownsPath = path =>
  typeof path === "string" && path.toLowerCase() === disposable.toLowerCase();
const controller = new AbortController();
const store = storageRecentStore(controller.signal);

const exit = await runProcessGroup(module, catalog, exe, write, {
  ...launchOptions,
  signal: controller.signal,
  statFile(path) {
    return ownsPath(path) ? diagnosticFiles.stat(disposable) : undefined;
  },
  testStorageRecent(update) {
    return ownsPath(update.path) && store.receive(update);
  },
});
console.log({ exit, privateRecentRecords: store.read() });
```

Use the already verified fixture mapping for `diagnosticFiles.stat`, not
native profile paths or a hard-coded success response. Leave
`testStorageRecent` unset for a binding-only run.
