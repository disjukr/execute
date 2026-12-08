# Ordinary guest DLL attach result

This standalone Chromium contract check compares two independent disposable
AMD64 guests. Each calls ordinary `LoadLibraryW` once on an authored DLL.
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
