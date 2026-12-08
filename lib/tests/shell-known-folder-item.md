# Guest known-folder Shell items

[SHCreateItemInKnownFolder](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-shcreateiteminknownfolder)
uses the existing guest known-folder resolver. A null item name returns the
resolved filesystem folder. With a name, the caller gets a live filesystem
Shell item only if the existing guest provider verifies the relative target;
absolute paths, traversal, DOS devices and virtual paths do not fall through
to any host shell. DONT_VERIFY skips only the known-folder check, not the
filesystem check on a named child. The existing resolver's flags and errors
are preserved.

The existing guest object supplies IShellItem, IUnknown and its persist
interfaces. It does not emulate virtual known-folder namespace objects,
IShellItem2, alternate-user lookup, or folder/item creation.

The AMD64 fixture checks the default and missing providers, redirected
Documents, directory/file classification, nested Unicode names, failure
HRESULTs, COM lifetime and the real filesystem PIDL retained after release.
Node and Chromium fixtures assert the exact scoped metadata requests.
