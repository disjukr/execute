# Ordinary guest DLL attach result

This standalone Chromium contract check compares independent disposable
AMD64 guests. The first two each call ordinary `LoadLibraryW` once on an authored DLL.
One DLL accepts process attach, the other returns `FALSE` from a minimal
DllMain. The guest checks only the documented API results: load succeeds and
the name resolves to that image, or load fails with `ERROR_DLL_INIT_FAILED`
and the name is absent through both ordinary name encodings. No returned handle from the failed branch is used
beyond comparing it with NULL. There is no retry, export lookup, custom guest
code entry, native Windows input, or runtime change.

See [LoadLibraryW](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryw)
and [GetModuleHandleW](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getmodulehandlew).

From the repository root using the pinned tools in `mise.toml` and an
ordinary runtime built by `node lib/build.js` from the same revision:

```sh
D=lib/tests/ordinary-loader-attach-result
node "$D/build.mjs" /tmp/execute-attach-probe
CHROME=chromium node "$D/check-browser.mjs" /path/to/ordinary-runtime /tmp/execute-attach-probe
```

The runner prints both observed results before checking the contract. To run
only the independent success case, append `--control-only`. The control also
checks an ordinary same-thread self-name lookup inside a successful DllMain
and a real Worker before/around/after the load. DllMain never waits for the
Worker.

The third case first loads the control DLL in the owner thread. A real
Worker sees that same borrowed handle, tries to load the second DLL, and
verifies that its rejected process attach leaves it absent in both name encodings.
The owner still sees the successful DLL and not the rejected one. A separate
guest child process starts with neither name, repeats both loads, and exits
without disturbing the parent's observations. These assertions cover
Windows loader API results, not physical image retirement, reference counts
or an independent backing-image ownership registry.
