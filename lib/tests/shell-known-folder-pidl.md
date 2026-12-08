# Guest known-folder ID lists

[SHGetKnownFolderIDList](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderidlist)
returns ID lists for the exact default Desktop namespace root and a scoped
filesystem subset. Desktop with flags=0 returns a newly allocated empty
PIDL with no registry or filesystem lookup. Windows, System, SystemX86 and
Program Files IDs use the existing guest known-folder resolver. Configured
Public and ProgramData require NO_ALIAS. The resulting physical PIDL carries
Desktop-relative My Computer, drive and filesystem ancestry, not a virtual
alias. Callers release it with ILFree; when the guest task allocator is
loaded, that calls its CoTaskMemFree.

The supported physical path flags are NO_ALIAS, DONT_VERIFY, DEFAULT_PATH
and NOT_PARENT_RELATIVE. Verification is read-only. Alias-only requests,
alternate-user tokens, other Desktop flags and virtual UsersFiles, Printers
and DocumentsLibrary are unsupported. These native common-dialog requests
do not get a fabricated physical PIDL. SHGetKnownFolderItem is not supplied
by this change.

Node/Wasm and Chromium fixtures exercise the exact eager name, an allocated
Desktop root, physical PIDL ancestry and decoding, Unicode Public redirect,
the 0x5000 NO_ALIAS|DONT_VERIFY mask, absent provider and failure paths. The
separate Node allocator fixture ensures the intermediate guest path and final
PIDL are independently freed; expected provider requests do not include any
virtual aliases or writes.
