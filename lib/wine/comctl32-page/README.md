# Opt-in Common Controls property-page objects

The installed AMD64 Windows 11 Notepad 11.2609.11.0 statically imports
ComDlg32, whose eager messages include the named
`CreatePropertySheetPageW` import. The paired
`DestroyPropertySheetPage` releases these objects. This independent DLL
does not create a dialog, export `PropertySheetW`, use an HWND, or register
common control classes.

This port follows [pinned Wine's property-page functions](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/propsheet.c#L3195-L3298)
and [version/lifetime tests](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/tests/propsheet.c#L1095-L1209).
Descriptors shorter than the 72-byte AMD64 V1 size fail. Validated declared
bytes, including old partial-version or extension bytes, are copied to
aligned storage. Referenced header strings require the entire individual
fields; HIDEHEADER suppresses those flags before attempting to read them.
Named template strings and enabled icon/title/header strings become
independent UTF-16 copies. Integer resource IDs, HICONs, indirect template
pointers and unused fields are preserved as supplied, not loaded, parsed or
claimed as allocated contents. Admitted layout-only flags remain visible in
the descriptor. Unsupported effect flags such as USEREFPARENT, PREMATURE
and USEFUSIONCONTEXT fail instead of being reported as valid pages.

V2 or any admitted size after V1 invokes the actual guest
`PSPCB_ADDREF` when enabled; an admitted V1 or greater can receive
`PSPCB_RELEASE`. The callback receives NULL HWND and the retained mutable
descriptor; its non-CREATE return is ignored. Allocation failure unwinds
the copies before any ADDREF. Destruction unlinks the typed handle before
RELEASE, calls out without holding the registry lock, and frees only
allocations originally owned by the page even when a callback edits the
descriptor. Handles are opaque and nonreused in the capsule; they must not
be fed to a different DLL or to a native `PropertySheetW`.

    node lib/wine/comctl32-page/build.mjs /tmp/comctl-page
    node lib/wine/comctl32-page/check.mjs BUILD /tmp/comctl-page
    CHROME=chromium node lib/wine/comctl32-page/check-browser.mjs BUILD /tmp/comctl-page

The second DLL has an explicit fixture-only allocation fault after earlier
selected string copies; never use it in a real launch. Real AMD64 tests
cover both DLLs, ownership, reentry, version differences and the object
lifetime only. They do not prove the installed ComDlg32 executes this path
or that a Notepad window opens. The normal standalone object is available
for deliberate later composition, with no default change.
