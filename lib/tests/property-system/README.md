# Opt-in Property System capsule

Build and exercise a real AMD64 guest DLL, without adding it to the default
Execute library or probing a host provider:

    node lib/wine/property-system/build.js /tmp/propsys-capsule
    node lib/tests/property-system/check.mjs BUILD /tmp/propsys-capsule
    CHROME=chromium node lib/tests/property-system/check-browser.mjs BUILD /tmp/propsys-capsule

The standalone build places a test executable and a **fixture-only**
COM allocator named combase.dll in the separate tests subdirectory. Never put that fixture DLL in a real launch.
The capsule uses an already-loaded guest CoTaskMemAlloc implementation for
canonical-name results and reports unsupported when no allocator is available.

The public export is PSGetPropertyDescriptionListFromString. It implements the
Microsoft Property System's ordered semicolon-separated `prop:` list for the six
compiled SDK schema keys. The prefix is ASCII-case-insensitive; canonical
names are matched exactly. One final semicolon is optional. Repeated names
retain their position and flags. The supported flags are `-012^/*|~#`; the
result exposes the mapped per-entry public PDVF bits, not inferred defaults
from an external schema. Duplicate/conflicting flags, whitespace, an empty
list and malformed names are invalid in this subset. The `?`, `<`, `&` and `]`
directives are explicitly unsupported, rather than silently discarded. This
capsule accepts up to 64 descriptions and 64 UTF-16 code units per canonical
name. Unsupported canonical names fail the whole call.

COM list and description objects implement their public type and IUnknown,
with typed, reference-counted GetAt results. A description provides property
key, canonical name, VARTYPE and view flags. Localized labels, property
values, handlers, extra description interfaces, class activation and private
interfaces are not implemented. The private IID requested by native
COMDLG32 through Shell32 ordinal 778 is **not** treated as the public list
IID. This is only a prerequisite, not a fix for that native loading path.

References: [property-list grammar](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertysystem-getpropertydescriptionlistfromstring),
[public collection contract](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertydescriptionlist-getat),
and the pinned Wine SDK propkey/propsys
declarations. No native Windows property function was invoked in these tests.
