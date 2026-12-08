#!/usr/bin/env bash
# Build the unmodified upstream GUI PE modules for port development.
# The build host's OS does not become part of the browser runtime.
set -euo pipefail

if [[ $# != 1 ]]; then
    echo "Usage: $0 BUILD_DIRECTORY" >&2
    exit 2
fi

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
wine="$root/vendor/wine"
if [[ ! -x "$wine/configure" ]]; then
    echo "Initialize the pinned Wine source: git submodule update --init vendor/wine" >&2
    exit 1
fi
for tool in gcc make bison flex x86_64-w64-mingw32-gcc x86_64-w64-mingw32-objdump; do
    if ! command -v "$tool" >/dev/null; then
        echo "Missing Wine build tool: $tool" >&2
        exit 1
    fi
done

mkdir -p -- "$1"
cd -- "$1"
# Re-run configure for this source tree so a previous Wine pin or build flavor
# cannot silently leave a stale Makefile.
"$wine/configure" --enable-archs=x86_64 --disable-tests \
    --without-x --without-wayland --without-freetype
make -j "${JOBS:-4}" \
    dlls/user32/x86_64-windows/user32.dll \
    dlls/win32u/x86_64-windows/win32u.dll \
    dlls/gdi32/x86_64-windows/gdi32.dll

# Keep the exact upstream ABI visible; this is not a list of implemented
# Execute APIs. An exported Wine stub is still a stub.
for dll in user32 win32u gdi32; do
    image="dlls/$dll/x86_64-windows/$dll.dll"
    x86_64-w64-mingw32-objdump -p "$image" >"$dll.pe.txt"
    grep -q 'file format pei-x86-64' "$dll.pe.txt"
done

# A whole Wine USER32 has resources as well as named and ordinal exports.
# Check the artifact rather than assuming the target points to the real DLL.
grep -Eq 'Entry 2 [0-9a-f]*[1-9a-f][0-9a-f]* [0-9a-f]*[1-9a-f][0-9a-f]* Resource Directory' user32.pe.txt
for symbol in RegisterClassW CreateWindowExW GetMessageW DispatchMessageW; do
    grep -Eq "[[:space:]]${symbol}$" user32.pe.txt
done
