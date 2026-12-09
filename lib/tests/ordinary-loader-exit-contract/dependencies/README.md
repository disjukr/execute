# Guest combined release with an imported DLL

This is an authored, freestanding AMD64 dependency test. `dependent-a.dll` has
a real PE import of `dependency-b.dll`. A's process attach checks B is already
callable. The executable records explicit process detach events in its own
storage; it does not call a DLL export after giving its last reference away.

```sh
node lib/tests/ordinary-loader-exit-contract/dependencies/build.mjs build/exit-dependencies
CHROME=chromium node lib/tests/ordinary-loader-exit-contract/dependencies/check-browser.mjs lib/dist build/exit-dependencies
```

Use a plain runtime build with assets and set `ZIG` if Zig is not on PATH.
Stock mode verifies both modules stay visible and callable after normal
`ExitThread`, then requires the combined binary to fail eager binding for
`FreeLibraryAndExitThread`. This does not claim that stock unloads anything.

Pass `--expect-behavior` only for an AMD64 runtime that implements the combined
operation for actual dependencies. The retained test transfers A's counted
reference to a worker and checks that A alone detaches, while the independently
owned B remains callable. A second worker releases that counted B reference.
The cascade test gives only A's reference to the worker and expects A then B
to detach once, with both names then absent. Each worker must publish its exact
exit value without executing its continuation. The owner remains alive.
This verifies process-attach/detach ordering, not TLS callback or physical
reclamation behavior.
