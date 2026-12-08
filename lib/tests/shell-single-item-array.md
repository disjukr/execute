# Guest single-item Shell array

[SHCreateShellItemArrayFromShellItem](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-shcreateshellitemarrayfromshellitem)
creates a one-element array with ordinary IShellItemArray and IUnknown
interfaces. Following pinned Wine, the array owns one reference to the
original guest item. It does not resolve a new item through a PIDL, inspect
a file, enumerate a folder, or ask a host shell. Enumeration, cloning and
GetItemAt use the same live retained object and transfer ordinary COM
references. Current array properties and handlers that have no guest
backend still return E_NOTIMPL.

The AMD64 fixture checks the exact named import, requested/unsupported
interfaces, original identity, reference balance, scoped attribute
delegation and enumeration after the caller releases the array. A second
case wraps an actual Unicode filesystem item; the initial item creation
owns the sole metadata request. Some Windows versions create a new item
wrapper with equivalent PIDL identity; the Wine-style original instance
behavior is deliberate in this guest.
