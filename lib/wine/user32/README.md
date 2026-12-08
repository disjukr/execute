# Upstream Wine USER32 port

The release runtime still uses Execute's small GUI DLLs. This directory
builds the **full, pinned** Wine modules as an AMD64 PE baseline and has a
startup probe for bringing up the port. It does not add a Linux guest or
replace the existing runtime artifacts.

On an x86-64 Linux build host with GCC, GNU make, bison, flex and MinGW-w64:

```sh
git submodule update --init vendor/wine
JOBS=8 bash lib/wine/user32/build-upstream.sh build/upstream-user32
x86_64-w64-mingw32-gcc -Os -ffreestanding -nostdlib \
  -Wl,-e,start,--subsystem,windows lib/wine/user32/probe.c \
  -luser32 -lkernel32 -o build/upstream-user32/probe.exe
node lib/wine/user32/probe.mjs build/runtime/assets build/upstream-user32 \
  build/upstream-user32/probe.exe
```

Use an existing Execute runtime build for the first argument to the Node
probe. Until the port is connected, expect a real error from the runtime;
do not weaken the probe to accept that error. The PE reports show imports,
exports and resources. Export presence does not imply an implementation.

## Integration boundary

Keep the upstream PE, resources, and ordinal exports together. Its
`win32u.dll` exports are Wine's syscall front end, not an implementation of
those calls. Port the matching service side and bind it to Execute's existing
browser server transport and display backend. Run Windows app code inside
the existing emulator, not on the paired daemon. Shared desktop, window and
message state belongs in the guest; system DLLs that share that state must
not mix incompatible Wine and Microsoft implementations. Do not reverse
host DLL precedence for ordinary application dependencies.

The probe checks DLL attach and the window lifecycle. Browser acceptance
also needs a rendered window, input reaching its window procedure, and
closure in the browser; then run upstream USER32 behavior tests and retest
the installed apps. Packaged-app token/WinRT failures are separate from the
GUI port.

For the optional installed-Notepad comparison, apply
`get-window-band.patch` to a separate checkout of the pinned Wine source
before building the full USER32. It adds the Windows-only query against
Wine's own live-window check; it does not introduce privileged bands.
Keep an unpatched upstream build for parity comparisons.
