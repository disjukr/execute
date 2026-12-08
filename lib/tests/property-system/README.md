# Opt-in Property System capsule

Build and exercise a real AMD64 guest DLL, without adding it to the default
Execute library or probing a host provider:

    node lib/wine/property-system/build.js /tmp/propsys-capsule
    node lib/tests/property-system/check.mjs BUILD /tmp/propsys-capsule
    CHROME=chromium node lib/tests/property-system/check-browser.mjs BUILD /tmp/propsys-capsule

The standalone build places a test executable, a **fixture-only** COM
allocator named combase.dll, and a Propsys DLL with intentionally failing
growth in the separate tests subdirectory. Never put either fixture DLL in a
real launch.
The capsule uses an already-loaded guest CoTaskMemAlloc implementation for
canonical-name results and reports unsupported when no allocator is available.

PSGetPropertyDescriptionListFromString implements the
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

The list supports both public IPropertyDescriptionList
(1f9fc1d0-c39b-4b26-817f-011967d3440e) and SDK IPropertyKeyStore
(75bd59aa-f23b-4963-aba4-0b355752a91b) without treating them as the same
vtable. The two interfaces share a reference count and canonical IUnknown.
IPropertyDescriptionList GetAt returns a retained typed description;
IPropertyKeyStore GetKeyAt instead copies a PROPERTYKEY to caller storage.
Count/index reads preserve order and repeated entries. A null destination
is E_POINTER; out-of-range key indexes are E_INVALIDARG and do not change
the destination. IPropertyKeyStore mutation and membership slots explicitly
return E_NOTIMPL in this read-only capsule; their behavior on the native
parsed-list object is not claimed.

A description provides property key, canonical name, VARTYPE and view flags.
Canonical string results still need the caller's loaded guest COM task
allocator. Localized labels, property values, handlers, extra description
interfaces and class activation are not implemented. The native COMDLG32
consumer of Shell32 ordinal 778 has been seen to use count and index reads on
the returned IPropertyKeyStore. This capsule does not export that Shell
ordinal, resolve file associations, or prove the full dialog route.

The separate Propsys ordinal 408 export accepts the argument pattern
`(NULL, 0, IID_IPropertyKeyStore, out)` observed in the native dialog helper.
It creates a new empty store with its own controlling IUnknown; it does not
modify or masquerade as the source property-description list. The sink
reports membership by the full GUID/PID pair and appends a copied key in
insertion order. The verified native consumer checks membership first and
only appends absent keys. Direct duplicate append, deletion, removal and
initial keys are not supported. The guest fixture binds the real ordinal
(not a replacement name), merges two overlapping read-only sources, and
checks canonical identity, strict index failures and failed-growth atomicity.
The native COMDLG path also requests a property description by exact GUID/PID
and then queries type-flag bit 2 (`PDTF_ISINNATE`). The opt-in named
`PSGetPropertyDescription` uses the same six known definitions. It reports
`TYPE_E_ELEMENTNOTFOUND` for a key outside those definitions. Both that
description and parsed-list descriptions report the masked innate bit.
The default schema marks Title/Author not innate; Size, ItemNameDisplay,
ItemTypeText and DateModified are innate. Other type-flag masks and
direct-lookup view flags are unsupported rather than fabricated. The real
guest fixture checks those six distinctions and both factory routes,
COM ownership, canonical-name buffers and unknown GUID/PID outcomes.

The full native Shell ordinal 778 route, other schemas, subsequent storage
property handlers and final description-list conversion are still outside
this capsule's verified dialog path.

References: [property-list grammar](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertysystem-getpropertydescriptionlistfromstring),
[public collection contract](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-ipropertydescriptionlist-getat),
[SDK IPropertyKeyStore projection](https://microsoft.github.io/windows-docs-rs/doc/windows/Win32/UI/Shell/struct.IPropertyKeyStore.html),
and the pinned Wine SDK propkey/propsys declarations. No native Windows property function was invoked in these tests.

Schema sources: [GetPropertyDescription](https://learn.microsoft.com/en-us/windows/win32/api/propsys/nf-propsys-psgetpropertydescription),
[typeInfo (default isInnate = false)](https://learn.microsoft.com/en-us/windows/win32/properties/propdesc-schema-typeinfo),
[Title](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-title),
[Author](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-author),
[Size](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-size),
[ItemNameDisplay](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-itemnamedisplay),
[ItemTypeText](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-itemtypetext),
and [DateModified](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-datemodified).
