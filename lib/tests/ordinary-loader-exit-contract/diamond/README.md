# Ordinary AMD64 loader diamond

Four authored DLLs import each other as A→B/C→D. The executable dynamically
loads only A. B and C require D to have attached before their own attach,
and A requires both branches to have attached. D attaches once. Both
branches call D's ordinary exported ticket service: successive branch pairs
must return 1,2 and 3,4 from the same sequence.

```sh
node lib/tests/ordinary-loader-exit-contract/diamond/build.mjs build/loader-diamond
CHROME=chromium node lib/tests/ordinary-loader-exit-contract/diamond/check-browser.mjs lib/dist build/loader-diamond
```

Set `ZIG` if Zig is not on PATH. The checker runs two fresh guest process
groups from the same authored images. Each must have an initially absent
graph and start a fresh ticket sequence. This tests ordinary loader attach
and shared dependency identity only. It does not test reference release,
unload, TLS, or physical memory behavior.
