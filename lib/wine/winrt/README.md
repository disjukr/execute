# Opt-in guest WinRT activation capsule

This is a narrow AMD64 guest `combase.dll` experiment, not part of the standard
runtime or an automatically selected Windows-host overlay. It proves that the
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

It does not consume AppX package registration, translate AppX manifests, bind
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

This proof does not construct or publish a guest activation context from AppX
metadata. A future runtime consumer would need to revalidate the file on use,
preserve its package scope and exact path, and activate it without adding a
global fallback. File receipts do not prove that a DLL exposes a requested
factory or that its dependencies can execute. The Chromium test runs both the
prior real guest fixture and the independent metadata resolver against
readability fixtures backed by that generated PE.
