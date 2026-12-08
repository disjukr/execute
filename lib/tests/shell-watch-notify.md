# Native-shaped common-dialog change-notification fixture

The AMD64 guest fixture exercises the real guest Shell32 #2, #4, #644 and #645
imports, not a mocked Shell32. Windows 11 comdlg32.dll 10.0.26100.9949 has two
direct calls to #2 with these observed constants:

| Call RVA | Sources | Window message | Event mask |
|---|---:|---:|---:|
| 0x96df0 | 0x8003 | 0x052f | 0x00002807 |
| 0xb20ba | 0x8003 | 0x052d | 0x7ffffff8 |

The source flags request ShellLevel, InterruptLevel, and NewDelivery.
Neither call being observed statically implies either was reached when loading
Notepad. The second message accepts SHCNE_UPDATEDIR; the first does not.
Rieul's coarse directory snapshots must not be presented as fake UPDATEITEM
or as a rename pair just to reach the first message.

## Runnable before the bridge

Chromium runs the guest with argument 0 and an actual guest stat provider for
the fixture directory but with no watch provider. Both native-shaped
registrations must fail with ERROR_NOT_SUPPORTED, even inside an async
registration bracket, and neither may leave a partially successful
ShellLevel subscription. Genuine explicit ShellLevel registration/delivery,
thread state and Lock/Unlock lifetimes have a separate runtime fixture.

## With the optional provider in Chromium

The positive browser fixture runs the same guest with argument 1. It requires
two accepted registrations, brackets
them with the real SCNRT thread call, and then waits on a real guest HWND
message queue. The test driver should:

1. Configure an isolated watch provider for the one guest directory. Hold the
   ready acknowledgement until the authoritative initial baseline is installed,
   buffer events on that stream, and assert no initial-baseline notification.
2. After both subscription acknowledgements and the fixture's ready marker,
   cause a real mutation in the authorized fixture provider, or deliberately
   report a resync in its actual stream. Expect a directory rescan only for
   message 0x052d. Verify the masked message is not posted in the guest broker;
   the EXE rejects it too if delivered before the expected message.
3. Expect a virtual PID as lParam and one scoped guest PIDL after the ordinal
   Lock; Unlock consumes the lease, making the old cookie unusable.
4. Deregister both subscriptions. A third watch, registered synchronously
   outside the SCNRT bracket, must be ready before the guest destroys its HWND
   without deregistering. Verify all three provider streams close.
5. The focused Node broker test cancels during async ready and checks scoped
   HWND, PID, TID and stale packet denial. Lower-level directory transport
   tests independently cover provider failure, bounds/overflow and late
   callbacks. No guest callback receives a host pointer.

The fixture uses a controlled provider, not an implicit host watch. Passing it
establishes the PE-to-provider-to-PE path, not that stock Notepad's real dialog
initialized or refreshed.
