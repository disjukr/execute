# Pulmu

Independent x86-to-WebAssembly engine under development in MoonBit. The module
has its own [MIT license](LICENSE). It does not import the Zig compiler or
kwemu. Execute still uses its existing engine in `lib/`.

Use MoonBit 1.0.0-rc2 (tested with `ca74ebe6d`) from this directory.

```sh
moon check --deny-warn
moon test --target wasm
moon test --target wasm-gc
moon test --target native
```

## Differential tests

Run `pnpm test:pulmu:moonbit` from the repository root with MoonBit and
the project's normal Zig toolchain on PATH. Set `PULMU_FULL=1` to continue
through the final return in every program. The test loads self-contained
AMD64 PE fixtures at their image addresses and compares the Wasm and WasmGC
interpreters with a separate kwemu test instance at instruction boundaries.
It checks registers, flags, XMM, the stack and writable data. The standalone
interpreter modules have no host imports.

These tests cover the CPU at the entry point. The fixture loader supplies
a writable mapping and a zero return address in place of Windows startup.

## Development proofs

With a supported SMT solver on PATH (tested with Z3 5.5.0), run
`node prove.mjs`. This runs `moon prove x86/flags`. On Windows RC2, Why3
can mistake a long-path prefix for a directory. In that case the script
submits the freshly emitted WhyML to the same toolchain using normal
Windows paths. An unproved goal fails the command.

The contracts use mathematical integers with explicit operand bounds.
They check the carry and borrow of bounded unsigned addition and
subtraction including carry-in, even at the 64-bit boundary. The
executable comparisons avoid overflowing intermediates. These are
properties of those two functions. The definitions of x86 instructions,
the decoder and the generated code require separate validation.

No solver, proof harness or verification pass runs in a guest or as part of
a regular build.
