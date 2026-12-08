# AMD64 MulDiv fixture

This freestanding PE fixture has 58 expectations measured by a standalone AMD64
caller against distinct native System32 `kernel32.dll` and `kernelbase.dll`
`MulDiv` addresses. Both providers match all rows and preserve the preseeded
thread LastError. Native oracle identity: Windows 10.0.26300.0, both DLLs file version 10.0.26100.9974.
The expected arithmetic results are checked into the authored probe.

The row sequence tests ordinary DPI scaling, signed fractional rounding,
half-away-from-zero behavior, mathematical -1 and failure, divide-by-zero,
large 64-bit products, both numerator INT32_MIN placements, zero precedences,
INT32_MIN divisor supported including exact ties, and signed result bounds.
An INT32_MIN multiplicand fails with nonzero other multiplicand, but returns
zero when the other multiplicand is zero and divisor is nonzero.
The test does not distinguish successful -1 by mutating or interpreting
LastError. On fixture failure 100+row is a result mismatch, 170+row a
LastError mismatch; success is exit 42.

Build separately from the library; requires its existing Zig and Node toolchain:

```sh
ZIG=/path/to/zig node build.mjs ./out
node check.mjs /path/to/execute/runtime ./out
CHROME=chromium node check-browser.mjs /path/to/execute/runtime ./out
node check-ordinals.mjs /path/to/earlier/runtime /path/to/execute/runtime
```

The build creates ordinary freestanding guest PEs with separate named eager
import paths: `kernel32.dll`, `kernelbase.dll`, and the measured API-set name
`api-ms-win-core-largeinteger-l1-1-0.dll`. Windows native calls used for the
expectations were direct named system exports, not the third alias. The test
uses the supplied Execute runtime's explicit compact kernelbase provider and
no host DLLs. Run with `--expect-missing-muldiv` to confirm the precise
negative on Execute fc1099bc or 0d5466a. No Windows host is needed for this guest check.
