# Opt-in guest WinRT activation capsule

This is a narrow AMD64 guest \`combase.dll\` experiment, not part of the standard
runtime or an automatically selected Windows-host overlay. It proves that the
existing Wine-backed guest activation context can resolve an in-process class
and call that registered PE server, without a host COM service.

\`\`\`sh
node lib/wine/winrt/build.js /tmp/execute-winrt-capsule
node lib/tests/winrt/check.mjs /path/to/execute-runtime /tmp/execute-winrt-capsule
CHROME=chromium node lib/tests/winrt/check-browser.mjs \
  /path/to/execute-runtime /tmp/execute-winrt-capsule
\`\`\`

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
