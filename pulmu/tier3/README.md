# Tier 3 · Ahead-of-time compilation

Tier 3 prepares relocatable Wasm for DLLs and selected application pages.

**At build time**, [packagePulmuCpu](pack/build.mjs) collects PE entry
points, exports, unwind ranges and discovered successors through
[image analysis](analysis/images.mjs). Optional [profiles](profile/training.mjs)
supply hot entries and pack preferences. The build deduplicates exact
instruction windows, compiles them with the shared backend, then
[verifies](pack/verify.mjs) and [packs](pack/encode.mjs) the resulting code.

**At runtime**, [createPulmuAot](pack/lookup.mjs) uses a compact page key
to find candidates. The [pack reader](pack/packs.mjs) checks the payload
and the runtime compares the full fetch window before installation.

**Handoff.** A verified entry can run on its first visit using the same
Memory64 frame as the other tiers. If a page is missing, has changed or is
still loading, [Tier 0](../tier0/README.md) and [the JIT](../tier1/README.md)
can continue. A page key alone never authorizes a translation.
