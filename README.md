# Execute

Execute runs x86 and x86-64 Windows executables in the browser with Wine 11.23, kwemu, and WebAssembly. The runtime is available as [@disjukr/execute](lib/README.md).

https://github.com/user-attachments/assets/9b88da64-a7f0-4c3b-80fa-9eb5494e5006

## Runtime architecture

![Execute runtime stack showing guest binaries, Wasm modules, JavaScript bindings, and the browser runtime](docs/runtime-stack.svg)

JavaScript reads the Windows executable (PE) and maps it into guest memory through `process.wasm`. Inside that module, kwemu executes the application's machine code and guest DLLs. For 32-bit applications, a WoW64 host switches between 32-bit application code and 64-bit services within the same emulator.

Selected Wine components, including the NTDLL heap and virtual memory routines, are compiled into `process.wasm`. A guest call to `HeapAlloc`, for example, enters Wine directly inside Wasm. Wine manages Windows allocation and protection rules, while the runtime maps guest virtual pages to offsets in WebAssembly memory. File I/O crosses into JavaScript to reach the host filesystem adapter.

Each guest thread runs in a Web Worker. Threads in the same process share WebAssembly memory and compiled code. When kwemu translates a hot x86 block to Wasm, JavaScript compiles it once and distributes the module to the process's workers. Each worker can then call that block directly from Wasm.

A separate worker runs `process-server.wasm`, built from Wine server code. It tracks processes, threads, handles, and waits. JavaScript carries requests between workers so a waiting guest thread can sleep while other threads continue executing.

## Architecture comparison

| Project | What it does | How Execute differs |
| --- | --- | --- |
| [v86](https://github.com/copy/v86) | Emulates a PC and boots a guest OS from a disk image. | Loads the Windows executable directly and uses Wine to provide Windows APIs. |
| [98.js](https://github.com/1j01/98) | Recreates the Windows 98 desktop with web apps such as JS Paint. | Runs the program’s own x86 or x86-64 machine code, as in the Pikachu Volleyball demo above. |
| [Berrry Wine](https://github.com/vgrichina/berrry-wine) | Runs 16-bit and 32-bit Windows programs with an x86 interpreter and Windows APIs written in WebAssembly Text. | Pairs kwemu’s x86-to-Wasm JIT with Wine and runs 64-bit PE files as well as 32-bit PE files through WoW64. |
| [Boxedwine](https://github.com/danoon2/Boxedwine) | Runs a 32-bit Linux build of Wine inside an x86 emulator that handles its Linux system calls. | Compiles selected Wine components to Wasm. The browser executes those directly while kwemu runs the EXE and guest DLLs. |

## License

Original Execute code is MIT-licensed. Code derived from kwemu retains its GPL-2.0-or-later license. Code derived from Wine retains its LGPL-2.1-or-later license, subject to individual file notices.

| Distributed module | License | Included components |
| --- | --- | --- |
| `process.wasm` | GPL-3.0-only | Execute, kwemu, and Wine |
| `process-server.wasm` | LGPL-2.1-or-later | Execute and the Wine server |

See [LICENSE](LICENSE) for the MIT grant and third-party notices.

### Test against the local Windows host

On the Windows machine, use a normal user shell with the project's Node,
pnpm and build tools:

```powershell
pnpm install
pnpm dev:windows-host
```

Open the **Windows host test** URL printed by Vite on the same machine.
Paste the original absolute EXE path, optionally enter an argument array
(e.g. `["--help"]`), and click **Run**. Set
`$env:EXECUTE_WINDOWS_EXE = 'C:\Path\App.exe'` before starting to run the
same EXE again on refresh. The PE runs in the browser; the helper does not
start it as a Windows process.

The test page injects the real Windows filesystem, read-only registry,
registered package dependency paths, and the System32 API-set schema into
the standard Execute props. This works without a Rieul daemon or a deployed
preview. After editing the runtime, run `pnpm build:runtime` and reload
this page. For UI-only changes, Vite reloads the page without the runtime
build. Network/Winsock is not enabled by this test harness. Run
`pnpm test:windows-host` to check the bridge validation and PE parser.

File writes are off by default. For tests that need to persist writes, set
`EXECUTE_WINDOWS_WRITE_ROOT` to an existing, dedicated test directory before
starting. Keep this server on loopback; do not proxy it, expose it to a LAN, or
share its session URL. It grants the local test page access to files and
readable registry keys under the account running Vite (no elevation needed).
The endpoint is absent from production and normal dev mode.
