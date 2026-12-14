# Execute's kwemu patches

The `vendor/unkernel` submodule pins [pithings/unkernel](https://github.com/pithings/unkernel)
at x86-exp revision `02c840b` (kwemu ABI 8). Initialize it with the Wine checkout:

```sh
git submodule update --init vendor/unkernel vendor/wine
```

`lib/build.js` exports only the needed kwemu files from the pinned Git tree
into a temporary directory, applies `patches/*.patch` in filename order, and
uses this directory's Zig build recipe. No Linux guest is built, and neither
submodule is modified. Zig 0.16, Git and tar are required for this build.

- `0001` retains the x64 mixed-mode JIT fixes from
  `disjukr/unkernel@e8c0072ad95459ce358959ec5aa7770ec45efd02`. The larger data TLBs and
  reverse mapping of write TLB entries are now upstream.
- `0002` holds Execute's browser runtime changes: the shared x86-64 decode
  cache, process-wide block JIT and runtime bridge. C callers define
  `KW_SHARED_X64_DECODE`.
- `0003` compares consecutive x64 block bytes in words, with byte checks for
  the tail and no reads beyond the decoded page.
- `0004` adapts the four-way cache and heat-based eviction from upstream
  [b6e533c](https://github.com/pithings/unkernel/commit/b6e533c1d4991af539b5d078e3666c627ac8a304)
  to Execute’s shared x64 table. The 4096 JIT slots are unchanged. Victim
  selection excludes blocks in use, and ages only idle counting blocks.
- `0005` keeps execution translations across code epochs in shared mode.
  Every block entry checks the live mapping and instruction bytes, including
  JIT entries. Remote code writes still force an exit. Already marked code
  pages need only an atomic load.

To update, advance the submodule pin and rebase the numbered patches against
the new emulator sources. Drop hunks already in upstream, then run
`node lib/build.js build/windows-tests --with-tests` and
`node lib/tests/check.mjs build/windows-tests`. Keep general Execute build
wiring outside the upstream patches.
