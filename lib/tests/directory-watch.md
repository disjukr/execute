# Directory-watch provider probe

From `lib`, run `pnpm test:directory-watch`. Set `CHROME` if Chromium
is not available as `google-chrome`. These fixtures don't rebuild Wine
and do not contact a native filesystem or external network.

The host adapter receives explicit absolute drive paths and resolves
`watchDirectory` only when its baseline is installed. A private
`MessagePort` transfers scoped, bounded notification batches between
the host and the owning broker; **it is not a guest message ABI**.
The broker must assign process identity and release the owner's
subscriptions on exit. The port owner tears it down on session exit.
No watch starts automatically. Delivery is not yet wired to
Shell32 or a Windows file-change message.
