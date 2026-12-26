# Vulkan driver and WebGPU renderer

These files come from [unkernel at 81da182](https://github.com/pithings/unkernel/tree/81da182fb05da2259df2f1fc886f75b24cbddd40).
Execute builds the Windows port in [lib/wine/vulkan](../../lib/wine/vulkan/build.mjs).

| Local directory | Upstream directory | Files | License |
|---|---|---|---|
| `icd/` | `vk/icd/` | `icd.c`, `kwvk.h`, `link.c`, `spirv.c`, `spirv.h`, `wsi.c` | [GPL-2.0-or-later](LICENSE) |
| `renderer/` | `js/core/` | `vk-exec.ts`, `vk-formats.ts`, `vk-host.ts` | [MIT](LICENSE-MIT) |

Keep both directories and the two license files at the same revision. The
source files are unmodified. The build applies the Win32 transport and WebGPU
changes, then distributes the guest driver and browser renderer separately.
