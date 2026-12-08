# Guest KernelBase GetStdHandle

The ordinary AMD64 KernelBase provider links the pinned Wine getter
against the guest TEB/PEB layout. It only reads the three process-owned
slots: no host descriptors, console creation, setter, inheritance or
new runtime gate.

The guest starts without standard handles, so the documented result is
NULL for the three valid selectors. Invalid selectors return
INVALID_HANDLE_VALUE and set guest LastError. See [GetStdHandle](
https://learn.microsoft.com/en-us/windows/console/getstdhandle).
The tests separately check Wine's successful-call behavior of not
changing LastError.

Node and Chromium load real PE fixtures through both the exact KernelBase
and processenvironment API-set imports. The browser also creates three
read-only guest file handles against one authored in-memory item, puts
those handles only in the disposable guest's process parameters, and
compares the getter from that process and a new thread. A child launched
without inheritance starts with its own empty slots. The parent restores
its authored slots and closes all handles. No stock launch-time
redirection, host I/O, or change to child inheritance is claimed.

```sh
D=lib/tests/kernelbase-std-handle
node "$D/build.mjs" /tmp/execute-std-handle-pe
node "$D/check.mjs" /path/to/baseline /tmp/execute-std-handle-pe --expect-missing
node "$D/check.mjs" /path/to/candidate /tmp/execute-std-handle-pe
CHROME=chromium node "$D/check-browser.mjs" /path/to/baseline /tmp/execute-std-handle-pe --expect-missing
CHROME=chromium node "$D/check-browser.mjs" /path/to/candidate /tmp/execute-std-handle-pe
```
