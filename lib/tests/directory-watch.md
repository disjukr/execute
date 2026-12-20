# Directory-watch provider probe

From `lib`, run `pnpm test:directory-watch`. Set `CHROME` if Chromium
is not available as `google-chrome`. These fixtures don't rebuild Wine
and do not contact a native filesystem or external network.

The host adapter receives explicit absolute drive paths and resolves
`watchDirectory` only when its baseline is installed. A private
`MessagePort` transfers scoped notification batches between the host
and the owning broker. The first directory read sets the per-handle buffer
size. If the records exceed that byte count or the provider reports a loss,
the reader receives a zero-byte completion and can rescan.
The broker must assign process identity and release the owner's
subscriptions on exit. The port owner tears it down on session exit.
Only an explicit request starts a watch. The shell, Win32 change
notification events and directory reads share this transport.

Use `memoryFileSystem(initial, {watchChanges:true, trackTimes:true})`
for a local drive that emits notifications and records FILETIME timestamps
on writes. Both options default to false. The Chrome test desktop enables
both for its ephemeral guest drive.

The AMD64 `bundled-dlls` fixture opens a directory with
`FILE_FLAG_BACKUP_SEMANTICS` and `FILE_FLAG_OVERLAPPED`, associates an I/O
completion port and reads `FILE_NOTIFY_INFORMATION` records. It checks an
addition, a rename between reads and cancellation. The JS tests also check
process ownership, page boundaries, UTF-16 paths, filter masks and overflow.
A provider that only reports a generic content change triggers the last-write
filter. Providers can use the optional `changes` mask to report more detail.

Directory reads currently support one outstanding request per handle with a
fixed filter and recursion setting. Reopen the directory to change the watch.
APC completion routines are unsupported. Overflow completes with zero bytes
so the guest can rescan the directory.

Set `EXECUTE_TEST_PID_REUSE=1` for the Chromium desktop suite to run
`file-lifetime.exe`. It launches a child twice with the same Wine PID,
using short-lived threads to advance the ID pool between launches. Each
child must independently start a watch, create a file, read back its own
write and receive the notification. The worker broker assigns a fresh
owner for each process lifetime, including when the PID is recycled.
