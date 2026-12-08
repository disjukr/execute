# Compact KernelBase module lookup

Three library-loader imports from the installed AMD64 UCRT are backed by the
existing compact guest Kernel32 lookup routes: GetModuleFileNameW,
GetModuleHandleW, and GetProcAddress. These routes use the same guest module
registry and mapped PE loader which existing Kernel32 callers use. No DLL
loading flags, reference-count changes, or unload support are added.

The AMD64 direct and libraryloader API-set fixtures both use an authored
loaded DLL with a named symbol, an ordinal-only symbol, and a forwarding
export. They check Unicode guest filenames, bounded truncation, name lookup
without loading a missing DLL, callable named/ordinal/forwarded exports, and
lookup failures. The result follows the current compact guest Kernel32
contract; this does not claim additional native Windows loader policy.

Build with `node lib/build.js --with-tests <runtime>` and run
`node lib/tests/check.mjs <runtime>` or the standard desktop suite.
