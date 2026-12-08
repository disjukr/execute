# Guest KernelBase GetCommandLineW

Checks the ordinary AMD64 forwarder from KernelBase ordinal 81 to the
existing guest Kernel32 GetCommandLineW. The two probes import eagerly
from KernelBase and api-ms-win-core-processenvironment-l1-1-0.dll
respectively. Neither imports GetCommandLineW directly from Kernel32;
the probes look up that existing implementation only to check that its
result equals the other routes' result.

The probes check the exact original UTF-16 text, including quotes,
backslashes, an empty argument and a supplementary Unicode character.
They also check a default quoted executable path and the borrowed
pointer's identity with the guest PEB buffer and repeat calls. Chromium
checks the same pointer in a new guest thread and the child's separate
authored command line, then rechecks the parent's pointer and text.
Nothing frees or mutates the returned buffer. No Shell/argv parser,
host command line, host executable, or new guest service is involved.

```sh
D=lib/tests/kernelbase-command-line
node "$D/build.mjs" /tmp/execute-command-line-pe
node "$D/check.mjs" /path/to/baseline /tmp/execute-command-line-pe --expect-missing
node "$D/check.mjs" /path/to/candidate /tmp/execute-command-line-pe
CHROME=chromium node "$D/check-browser.mjs" /path/to/baseline /tmp/execute-command-line-pe --expect-missing
CHROME=chromium node "$D/check-browser.mjs" /path/to/candidate /tmp/execute-command-line-pe
```
