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
scope the planned oracle uses valid HWNDs and an actual WndProc to check
nested delivery, exact caller payload pointer and mutation, signed 64-bit
reply, ordinary source control ID, a temporary NMHDR, and the Wine-specific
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

Once the real USER32 synchronous route is available, remove the red flag to
exercise the WndProc in Chromium. **No positive run has been verified in this
change.** No shared composition, default or host UI route is installed.
