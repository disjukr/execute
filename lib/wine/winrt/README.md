# Opt-in guest WinRT activation capsule

The standard AMD64 runtime ships this subset of guest `combase.dll` and the
`ole32.dll` task-memory and GUID forwards. It proves that the
existing Wine-backed guest activation context can resolve an in-process class
and call that registered PE server, without a host COM service.

```sh
node lib/wine/winrt/build.js /tmp/execute-winrt-capsule
node lib/tests/winrt/check.mjs /path/to/execute-runtime /tmp/execute-winrt-capsule
CHROME=chromium node lib/tests/winrt/check-browser.mjs \
  /path/to/execute-runtime /tmp/execute-winrt-capsule
```

The guest uses the pinned Wine HSTRING implementations with the guest heap and
atomic refcounts. The activation lookup uses Wine's keyed WinRT actctx section
(12), then loads the registered server by absolute path in the executable's own
directory. The sandbox filesystem serves that exact PE; no ambient cwd,
System32, registry, RPC or package search is used to locate the class server.
The server's own normal PE dependencies still use ordinary DLL loading. The
fixture imports both WinRT API-set namespaces, explicitly activates its
embedded manifest, and exercises DllGetActivationFactory, QueryInterface,
ActivateInstance, and Release on a real synthetic AMD64 DLL.

The capsule tracks per-thread explicit STA/MTA mode and balanced
initialization. A registration that needs a different mode is rejected with
E_NOTIMPL; this does not implement COM marshaling, implicit MTA, interop with
CoInitializeEx, COM security, or other COMBASE exports. Guest modules remain
mapped until process exit as in Execute's current compact loader, so retained
object pointers stay valid after the context is deactivated. Registration is
revoked at deactivation, not the identity of already-created objects.

The registration-free capsule does not consume AppX package registration, bind
package identity or system WinRT classes, support dependency assemblies or
load native Windows COM components as a fallback. In particular this is
**not** proof that packaged Windows Notepad starts. A future adapter would
need to translate trusted per-package registrations with their exact verified
paths and prove the same activation and provenance without opening ambient
registry access.

## Standalone AppX class inventory

`package-classes.mjs` is a private browser-side proof for preparing activation
metadata, independent of the guest capsule. It is not imported by normal guest
launch and it does not itself perform activation. It reads only exact
package-level, in-process declarations from the
[Windows 10 foundation package schema](https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-f-inprocessserver).
A host embedding must already know the verified launch package, executable
path, registered package identities, canonical install roots, and relative
priorities among its resolved dependencies. The parser checks the owner EXE
and each reachable manifest's identity but does not derive trust, publisher
certificates, package ranks or dependency selection from XML.

Pass `createPackageClassResolver({ownerId, executablePath, packages,
verifyReadable})` the owner and reachable package records. Each record has
`packageFullName`, `packageRoot`, `priority`, `identity` (name, publisher,
version, architecture and resourceId), resolved `dependencies` by full name,
and `manifestText`. The owner must be priority zero. A lower positive
dependency priority wins; an equal-priority duplicate is ambiguous. This is
an explicit embedding policy, not a claim about Windows ranking rules.

The resulting async lookup selects exactly one case-sensitive class ID and
requires a successful scoped file receipt from `verifyReadable(path,
packageFullName)`. The provider must check the actual file and final canonical
path under the verified package root, including reparse behavior. The result
is immutable class, package, module path and threading metadata. Higher
priority missing files, aliases outside the exact declaration, and ambiguous
registration never fall through to another package. Unknown XML namespaces,
out-of-process activation, unrelated packages, global registry and implicit
DLL search are not consulted.

The parser itself does not construct or publish a guest activation context.
Consumers must revalidate the file on use, preserve its package scope and
exact path, and activate it without adding a global fallback. File receipts do not prove that a DLL exposes a requested
factory or that its dependencies can execute. The Chromium test runs both the
prior real guest fixture and the independent metadata resolver against
readability fixtures backed by that generated PE.

## Opt-in guest package catalog fixture

The opt-in build also emits `combase-package.dll` and
`winrt-package-fixture.exe`. The browser fixture chooses that variant as its
own `combase.dll`. It resolves an explicit set of class IDs through the
private package resolver, serializes verified rows with
`stageWinRtPackageCatalog`, and mounts the result as a read-only fixture
file. The synthetic guest reads those bytes with ordinary Windows file APIs
and calls the private `ExecuteInstallWinRtPackageCatalog` entry point.

The versioned little-endian `EWRC` table carries the guest EXE path, class
IDs, exact absolute DLL paths, selected package identities and threading
model. The opt-in consumer copies it to guest memory, validates lengths,
canonical paths, sorted unique classes and the running EXE path, then
publishes one process-local snapshot. A bad install leaves it unset; a
successful install rejects replacement. Catalog lookup never falls back to
another package, an active Win32 activation context or the host registry.
Unconfigured capsule runs can still use the separate registration-free path.

This private fixture entry point does not grant package identity, privileges,
or access to any file the process could not already open. Production code
does not mount or read this file, configure this DLL variant, or treat the
metadata as proof of Windows registration. Real integration needs an
explicit trusted launch boundary and a file provider that revalidates
package/path on each open. Activation delegates the selected DLL's own
transitive imports to normal guest DLL rules. The compact loader's MAX_PATH
limit still applies; oversized rows are not routed.

Chromium exercises an actual guest factory from a separate drive, checks
live object/Release, rejects unknown, malformed, ambiguous and unavailable
classes, and proves a file disappearing after stage cannot fall back.
It also checks wrong EXE, truncated table, duplicate classes, invalid DLL
path, install replay, caller-buffer mutation and non-inheritance into a later
guest process. No actual MSIX packaging/registration, native RPC, WinRT system
broker, WinUI or Notepad compatibility is claimed.

## Task memory

Both opt-in COMBASE variants expose the allocator family from the no-spy
path in pinned Wine's `dlls/combase/malloc.c`: `CoTaskMemAlloc`,
`CoTaskMemFree`, and `CoTaskMemRealloc`. They use the same real process heap
regardless of the call route and do not require an initialized apartment.
COMBASE also exposes `CoGetMalloc(MEMCTX_TASK)` over that heap.
Allocator spies and broader OLE32/COM registration are not
provided here. The build's test-only `ole32.dll` contains PE forwarders;
it is not an OLE32 replacement or a standard Execute runtime asset.

The AMD64 regression allocates and frees across OLE32, COMBASE and the COM
API-set, checks alignment and distinct zero-size allocations, preserves bytes
over grow/shrink and failed realloc, and verifies that realloc-to-zero
actually frees the block.

## HSTRING text operations

The same opt-in COMBASE also exposes pinned Wine's ordinal compare,
concatenate, two substring forms, and leading/trailing trim operations.
Comparison uses the guest KernelBase ordinal implementation. Strings are
counted UTF-16: embedded NULs and surrogate code units are retained, no
Unicode normalization is performed, and trimming uses a set of code units,
not a literal substring. New combined lengths are checked before allocation.
XAML's string API-set import row has these functions, but resolving that row
is not evidence that XAML initializes or renders.

## GUID text

The opt-in capsule exposes `StringFromGUID2`, `StringFromCLSID` and the
GUID-literal branch of `CLSIDFromString`. Formatting is fixed-width uppercase
and does not allocate for the caller's buffer. The allocated CLSID string is
owned by the guest task allocator. Literal parsing uses the actual pinned
Wine parser, including its incremental writes when a structurally bad
literal fails. Nonliteral ProgIDs are not registered in this capsule; there
is no registry search or activation attempt.

The guest fixture exercises OLE32 forwards and the COM API-set, verifies
the 38/39-unit capacity boundary and untouched caller buffers on failure,
checks mixed-case parse and malformed literals, and checks that a CLSID string
is released by the real task heap. This does not implement COM class
registration or activation of a CLSID.

## Separate explicit apartment lifetime fixture

`combase-apartment-fixture.dll` is a separate laboratory DLL, not the
registration-free or package COMBASE capsule. Only an explicitly claimed
guest thread can participate. The DLL shares that thread's actual TLS
nesting state across `CoInitializeEx`/`CoUninitialize` and
`RoInitialize`/`RoUninitialize`. The first and sole STA reports
`APTTYPE_MAINSTA`; an explicitly initialized MTA reports `APTTYPE_MTA`.
Before init and after the final matching uninit, the owner reports
`APTTYPE_CURRENT`/`APTTYPEQUALIFIER_NONE` with `CO_E_NOTINITIALIZED`.
Reinitializing in the same mode adds a real nesting count and reports
`S_FALSE`; an incompatible mode does not add a count.

The lease lasts for this fixture process. Another guest thread cannot claim
it, initialize COM, query a fabricated apartment type, or unwind the owner's
state. The lab has no cross-participant COM, implicit MTA, context cookies or
objects, TLS detach hook, nor class activation exports. Its tiny OLE32 and
COMBASE forwarding images are test-only dependencies for verifying exact
OLE32 and COM API-set import names. The ordinary and packaged COMBASE DLLs
do not expose these COM apartment entry points. Moving toward normal Wine
semantics requires real guest thread teardown and shared apartment lifetime,
including implicit MTA references kept by WinRT activation.
