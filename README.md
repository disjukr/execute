# Execute

Execute runs x86 and x86-64 Windows programs in the browser with Wine 11.23, [Pulmu](pulmu/README.md) and WebAssembly. The runtime is available as [@disjukr/execute](lib/README.md).

On Windows, run `pnpm dev:chrome` and open the printed local link to try your
installed x64 Chrome on Execute's virtual desktop with a fresh in-memory
profile. It opens DuckDuckGo with public web access. Add `--folder DIR` to
put a copy of a local test folder on the guest desktop.
Use `pnpm dev:chrome --offline` for the local test page. See the
[Windows Chrome walkthrough](dev/README.md#windows-chrome) for setup, site
options and tests for navigation, text input and relaunch.

Run [the Windows apps desktop](dev/README.md#windows-apps) with
`pnpm dev:apps` to try local copies of SumatraPDF, Bandizip, BandiView
and Blender on sample files. BandiView conversion and Blender CPU rendering
have separate command-line tests.

Try the Win64 Vulkan driver in a WebGPU browser with
[`pnpm dev:godot`](dev/README.md#godot-on-vulkan) to open the Pong demo
in Godot, or [`pnpm dev:blender --vulkan`](dev/README.md#isolated-blender-desktop)
to edit the default scene in Blender 5.2. Both use local Windows binaries.

Pulmu is Execute's x86 CPU, written in MoonBit. To compare baseline
compilation with automatic Tier 2 promotion, run `pnpm bench:pulmu --hot`
or `pnpm bench:pulmu --godot`. Both modes can use precompiled DLL pages.
See the [developer guide](dev/README.md) for the build tools and tests.

https://github.com/user-attachments/assets/9b88da64-a7f0-4c3b-80fa-9eb5494e5006

## Runtime architecture

![Pulmu's interpreter, JITs and AOT code share a CPU frame. Wine supplies Windows services. DirectX and Vulkan commands reach WebGL2 or WebGPU through guest DLLs.](docs/runtime-stack.svg)

JavaScript maps the Windows executable and DLLs into guest memory. For a 32-bit program, the WoW64 host switches between i386 code and AMD64 services. Each guest thread runs in a Web Worker.

The build embeds two Pulmu modules in `process.wasm`. The execution module contains the x86 decoder, [Tier 0 interpreter](pulmu/tier0/README.md), dispatcher and memory adapter. The compiler translates guest code to Wasm. All tiers use the same calling convention and CPU frame in shared Memory64, so a thread can change tiers at a block boundary.

[Baseline JIT workers](pulmu/tier1/README.md) compile frequently visited blocks while the interpreter runs. [Tier 2](pulmu/tier2/README.md) uses observed transfers and baseline analysis to optimize hot paths. The build also produces [Tier 3 packs](pulmu/tier3/README.md) for bundled DLLs. Before reusing a translation, the runtime checks the whole instruction window against the bytes mapped in the process.

Wine's NTDLL heap and virtual memory routines run inside `process.wasm`. A separate worker runs `process-server.wasm` to manage processes, handles and waits. JavaScript connects these workers to the browser's storage, networking, input and graphics APIs.

The [diagram source](docs/runtime-stack.mjs) generates the [SVG](docs/runtime-stack.svg) with `node docs/runtime-stack.mjs`.

### DirectX and Vulkan

Pulmu executes the application's x86 instructions. Guest graphics DLLs pass rendering commands to the browser. For example, TrackMania Nations Forever uses Direct3D 9 on WebGL2, while [Helltaker](dev/README.md#helltaker-on-direct3d-11) uses Direct3D 11 on WebGPU.

| Guest API | Browser backend | How Execute draws |
| --- | --- | --- |
| DirectDraw and Direct3D 7–9 | WebGL2 | [Legacy devices](lib/wine/d3d9/) share the [D3D9 renderer](lib/browser/graphics/d3d9-runtime.js) for surfaces, textures and draws. The supported OpenGL calls through WGL use this backend too. |
| Direct3D 10–11 and Direct2D | WebGPU | [DXGI](lib/wine/dxgi/) manages surfaces and swap chains. The [renderer](lib/browser/graphics/d3d11-runtime.js) translates supported DXBC shaders to WGSL. |
| Direct3D 12 | WebGPU | The [D3D12 runtime](lib/wine/dxgi/d3d12.c) records command lists in guest memory and submits them in queue order. |
| Vulkan | WebGPU | The [unkernel submodule](vendor/unkernel) supplies the Win64 driver and renderer. Execute's [Vulkan integration](lib/browser/graphics/vulkan-runtime.js) translates SPIR-V shaders to WGSL. |

Support varies by operation and shader. See the [graphics backend design](docs/graphics-backends.md#guest-api-routes) and [graphics and Windows API coverage](lib/README.md#graphics-and-windows-api-coverage) for details.

## Architecture comparison

| Project | What it does | How Execute differs |
| --- | --- | --- |
| [v86](https://github.com/copy/v86) | Emulates a PC and boots a guest OS from a disk image. | Loads the Windows executable directly and uses Wine to provide Windows APIs. |
| [98.js](https://github.com/1j01/98) | Recreates the Windows 98 desktop with web apps such as JS Paint. | Runs the program’s own x86 or x86-64 machine code, as in the Pikachu Volleyball demo above. |
| [Berrry Wine](https://github.com/vgrichina/berrry-wine) | Runs 16-bit and 32-bit Windows programs with an x86 interpreter and Windows APIs written in WebAssembly Text. | Runs AMD64 and i386 programs with Pulmu and Wine, including WoW64 transitions. |
| [Boxedwine](https://github.com/danoon2/Boxedwine) | Runs a 32-bit Linux build of Wine inside an x86 emulator that handles its Linux system calls. | Compiles selected Wine components to Wasm. The browser executes those directly while Pulmu runs the EXE and guest DLLs. |

## License

Original Execute and Pulmu code is MIT-licensed. Third-party components and derived code retain their individual licenses.

| Distributed module | License | Included components |
| --- | --- | --- |
| `process.wasm` | GPL-3.0-only | Execute, the embedded Pulmu modules and Wine |
| `process-server.wasm` | LGPL-2.1-or-later | Execute and the Wine server |

See [LICENSE](LICENSE) for the MIT grant and third-party notices.
