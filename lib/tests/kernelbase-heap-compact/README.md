# KernelBase HeapCompact, standard-coalescing guest heaps

The AMD64 KernelBase export returns the largest usable committed free extent in
an admitted live guest heap. Ordinary standard Wine frees already coalesce; no
Windows host heap or extra compaction is called. Limitations: LFH, delayed/debug
free, page heaps, disabled coalescing, and the bounded-scan ceiling report an
error; a busy registry or target returns ERROR_BUSY rather than deadlocking.
Private HEAP_NO_SERIALIZE requires caller exclusivity. The default process heap
does not allow this flag. Nonzero success preserves LastError; a successful
zero clears it as specified by Windows, while failures report a Win32 error and
the corresponding NTSTATUS.

The process heap lock also protects the live heap registry. The query compares
handles to registered heap addresses before dereferencing them, then keeps the
registry held until its snapshot and any private heap lock have been released.
Both locks use recursive try-acquisition: normal caller-owned heap locks and
the registry-to-private ordering during Wine thread detach cannot force an
inversion. Pinned RtlDestroyHeap unlinks from the same registry before deleting
its lock or freeing storage; debug delayed-free mutates before unlink and is
excluded. As with ordinary pointer handles, no generation identity is promised
after an address is recycled. The test-only variant validates rejection after
an actual destroy, and the worker fixture validates both directions of lock
contention separately. Test cases do not invoke destruction concurrently with
general HeapAlloc/HeapFree.

## Targeted tests

Set `ZIG` and optionally `CHROME` to the desired toolchain/browser executables.
The ordinary and stock runtime arguments point to builds of this source and its
exact base respectively; the tests do not load any native OS DLLs.

```sh
D=lib/tests/kernelbase-heap-compact
node "$D/build.mjs" /tmp/execute-heap-fixtures
for launch in kb api-set; do
  F="/tmp/execute-heap-fixtures/heap-compact-$launch.exe"
  node "$D/check.mjs" /path/to/stock "$F" R
  node "$D/check.mjs" /path/to/ordinary "$F" N
  node "$D/check-browser.mjs" /path/to/ordinary "$F" W
done
node "$D/compare-ordinals.mjs" /path/to/stock /path/to/ordinary
```

The isolated test-only variant contributes no DLL exports, and the ordinary
runtime does not offer its destructor selector. The valid registered-handle
test leaves Wine's metadata unlink and release untouched. In this optional
test build only, the unreachable invalid-handle+native-debugger print path
traps rather than reaching Wine's unsupported hosted debugger machinery:

```sh
node --import "./$D/destroy-fixture.mjs" lib/build.js /tmp/execute-heap-destroy-test
node "$D/check.mjs" /tmp/execute-heap-destroy-test /tmp/execute-heap-fixtures/heap-compact-kb.exe D
node "$D/check-browser.mjs" /tmp/execute-heap-destroy-test /tmp/execute-heap-fixtures/heap-compact-api-set.exe D
```

The shared exact-base export comparison includes every ordinary on-disk PE, all
four KernelBase locale variants and the embedded guest PE images. It expects
only the append-only KernelBase slot 72, and preserves all older
ordinal/name/forwarder triples (including NONAME entries).
