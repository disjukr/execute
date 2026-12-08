# AMD64 guest UTC clock

The compact `NtQuerySystemTime` and `ZwQuerySystemTime` exports read the
browser's existing UTC wall clock, in 100-nanosecond FILETIME units since
1601-01-01 (the current clock source has millisecond resolution). They
validate all eight output bytes before reading the clock; they do not
partially modify output on an inaccessible span or write a negative time.
The compact `kernelbase` functions expose `GetSystemTimeAsFileTime` and
`GetSystemTime`, with normal `kernel32` forwarders. Calendar fields, including
weekday and leap day, come from the guest's pinned Wine
`RtlTimeToTimeFields` conversion. The current date is never synthesized.

```sh
node lib/tests/guest-utc-filetime/build.mjs /tmp/execute-utc-filetime-fixture
TZ=America/Los_Angeles node lib/tests/guest-utc-filetime/check.mjs BUILD /tmp/execute-utc-filetime-fixture
CHROME=google-chrome node lib/tests/guest-utc-filetime/check-browser.mjs BUILD /tmp/execute-utc-filetime-fixture
```

The ordinary and sysinfo API-set fixtures resolve the named exports through
actual guest PE binding. Node verifies the exact epoch, scale, unchanged
overflow/readonly/null output guards and a known UTC leap-day value under a
controlled `Date.now` in the test harness only. Chromium runs the same PE
with its live clock under a non-UTC local timezone, verifies all outputs
fall in the actual wall-clock bracket, and requires UTC calendar fields.
`--expect-missing-export` verifies the known eager red on previous builds.

This does not implement a clock setter, higher-precision API, local time,
live dynamic `KUSER_SHARED_DATA.SystemTime`, or native mapped NTDLL syscall
dispatch. The browser clock does not derive time or timezone from a daemon.
