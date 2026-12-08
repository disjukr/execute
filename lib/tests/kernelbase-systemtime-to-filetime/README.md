# KernelBase SystemTimeToFileTime

AMD64 actual PE imports with both the physical KernelBase name and the
pinned Wine timezone API-set contract (`api-ms-win-core-timezone-l1-1-0`).
The latter is an authored compatibility test, not evidence of any
particular installed application's import. Kernel32 forwarding is not in
this patch.

The conversion is deterministic UTC. It calls the bundled pinned Wine
NTDLL calendar implementation, not a host clock, registry, or timezone.
The wrapper follows Wine's field order and Win32 invalid-parameter error
while enforcing the documented SYSTEMTIME years 1601 through 30827 before
signed arithmetic. This upper-bound test is against Microsoft's documented
range, not an observation of a specific native binary outside that range.

`node build.mjs FIXTURES` and `CHROME=/path/to/chromium node check.mjs RUNTIME FIXTURES`
exercise all four compact KernelBase locale variants. For an older runtime
`--expect-missing` asserts both actual import routes reject the missing export.
