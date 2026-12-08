# Opt-in guest IStorageItem proof

This AMD64 proof builds a unique fixture DLL, **not** a replacement for
`windows.storage.dll`. No default provider, #921 export, Shell32, local
host filesystem/protection policy or WinRT system activation changes.

```sh
ZIG=/path/to/zig node lib/wine/winrt/build.js /tmp/winrt-capsule
ZIG=/path/to/zig node lib/wine/storage-item-fixture/build.js /tmp/storage-item-proof
CHROME=/path/to/chromium node lib/tests/storage-item-fixture/check.mjs \
  /path/to/execute-with-tests /tmp/storage-item-proof /tmp/winrt-capsule
```

The guest-only authored filesystem exposes real file/directory/missing
classification through the existing scoped stat gate. Two exact authored
paths are admitted for ordinary storage; the proof rejects requests outside
that list before stat, including a protected-looking entry, an otherwise
available but unadmitted entry, foreign or namespace paths and aliases.
It also rejects a missing admitted object and a replaced object of the
wrong kind. This is test-host admission for an isolated synthetic filesystem:
do not mount arbitrary host storage under these paths or treat inclusion as
a claim of Windows enterprise policy. Absent the guest stat provider, the
proof fails closed and does not construct a successful item.

The accepted objects have the documented public IStorageItem ABI
(`4207a996-ca2f-42f7-bde8-8b10457a7f30`), stable IUnknown/IInspectable
identity, a privately named runtime class, COM task-allocated IID metadata
and true AddRef/Release. Name and Path are independently allocated guest
HSTRINGs from the existing pinned Wine COMBASE capsule. IsOfType handles
None, File, and Folder for the actual validated stat kind; no combined
selector or additional semantics are inferred. A typed guest Append
consumer takes its own references via the standard vector Append slot,
then checks both retained item objects after the caller drops its own refs.
The fixture does not implement or activate a general WinRT vector class.

The existing stat path reports only kind/existence. The proof does not
fabricate attribute flags or timestamps: Attributes, DateCreated, Basic
Properties, and write APIs report unsupported. This is **not** StorageFile,
StorageFolder class activation, IStorageFile, the native Shell #921
managed/audit path, enterprise-data semantics, or a Notepad run.
