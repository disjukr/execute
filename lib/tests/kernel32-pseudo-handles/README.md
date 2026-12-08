# Kernel32: current process and thread pseudo-handles

The normal AMD64 Kernel32 includes the two pinned Wine leaf functions, and the
processthreads API set already selects this provider. The symbolic return
values represent the process and thread making the call, rather than new
handles to close or static process/thread identifiers. The original ordinals
and core gate slots are unchanged.

Build with node lib/build.js --with-tests and run the normal Node and desktop
test suites. A small authored NTDLL PE supplied by the existing test suite
enters actual guest process-cookie and thread-information query services.
Both direct and API-set fixtures verify that real query operations consume
the returned handles, including the worker's distinct thread identity and the
process's shared cookie. The test supplies no native Windows executable.
