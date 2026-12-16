# Execute's kwemu patches

The `vendor/unkernel` submodule pins [pithings/unkernel](https://github.com/pithings/unkernel)
at [x86-exp revision `ca27783`](https://github.com/pithings/unkernel/commit/ca2778322a1db41293758d564afb1dd1a93e302b)
from [PR #100](https://github.com/pithings/unkernel/pull/100) (kwemu ABI 10).
Initialize it alongside Wine.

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
  `KW_SHARED_X64_DECODE`. Each CPU keeps scratch space for decode and code
  emission. The cache announces pages using kwemu’s shared page tracking
  and rechecks newly published decodes before reuse.
- `0003` compares consecutive x64 block bytes in words, with byte checks for
  the tail and no reads beyond the decoded page.
- `0004` adapts the four-way cache and heat-based eviction from upstream
  [b6e533c](https://github.com/pithings/unkernel/commit/b6e533c1d4991af539b5d078e3666c627ac8a304)
  to Execute’s shared x64 table. The 4096 JIT slots are unchanged. Victim
  selection excludes blocks in use, and ages only idle counting blocks.
- `0005` keeps execution translations across code epochs in shared mode.
  Every block entry checks the live mapping and instruction bytes, including
  JIT entries. Remote code writes still force an exit. Upstream maintains
  page references and synchronizes the write TLB.
- `0006` connects the shared blocks to upstream's SIMD emitter and scalar
  helpers. JIT modules import their worker's memory64 function table.
  During both emission and helper execution the caller holds a reader
  reference to the shared block, including its original instruction bytes.
- `0007` stores decoded generic operands in the unused tail of a shared
  block. Full blocks continue to unpack the remaining instructions in
  place. This adds no per-CPU memory and keeps byte validation unchanged.
- `0008` reuses the x87 memory operand address for the saved data pointer.
  Single and double precision loads use the access checks already performed
  for the instruction, including both pages of a split operand.
- `0009` reuses kwemu's memory operand encoding for common x87 arithmetic
  and data transfers in shared blocks. One spare slot stores the address
  calculation. Arithmetic, rounding, memory checks and fault handling stay
  in kwemu. Each call checks the live exception masks and uses the ordinary
  packed instruction when precise exception handling is needed.
- `0010` uses the scalar memory helpers for cached, masked x87 single
  precision loads and stores. They handle page splits and alignment without
  a separate probe. A failed store restores the pre-conversion status word
  and leaves the stack and instruction pointers untouched.
- `0011` groups adjacent cached x87 operations in a shared block. One
  helper call covers their address register reads. Mask changes, faults
  and early exits return control at the original instruction index.
- `0012` dispatches common masked real arithmetic from the cached operand.
  For 24-bit round-to-nearest, a normalized product or aligned sum that
  fits exactly in 64 bits can be rounded there, keeping the x87 exponent
  range and exception flags. Other cases use kwemu's extended operations.
- `0013` retains a small set of shared block reader references during a
  single emulator run. A hit still checks the live execution mapping, ISA,
  code-page tracking and original bytes. References are released on
  replacement and at every return to the host.
- `0014` handles common masked x87 register moves and comparisons in the
  shared helper, reusing stack operations and preserving status flags.
  FNSTSW AX writes a general register, so it remains outside these groups.
- `0015` checks the tail of each decoded block with an overlapping word
  ending at the last instruction byte. Short blocks use narrower loads,
  including when the block ends on an executable page boundary.

To update, advance the submodule pin and rebase the numbered patches against
the new emulator sources. Drop hunks already in upstream, then run
`node lib/build.js build/windows-tests --with-tests` and
`node lib/tests/check.mjs build/windows-tests`. Run the Chromium desktop
suite as well for the worker JIT, including the WoW64 MMX, SSE and x87
arithmetic fixture and the AMD64 cross-thread code change test. Keep general
Execute build wiring outside the upstream patches.
