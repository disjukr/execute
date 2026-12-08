# Opt-in Common Controls SendNotify diagnostic

The installed AMD64 Windows 11 ComDlg32 imported by Notepad 11.2609.11.0
contains eager ordinal #341 (its machine code call sites were not captured).
The ABI here follows [pinned Wine's four-argument SendNotify and
DoNotify](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/commctrl.c#L2558-L2606):
the recipient receives synchronous `WM_NOTIFY` via the genuine named
`user32.dll!SendMessageW`. The routine is not SendNotifyMessage, PostMessage,
a queue dispatch function, or ordinal #342 SendNotifyEx. The latter alone
performs a parent fallback.

The diagnostic scope is the owning same-process Unicode GUI thread. For that
scope the oracle uses real registered top-level guest HWNDs and the actual
WndProc to check nested delivery, exact caller payload pointer and mutation,
signed 64-bit reply, the observed source ID (zero for this ordinary compact
window), a temporary NMHDR, and the Wine-specific
sentinel behavior (prepopulated header retained; WPARAM's sender ID is first
narrowed to UINT). Null/sentinel errors and stale recipients are separately
rejected. Unsupported ANSI, cross-thread/process, broadcast and hook/context
extensions are not claimed. Windows documents that
[WM_NOTIFY cannot cross processes](https://learn.microsoft.com/en-us/windows/win32/controls/wm-notify).

Build the artifact independently:

    node lib/wine/comctl32-notify/build.mjs /tmp/comctl-notify

The old runtime is expected to fail before entrypoint, specifically on the
missing named SendMessageW from user32.dll:

    node lib/wine/comctl32-notify/check-binding-red.mjs OLD_BUILD /tmp/comctl-notify
    CHROME=chromium node lib/wine/comctl32-notify/check-browser.mjs OLD_BUILD /tmp/comctl-notify --expect-no-sendmessage

For the positive oracle, use the matching runtime built with
`--with-user32-notify-fixture` and explicitly select its
`user32-notify-fixture.dll` as the guest's `user32.dll` in a separate
asset directory. Leave the compiled default USER32 unchanged. The actual
WndProc case passed in Chromium with this opt-in selection; the same build
with its default USER32 still fails at the exact missing
`user32.dll!SendMessageW` import. Physical child-window creation,
cross-thread sends and real Notepad/COMDLG launch are not tested here.
No shared composition, default or host UI route is installed.
