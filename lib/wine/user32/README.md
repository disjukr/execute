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

The AMD64 Win32u runtime bridge recognizes the pinned Wine PE export and
syscall stub for Wine's `NtUserCallHwnd(hwnd, NtUserCallHwnd_IsWindow)`
and the read-only Execute-specific selector used by `is-window-in-destroy.patch`.
Only the named slices below are dispatched; arbitrary Windows syscall
numbers remain unsupported.
Apply the patch alongside `get-window-band.patch` when reproducing installed
Notepad's imports against the full Wine PE; it adds the USER32 query for the
`api-ms-win-rtcore-ntuser-private-l1-1-0` contract.

The compact USER32 marks the guest server's live window before delivering
`WM_DESTROY` and keeps it marked and valid through `WM_NCDESTROY`. Release
invalidates the handle and removes its state. The query neither infers state
from message numbers nor exchanges handles with the host OS. Wine's full
`NtUserDestroyWindow` lifecycle is not dispatched yet; when ported,
`send_destroy_message` and `destroy_window` must use the same window state
(including real recursive child destruction). The patch does not change
unmodified Wine's native Unix backend.

AMD64 style queries cover `GWL_STYLE` and `GWL_EXSTYLE`; the A/W and
pointer-sized setters support `GWL_EXSTYLE` on an HWND owned by the calling
guest thread. They run `WM_STYLECHANGING` and `WM_STYLECHANGED` in that
guest thread and commit the amended value to the Wine server in between,
preserving `WS_EX_TOPMOST` and deriving `WS_EX_WINDOWEDGE` as in Wine.
The stock pinned Wine USER32 wrappers use `NtUserCallHwndParam`,
`NtUserSetWindowLong`, and `NtUserSetWindowLongPtr` without another patch.
The compiled Wine Shell32 `DragAcceptFiles` uses this same guest style
path for `WS_EX_ACCEPTFILES`; it does not provide browser file delivery.
Other indexes and synchronous cross-thread setters are not
implemented; setters cannot modify other guest processes' windows.

AMD64 HWND queries use the same live Wine server objects in compact USER32
and the pinned full Wine PE. `GetWindowThreadProcessId` reads the guest
owner IDs, `GetParent` distinguishes child ancestry from an owned popup,
and `GetWindow` follows the guest Z-order and owner links. Visibility
checks the guest style through the parent tree (not browser occlusion or
minimization); enabled state reads `WS_DISABLED`. Queries cannot see host
windows, and stale handles leave the PID output unchanged. This slice does
not implement creation, reparenting or enabling of additional HWND types.

AMD64 geometry queries use the Wine server's virtual guest coordinates.
`GetWindowRect` returns the outer rectangle and `GetClientRect` returns a
zero-origin client rectangle. Compact creation records the existing
non-client frame metrics before `WM_NCCREATE`, and subsequent client
resizes preserve those insets. At 96 DPI a resizable captioned window
reserves 8 pixels per edge (4 sizing plus 4 padded), with an additional
23 pixels above its client for the caption. A custom `WM_NCCALCSIZE`
can reclaim the caption while keeping other insets. The browser places
that client-drawn title bar inside the remaining invisible margins.
`MapWindowPoints`, `ClientToScreen`, and
`ScreenToClient` translate between registered surface client origins.
This is fixed 96-DPI geometry (Wine may also request monitor DPI using
zero); dynamic DPI and mirrored coordinate mappings are not supported.
Dialog children without registered placement return an error. Browser
centering, maximize placement and other CSS positions are presentation
only; they do not become guest coordinates. This does not dispatch
full Wine's window creation or DPI-awareness APIs.

Registered clipboard format names are session-scoped USER atoms, sharing
Wine's case-insensitive table with window message registration. Compact
`RegisterClipboardFormatW/A` and `GetClipboardFormatNameW/A` use the same
state as the pinned Wine `NtUserRegisterWindowMessage` and
`NtUserGetClipboardFormatName` stubs. Name queries count UTF-16 characters
for W and codepage bytes for A. Format registration does not open a
clipboard or transfer data to the browser or OS clipboard.

The modeled desktop initializes windows as DPI-unaware at 96 DPI. The
pinned Wine HWND DPI selectors read the same per-window server metadata as
compact USER32, including child inheritance. The pinned current-process
DPI query supplies Wine's own encoded context, which its public geometry
wrappers use when the thread has no override. Process queries accept the
current-process pseudo-handle (or null); real process handles, guest DPI
changes and dynamic monitor scaling are not implemented.

Compact `GetClassNameW/A` and pinned Wine `NtUserGetClassName` (ordinary
class-name mode) read the registered class behind the live guest HWND.
The lookup preserves class metadata spelling and its base-name offset,
rather than returning the shared atom's first spelling. The wide count is
UTF-16 characters and the ANSI count is guest codepage bytes. Real/builtin
class remapping is not implemented.

To run the dispatch regression against the actual built Wine PE in addition
to the self-contained fixture (build the corresponding Wine NTDLL for the
probe's additional imports):

```sh
make -C build/upstream-user32 dlls/ntdll/x86_64-windows/ntdll.dll
EXECUTE_PINNED_WIN32U_PE=build/upstream-user32/dlls/win32u/x86_64-windows/win32u.dll \
EXECUTE_PINNED_NTDLL_PE=build/upstream-user32/dlls/ntdll/x86_64-windows/ntdll.dll \
  node lib/tests/check.mjs build/windows-tests
```

Compact `GetActiveWindow`, `GetFocus` and `GetForegroundWindow` and the pinned
Wine foreground and focus/active thread-state services read actual Wine guest
input state. Foreground is the desktop's foreground input queue, not the
calling thread's active or focused HWND; no host window state is queried.
Other `NtUserGetThreadState` selectors and input setters are not added here.

Compact AMD64 caption APIs retain UTF-16 text on the real guest Wine window
object. Same-thread Get/SetWindowText dispatch the text messages through the
guest WndProc; its registered A/W encoding determines how the call is
marshalled. Foreign-process getters read the retained caption rather than
sending messages to the foreign WndProc. Writes are confined to the owning
GUI thread, and same-process cross-thread message delivery is not yet
available. Wine's pinned InternalGetWindowText and GetWindowTextLength
selectors read this same retained guest caption without callbacks. Only the
browser-rendered guest caption is updated; the host OS/title is not touched.
The pinned Wine `NtUserMessageCall` entry also handles Unicode default
`WM_SETTEXT`, `WM_GETTEXT` and `WM_GETTEXTLENGTH` on the calling guest
thread’s HWNDs. It does not intercept unrelated messages or support
generic send/notify/callback dispatch or accessibility name-change
notifications. Compact USER32 handles its own ANSI/Wide message
marshalling independently.

Compact and pinned Wine window ancestry distinguishes physical parent,
root by parent, and root by Wine's parent-or-owner chain. The guest desktop
has its own typed USER handle but no owning application thread or surface.
GetLastActivePopup reads Wine's activation history, with a stale child or
popup falling back to the still-live owner; it does not pick based on
Z-order, window primary status, or browser focus alone.

Compact and pinned Wine `GetDesktopWindow` return the real desktop HWND
before any app creates a window. `GetGUIThreadInfo` snapshots a live guest
input queue in one server request; thread ID zero selects the desktop's
foreground queue. The output is the 72-byte AMD64 Win32 structure and
preserves both the size field and surrounding guest memory. An empty
input queue returns empty info, matching pinned Wine; the snapshot only
reports capture, menu, move/size and caret state already stored in Wine.
No host desktop or host input state is queried.

Compact and pinned Wine keyboard queries read only guest input. The
256-byte `GetKeyboardState` snapshot reports keys from the calling
queue as input messages are removed; scalar `GetKeyState` follows
Wine's desktop synchronization when that queue is not locked. Both
preserve the sign/down and toggle bit semantics. On browser focus handoff
or foreground HWND teardown, held browser keys route actual Wine
key-up events before that HWND is lost. Wine can discard a release
message whose HWND no longer has input, but it still updates that guest
queue's state. Late events from an unrelated or detached browser surface
are rejected. No host keyboard state is read.

`SetFocus` changes the Wine guest queue focus for `NULL` or an enabled,
same-thread HWND under the already active top-level guest window. It
invokes the previous window's `WM_KILLFOCUS`, then revalidates the focus
and target generation before invoking `WM_SETFOCUS` on the target. This
supports reentrant focus changes and never changes the active top-level
or desktop foreground to satisfy a focus request. Requests requiring
activation or attached input across threads are not implemented here.
WinEvent, CBT and IME notification paths remain outside this slice.

`GetDlgCtrlID` reads the guest window's typed `GWLP_ID` value; `GetDlgItem`
uses the Wine child/sibling order and compares a signed control ID without
recursing into grandchildren or treating owner links as parent links. The
pinned Wine `NtUserBuildHwndList` bridge supports current-desktop
siblings from a specified HWND, current-desktop top levels, and recursive
descendants of a specified parent, with the real `HWND_BOTTOM` terminator
and required buffer count. The compact AMD64 `EnumWindows` and
`EnumChildWindows` call guest callbacks in snapshot Z order, stop on
false, and skip HWNDs that were destroyed after the snapshot. Sibling
lookup still excludes descendant and owner links. The guest has only
its own virtual desktop; explicit desktop handles, thread-filtered
lists and the native immersive-app filtering policy are out of scope.
No host UI handles or callbacks are consulted.

Compact AMD64 `SendDlgItemMessageW` resolves the actual dialog child and
synchronously invokes its registered Unicode WndProc for `WM_GETTEXT`,
`WM_GETTEXTLENGTH` and `WM_SETTEXT`, only on the caller's own guest
process and thread. It passes raw parameters and returns the full
`LRESULT`; reentrant sends revalidate the target. Unlike the convenience
getter, the raw call does not initialize the caller's buffer or probe
for length. There is no stored-caption fallback, generic `SendMessageW`,
ANSI conversion, or inter-thread message transport on this route.

AMD64 `GetNextDlgTabItem` runs the pinned Wine dialog traversal, using
the guest window's real style and sibling order in both directions.
It descends into visible enabled `WS_EX_CONTROLPARENT` windows and skips
hidden, disabled, and non-tab-stop controls. Its `IsChild` and full HWND
helpers are shared with the pinned Win32u selector paths; ownership and
desktop ancestry are not child-window relationships. These queries do
not send notifications or change focus.

`IsIconic` and `IsZoomed` run Wine's style-bit queries rather than
infer window state from browser visibility. `IsWindowUnicode` reads
the guest HWND's actual WNDPROC type, including windows whose creation
entry point did not match the WNDPROC's ANSI/Unicode mode. For
`IsHungAppWindow`, the Wine queue must both be signaled and have gone
more than five seconds without message polling. This reports guest
queue state only. It does not diagnose or stall the browser or host.
The guarded Win32u dependency accepts only its Unicode selector and
`NtUserQueryWindow(WindowIsHung)`, not unrelated queries. Window
placement and restore rectangles are not implemented by this slice.

`CharNextW` is extracted unchanged from Wine `kernelbase/string.c` and
advances by a UTF-16 code unit, not by a Unicode scalar or grapheme, on
both guest architectures. Compact AMD64 `CharUpperW` and
`CharUpperBuffW` use the original Wine wrappers and casing helpers from
`kernelbase/string.c` and `kernelbase/locale.c`. Their only locale
operation is the private plain-uppercase, user-default case. No
general `LCMapStringW` export or linguistic casing is provided.

The build extracts just the first uppercase table (7,126 bytes) from
the pinned Wine `nls/sortdefault.nls` rather than reusing the different
ordinal `l_intl.nls` table. The generator verifies the exact source hash
and both levels of the BMP/supplementary table indices; the generated
include is not checked in. The build ships the existing
`dist/licenses/Wine-LGPL` and Wine notice for this upstream data/code.
The extraction fixture reads the original Wine data separately,
including its default choices for final sigma and sharp S.
