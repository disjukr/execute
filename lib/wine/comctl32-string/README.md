# Opt-in Common Controls UTF-16 ownership

The installed AMD64 Windows 11 Notepad 11.2609.11.0 imports Common Controls
through Microsoft ComDlg32, whose eager imports include ordinal #236. The
ordinal-to-function label here follows
[the pinned Wine export specification](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/comctl32.spec)
and [its implementation](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/string.c#L148-L172).
This is not proof that Notepad calls the function during startup or that the
native window opens.

The guest owns a fixed UTF-16 allocation via registered LocalAlloc and
LocalFree, like Wine's Local memory helpers. This isolated capsule replaces
rather than reallocates the old string so it can use the compact guest's
real Local API and read self/suffix sources safely. A NULL source clears and
frees a live slot; a NULL destination-slot pointer is a checked failure, and
an empty string creates a live one-code-unit allocation. A rejected
allocation leaves the old slot unchanged. Non-owned pointers and opaque
movable handles are not accepted as owned destination strings. Pointer reuse,
custom allocators, exact native LastError values, treatment of invalid
addresses, and other string APIs are not claimed.

    node lib/wine/comctl32-string/build.mjs /tmp/comctl-string
    node lib/wine/comctl32-string/check.mjs BUILD /tmp/comctl-string
    CHROME=chromium node lib/wine/comctl32-string/check-browser.mjs BUILD /tmp/comctl-string

The AMD64 guest probe binds the actual #236 ordinal and covers live cleanup,
aliases, code units (including surrogate pairs and unpaired surrogates), both
null arguments, and allocation failure using the separate fault-injecting
DLL. Do not use that DLL outside the test. The regular DLL exports only
ordinal #236; the standalone object and .def entry can be deliberately
composed later, without changing default routing.
