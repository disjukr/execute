# Test against the local Windows host

On the Windows machine, use a normal user shell with the project's Node,
pnpm and build tools. The Vulkan shader translator builds with the browser
runtime using the same JavaScript toolchain.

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

The test page injects the real Windows filesystem and registry,
registered package dependency paths, and the System32 API-set schema into
the public props of `@disjukr/execute`. For the public AppModel runtime
contract, the guest copy of the schema uses Wine's KernelBase mapping when
Windows delegates to kernel.appcore. Explicit DLL paths and importer-specific
overrides retain their usual resolution. The page, Vite config, HTTP bridge,
and PowerShell helper all live here. The library only handles guest I/O
through those provider interfaces. This works without a Rieul daemon or a deployed
preview. After editing the runtime, run `pnpm build:runtime` and reload
this page. For UI-only changes, Vite reloads the page without the runtime
build. The page reports the guest's exit code even when it opens no window
and produces no output. A startup failure is shown separately.
The harness supplies no host network transport. PE32 guests can exchange
TCP streams and UDP datagrams over loopback within one process. Run
`pnpm test:windows-host` to check the bridge validation and PE parser.

The host passes registered package paths and the current account’s registry
to Execute. The same runtime as the browser app selects the XAML dispatcher
and pairs DXGI with the selected D3D11 implementation. The guest
loads the bundled Wine DirectWrite DLL and enumerates installed fonts
through the host registry. The Calculator and packaged Notepad tests
check that the host never supplies dwrite.dll.
The guest can enumerate a software adapter when the provider supplies an
AMD64 System32 D3D10Warp image with a valid driver entry point and version.
The adapter belongs to the emulated process. Enumeration alone does not
establish that D3D11 can create a device or render a frame.

With the runtime built and `zig` on PATH, set `EXECUTE_TEST_CHROME` to the
Chrome executable and run `node dev/windows-host-exit.test.mjs` to verify
this behavior using temporary guest EXEs and a fresh browser profile.

On Windows, append `--notepad` to test the installed System32 editor in a fresh
profile, or `--notepad "C:\Program Files\WindowsApps\…\Notepad\Notepad.exe"`
to test an installed package. The probe reports child exit codes and WinRT
fail-fast and stowed HRESULTs from guest workers. It requires
an editor canvas that visibly responds to typing. It does not save a document.

On Windows 11 with Windows Terminal installed, you can exercise the packaged
app and its own OpenConsole child with a fresh browser profile.

```powershell
$terminal = Join-Path (Get-AppxPackage Microsoft.WindowsTerminal).InstallLocation WindowsTerminal.exe
node dev/windows-host-exit.test.mjs --terminal-ui $terminal
node dev/windows-host-exit.test.mjs --terminal-powershell $terminal
node dev/windows-host-exit.test.mjs --terminal-tabs $terminal
node dev/windows-host-exit.test.mjs --terminal-menu $terminal
node dev/windows-host-exit.test.mjs --terminal-panes $terminal
```

The first command opens a Command Prompt tab and compares the pixels of
`set /a 6*7` with a separately printed `42`. It also double-clicks the
result and uses Ctrl+Shift+C and Ctrl+Shift+V to paste it into another
command through the guest clipboard. Finally it runs `exit` and checks that
the process exits successfully and the taskbar entry disappears. The second launches without
arguments and expects Windows PowerShell 5.1 as the default profile. It
checks the arithmetic result against the output of a child `cmd.exe`.
Both tests check that Korean preedit text appears in place, disappears on
cancellation and updates as a syllable is composed. They compare committed
Korean text and an emoji with a direct text commit. They also compare the emoji on the input line with the output,
cancel a pending command with Ctrl+C and repeat the calculation.
The third also clicks the XAML new-tab button, verifies a different result
in the second shell, scrolls through `1..42`, and switches between both tabs.
It checks that closing the second tab preserves the first shell and that
the first shell still responds. The fourth drags, maximizes, minimizes and
restores the window, checks the profile chevron, selects Windows PowerShell
from the first menu entry and verifies that `8*9` prints `72`. The tab and
menu tests assume the standard top tab strip at 96 DPI. The fifth opens
two Command Prompts side by side, changes focus during a Korean composition,
checks for stale text after cancellation, verifies calculations in both panes,
recalls a command with Up and Enter, exits the right shell, and checks
that the left pane expands and still accepts input.
The first two tests reconstruct the package from its registered search paths,
manifests and the current user's Shell Folders registry values. The remaining
tests use the Windows registration provider's full metadata. All of them
redirect local and roaming AppData into temporary directories, check the
PSReadLine history when running PowerShell and clean up after each run.
All five require WebGPU. Set `EXECUTE_TEST_STARTUP=timing` for the prompt
and interaction timings or `EXECUTE_TEST_STARTUP=profile` for worker details.

On Windows 11 with Calculator installed, run
`node dev/windows-host-exit.test.mjs --calculator-handoff` to check that the
guest System32 launcher selects the installed Calculator package.
For any launcher, the development host can look up a bare URI scheme through
Windows registrations. It requires one registered handler and an application
entry in that package's manifest. The target runs inside Execute after the
launcher exits successfully. Native shell activation and URI payloads are
not supported. To test a different launcher and scheme, run
`node dev/windows-host-exit.test.mjs --protocol-handoff ms-clock: Microsoft.WindowsAlarms_8wekyb3d8bbwe`.
This builds a separate guest that calls `ShellExecuteExW`.

`--calculator-model` continues into the package and checks all ten display
values for 6 × 7 and 2 + 3. This builds a test-only COM module in a temporary
copy of the runtime, using the standard view model interface from Calculator
11.2607. After launch dispatch the probe activates a separate instance of
the installed StandardCalculatorViewModel on the guest UI thread. It reads
DisplayValue after each command. This test does not interact with the window's
own model or check XAML painting, pointer input or keyboard routing.

Use `node dev/windows-host-exit.test.mjs --calculator-ui` to exercise the
installed app through its window. This assumes the 320 × 500 standard
layout and light theme of Calculator 11.2607. It checks the three menu bars,
opens the navigation pane, checks the selected mode, keypad occlusion, settings
icon, noise, rounded mask and the blurred edge of the equals key, then closes
the pane. It clicks 4, 2, clears the display, clicks 6 × 7 = and compares the
result line to the typed digits.
The probe waits for each digit at the right edge without moving the mouse
off the pressed key. It checks key labels, minimizes to the taskbar, restores,
maximizes, checks the wide layout, restores the result and closes the window.
It requires exit code 0 and reports time from package activation to the
first visible result and title icon. Set `EXECUTE_TEST_GUEST_SCREENSHOT` to a PNG
path to capture the last result and a second image with the suffix
`.menu.png` for the open pane. Allow time for software rendering.

Set `EXECUTE_TEST_WEBGPU=1` with `--calculator-ui` to require ordinary and
acrylic WebGPU submissions. The probe reports bytes passed to writeTexture,
command encoding time including upload calls, and elapsed time from submission
to queue completion callbacks. These are totals per label. Queue time includes
scheduling and earlier work. The probe rejects uncaptured GPU errors and
explicit texture-to-buffer copies. Browser-internal copies and Canvas imports
are outside these counters. Set `EXECUTE_TEST_WEBGPU=loss` to destroy the
device with the pane open, require a Canvas repaint and finish on Canvas.

For shorter startup probes, use a fresh Chrome profile per invocation and
point EXECUTE_TEST_PUBLIC_DIR at a built public directory if necessary.

```powershell
$env:EXECUTE_TEST_WEBGPU = "1"
$env:EXECUTE_TEST_STARTUP = "timing"
$editor = Join-Path (Get-AppxPackage Microsoft.WindowsNotepad).InstallLocation "Notepad/Notepad.exe"
node dev/windows-host-exit.test.mjs --calculator-ui
node dev/windows-host-exit.test.mjs --notepad "$editor"
```

Marks in milliseconds start just before navigation, excluding Chrome and
server startup. The probes poll for visible content, then stop after opening
the Calculator menu or entering nine characters and seeing Notepad's tab and
status updates. Unset EXECUTE_TEST_STARTUP for the full UI tests. The default
outputs are `build/calculator-startup.json` and `build/notepad-startup.json`.
Set EXECUTE_TEST_STARTUP_OUTPUT to keep separate runs.

Use `profile` instead of `timing` for a separate diagnostic run. It patches a
temporary runtime copy. Worker intervals end at `time` relative to navigation.
Active milliseconds exclude broker, mapping and futex waits. DLL attribution
samples the end of each slice and groups slices over 20 ms separately.
Calls contain counts and elapsed milliseconds, including intentional sleeps.
The `services` map counts worker steps ending on a service return instruction,
using the built-in gate order from the checkout. Profile matching assets.
Callbacks within a step and services that exit directly can be absent.
Use these counts for call frequency only. A slice ending at a heap service
may have spent most of its time in the caller.
For the shared JIT, `published` counts generated modules. Each worker
reports its own `installed` instances, `retired` table entries and
`installMs` spent updating the table. The latter excludes compilation
in the broker. Intervals can be incomplete at shutdown. Concurrent
workers overlap.
Chrome samples every 5 ms through first display where DevTools responds.
Blocking calls can appear as top frames. Compare elapsed times using timing
runs because instrumentation adds overhead.

The guest uses the installed DirectComposition library and the Wine server
owns its unnamed surface handles. The [composition probe](fixtures/windows-composition-input.c)
checks handle lifetime and rejects invalid access and mismatched object types.

Use `--spelling` to exercise the installed Windows spelling factory from
a guest STA. The probe enumerates languages, checks language support and
verifies the calling apartment after releasing both interfaces. An empty
dictionary list is valid. This does not test spelling corrections.

To enable persistent writes, set either or both roots before starting Vite:

```powershell
$env:EXECUTE_WINDOWS_WRITE_ROOT = 'C:\Path\To\AnExistingTestDirectory'
$env:EXECUTE_WINDOWS_REGISTRY_WRITE_ROOT = 'Software\MyExistingExecuteTestKey'
pnpm dev:windows-host
```

File writes create or replace files in the configured test directory. Registry
writes create or replace raw values, including the default value, in the
configured subtree of `HKEY_CURRENT_USER` (32-bit or 64-bit view). Prepare any
keys you need beforehand; writing a value does not create or delete a key.
Registry reads include value enumeration and key metadata in either view.
Each provider remains read-only if its setting is absent. Do not use roots
containing data you do not want the test app to modify.

Keep this server on loopback. Do not proxy it, expose it to a LAN, or share
its session URL. It runs with your Windows account's access without elevation.
The endpoint is absent from production and normal dev mode.

For an isolated Wine GUI loader comparison, set
`EXECUTE_WINDOWS_WINE_GUI_DIR` to a local folder containing the matching Wine
`user32.dll`, `gdi32.dll`, and `win32u.dll` PE builds, plus Execute’s guest
`dwmapi.dll` and `shell32.dll` from the same runtime build. The dev page
offers the read-only DLLs before the ordinary package candidates and logs
their hashes when read. Start a fresh browser run, and record the runtime
Wasm hash separately. This is an opt-in diagnostic, not full Wine GUI support.

The guest Shell32 overlay currently provides Wine's command-line parser and
the Execute-backed tray notifications. It does not run Windows Explorer,
delegate to the host shell, or imply that unrelated shell exports are supported.

## Running heap tests on Windows

Windows builds skip `api-set-heap-allocation.exe` by default because Defender
can block the generated fixture. The Node and Chromium runners use the cases
selected at build time, including the direct KernelBase heap allocation test.
To include the API-set heap allocation case on Windows, set
`$env:EXECUTE_SKIP_API_SET_HEAP_ALLOCATION = '0'` before building the tests.
Other platforms include the case by default. Set the variable to `1` to skip it
on any platform.

## Experimental AMD64 function compilation

Windows launchers use Pulmu by default for AMD64 guests. This includes
startup compilation, hot functions, traces across functions, launch
profiles and precompiled functions from bundled DLLs.

```sh
pnpm dev:godot
pnpm dev:blender --vulkan
pnpm dev:apps --open sumatra
pnpm dev:chrome --offline
```

For comparison, add `--no-pulmu` to skip the compiler pool, profile and
compilation cache. The bundled DLL optimizations stay active.
The existing `--pulmu` flag still selects background compilation explicitly.

Reload the same URL to exercise startup with the learned profile. The
browser keeps image identifiers, hot relative addresses and instruction
counts for frequently used cycles in IndexedDB for this origin. It also
caches generated Wasm for hot functions. These binaries contain guest
program bytes and constants. Use a trusted origin and clear the
`execute-pulmu` database to discard both the hints and compiled code.
Restarting the server on a new port starts a new profile.
To keep the same origin across restarts, choose an unused loopback port
and run e.g. `pnpm dev:godot --port 4173` each time. Open the
freshly printed URL in the same browser profile. The random path still
changes on every launch. Use separate ports for unrelated projects.

To trace compilation and actual execution, append `#trace-pulmu` to the
URL before loading it and enable verbose console messages. The counters
are cumulative per guest thread. The `group` field separates launches
that reuse the same PID and TID, including a project import followed by
the game. Run `window.pulmuStats()` in the host
console for a summary. The `startup` counters show how many translations
of file bytes were ready or pending when requested by the loader and
subsequently matched the live code. `cycles` counts compiled paths across
functions, including `replayed` paths from the profile. `cycleRetired`
counts guest instructions that actually ran on those paths. The
`precompiledRetired` counter covers execution of build-time DLL modules.
Both counts are already included in `retired`. The separate `builtinCalls`
counter counts verified service entries. The `cache`, `compilation` and
`execution` fields report module reuse, compiler costs and cumulative
worker times. Leave tracing off for timing runs.

### kwemu and the standalone MoonBit Tier 1

Use the same x64 Windows programs on the two baseline JITs. To reuse a
pair of `--with-tests` builds pass `--kwemu DIR --pulmu DIR`. Without
these paths the runner builds or reuses the Windows development runtimes.

```sh
node dev/bench-tier1.mjs --all --rounds 8 --detail --out build/tier1.json
node dev/bench-tier1.mjs --browser --all --peer --rounds 8 --out build/tier1-chrome.json
node dev/bench-tier1.mjs --async --all --rounds 5 --detail --out build/tier1-async.json
node dev/bench-tier1.mjs --controls --rounds 8
node dev/bench-tier1.mjs --interpreter --peer --detail add-reg add-mem jump-near scene-tree heap
node dev/bench-tier1.mjs --cold --rounds 8 --detail
node dev/bench-tier1.mjs --startup --interpreter --peer --rounds 8 --detail
node dev/bench-tier1.mjs --fanout --rounds 8
node dev/bench-tier1.mjs --handlers --peer --rounds 8 --detail
node dev/bench-tier1.mjs --scene --rounds 8
node dev/bench-tier1.mjs pulmu hot cycle pages leaf heap
```

Each sample starts an empty process with the same PE bytes, external
DLLs and a fresh JIT cache. The runner preloads each engine's process
module, discards one warm-up run, alternates the order and checks the
exit code and x86 instruction charge on every run. The main time starts
at the first CPU slice. The JSON also records setup, the entire launch,
the median absolute deviation and the individual samples. The middle
rate uses slice boundaries between 15% and 85% of the instruction count.
Short samples without enough coverage have no middle rate.

`--peer` creates one suspended guest thread in both engines before
timing. Only the main thread executes. This exercises the synchronized
memory paths without adding scheduling or lock contention.

`--interpreter` keeps both engines on their usual paths before promotion.
The runner raises the two warmup thresholds in memory and rejects JIT
publication or compilation. This preserves decode caches, heat tracking
and verified host services. The separate `--detail` run also checks that
no generated code ran. Pulmu reports host service instructions separately
as `hostRetired`. Repeated loops measure cached interpretation. Use
`--cold` to vary how often each distinct loop runs.

By default the runner uses Node. `--browser` runs the same benchmark
in a dedicated worker in a temporary headless Chrome profile. Transfers
over loopback and messages to the worker are outside the timed interval.
The JSON identifies the host and V8 versions. The default Node and
`--browser` measurements compile modules synchronously. `--detail` uses `wat2wasm` to count
entries into the generated functions in an extra untimed run. The
engines can execute very different numbers of instructions per entry.
Both keep their verified host service paths.

`--async` runs in Chrome with a fresh broker for each launch. The broker
starts before the timed interval. Pulmu starts one compiler alongside
the CPU without waiting for it to load. More workers start on demand.
Execution time includes publication, background translation overlapping
execution and delivery to the running CPU. Each engine uses
its own production scheduling code. A short program can exit before a
compilation finishes. The extra diagnostic run records the Pulmu request
counts under `pulmu.trace.baseline`. Use the Helltaker commands below
to include graphics, multiple active guest threads and shared pages.

Each JSON sample also records `slices`, `p95SliceMs` and `maxSliceMs`.
These are the number of execution slices, the 95th percentile and the
longest wall time between normal CPU checkpoints, including the last
partial slice. Gaps include scheduling, message delivery and installation.
A notification for a pending baseline can end a slice early. The
number of samples and their distribution can therefore change too.
The engine summary takes medians across launches. For programs that
finish in a single slice both values equal the execution time.

The `--controls` cases need Zig. Compare `jump-near` with `jump-far`
to move the same loop across a code page without accessing the stack.
`call-near` moves the leaf in `cycle` onto its caller's page. `cmp-fit`,
`pages` and `cmp-next` place CMP immediately before, across and after
a page boundary. `test-branch` alternates the outcomes of 32-bit and
64-bit zero tests. `add-reg` can summarize an entire register-only
countdown in the interpreter. Use `add-mem` for additions that read
guest memory on every iteration. `f32` and `f32x4` check both the active
and untouched lanes.

`--cold` uses Zig to generate 256 distinct integer loops per program.
Only the trip count changes between programs. This includes loops that
finish entirely in the interpreter, ones that compile shortly before
exiting, and others that amortize the cost of compilation. The module
counts in `--detail` are installations. A module can be requested but
still pending at process exit.

`--startup` walks the same 4096 distinct blocks 1 to 1024 times. Each
block reads and writes a stack slot, updates a checksum and jumps to the
next block. Only the final block loops back. This exercises initial
decoding and repeated visits without the small register-only countdown
shortcut that can complete a `--cold` loop. Pair with `--interpreter`
to isolate the cost of those visits from JIT compilation.

Three more groups use Zig. `--fanout` varies the number of regular
indirect call targets at a fixed call count. `--handlers` calls a table
of Win64 C functions 524,288 times over the same 128 records. It varies
the arithmetic, conditional writes and layout of 16, 256 or 2,048 targets.
The mixed workload concentrates most calls on a small subset. Each PE
checks its checksum against an independent JavaScript calculation.
`--scene` updates the same tree with packed floats using a linear walk,
a recursive walk and a recursive walk with function pointers. All three
check every frame against a binary32 reference.

### Legacy Pulmu optimization benchmarks

```sh
pnpm bench:pulmu
pnpm bench:pulmu --hot
pnpm bench:pulmu --pages --detail
pnpm bench:pulmu --dispatch --detail
pnpm bench:pulmu --vary --detail
pnpm bench:pulmu --guards --trace-dir build/guard-profile
pnpm bench:pulmu --inline --detail
pnpm bench:pulmu --dll teb
pnpm bench:pulmu --dll heap
pnpm bench:pulmu --dll alloc
pnpm bench:pulmu --dll crt
pnpm bench:pulmu --dll pack
pnpm bench:pulmu --dll link
pnpm bench:pulmu --dll branch
pnpm bench:pulmu --dll math --aot-profile build/math-profile.json
pnpm bench:pulmu --dll thunk
pnpm bench:pulmu --godot
pnpm bench:pulmu --godot --exe D:/Godot/Godot.exe --rounds 7
pnpm bench:pulmu --godot --iterations 500000
pnpm bench:pulmu --godot --iterations 2000000 --split
pnpm bench:pulmu --godot --iterations 2000000 --split --compare-cache --trace-dir build/godot-cache
```

The benchmark uses temporary headless Chrome profiles. Set `CHROME` to
override the browser path. The first command measures a register-only
sum in a Win64 PE after loading its assets. The DLL fixtures use the same
process-group boundary. `teb` sets and reads back the per-thread error one
million times. `heap` checks allocation, reallocation, size and free for
100,000 blocks through ntdll. `alloc` exercises the same heap via UCRT
`malloc`, `calloc`, `realloc`, `_msize` and `free`, checking the first
block against the caller's process heap. `crt` calls the narrow and wide
length functions, `strcmp`, `wcscmp` and `memcmp` across a page boundary.
`pack` tests byte and UTF-16 searches in a lazy DLL module. `link` and
`branch` check direct calls in KernelBase and Shlwapi. `math` checks
the binary64 results of `floor` and `modf` and the exact sign masks from
`_dsign` and `_fdsign`. It also checks the sign and payload bits from
`copysign` and `copysignf` using masks loaded from the DLL. `thunk` calls through an import
jump. `--hot` exercises live Tier 2 promotion and `--inline` checks the
warm return path of an indirect call. `--pages` checks two million calls
to a byte-order comparison with a CMP instruction split over two code
pages, including an untaken arm on the second page. `--guards` switches
from split data loads to aligned ones at the same address in the code.
`--dispatch` exercises two callers that share a register jump with
alternating targets. `--vary` switches targets on each visit from one
caller and checks that a full two-call period runs on relaunch.
The optional `--detail` flag prints
the busiest translations in diagnostic runs.
These compare the same DLLs under the two CPU tiers. Both tiers use
the built-in Win64 service path and precompiled CRT modules. The benchmark
explicitly disables the compiler worker for the JIT column. The Pulmu
column uses the current default and can trace calls and returns across
executable and DLL boundaries.

Use `--compare-cache` to measure the value of learned profiles and saved
Wasm together. Both timed conditions enable dynamic compilation. Only
the fresh condition clears IndexedDB before each navigation on its own
loopback origin in the disposable browser profile. The trained condition
keeps learning after warmup. Host HTTP and browser code caches remain
enabled in both. Warmup seeds the fresh origin and checks that the next
diagnostic launch starts without profile hints. The reset happens outside
the measured interval.

For an AMD64 inventory or a Chrome execution breakdown, run

```sh
pnpm report:pulmu
pnpm report:pulmu --dll ucrtbase --json
pnpm report:pulmu --passes --dll shlwapi --rounds 5
pnpm report:pulmu --passes --dll ucrtbase --tier tier2 --json
node dev/windows-chrome.mjs --runtime PATH --out build/chrome-test --trace-pulmu
pnpm report:pulmu --trace build/chrome-test/pulmu.json
pnpm report:pulmu --trace build/chrome-test/pulmu.json --dll chrome.dll --functions --sort misses --limit 20
pnpm bench:pulmu --godot --split --iterations 2000000 --trace-dir build/godot-profile
pnpm report:pulmu --trace build/godot-profile/warm.json --functions --sort retired --limit 10
```

The inventory counts PE entry points, including private functions. It
does not measure Wine API coverage. `aot` includes translated prefixes.
`interior` counts additional profiled entry points inside a function.
`interiorAot` counts those included in the shipped modules. Both are
subsets of the corresponding entry totals.
`retOnly` is the subset with only static RET exits and no calls. A live
guard can still stop such a path. `linked` includes statically combined
calls, and `resumed` also covers the caller's continuation. `pgo` and
`sampled` count layouts selected from observed workloads and ABI tests.
`preferred` counts entries placed in the first file of their group by
the profile. A trace also reports successful pack reads across all
images, including individual gzip members in `-extra.bin` files. Sizes
describe compressed responses and decoded buffers. A server can return
the whole file for a byte range and the worker can share that response.
A read can hit the browser cache and multiple reads can overlap.
The remaining routes are direct service gates, thin x86, entries that
made no progress on the test inputs and unsupported translations.

`--passes` replays the original x86 bytes of standalone packed entries
through the requested compiler (`tier1`, `tier2` or the default `aot`).
The first row uses all optional passes. Each subsequent row disables one.
For every source the tool rotates the run order, discards one warmup per
variant and times three rounds by default. An entry must compile in every
variant to contribute to any row. Linked calls use a separate pipeline
and are omitted. `changed` counts bodies whose bytes differ from the first
row. `live` sums live IR nodes. `wasmBytes` precedes Binaryen and packing.
`compilerMs` is the median per-round sum of instrumented compiler stages.
Stage costs include shared work, with read loop analysis in `loops` and
repeat scans in `emit`. Use `bench:pulmu` to measure actual guest execution.

With `--trace`, `entries` counts distinct RVAs per image. The `aot` and
`traces` columns show disjoint subsets of retired instructions. Worker
times can overlap. The automated Chrome runner also writes a DLL-only
`aot-profile.json` suitable for [offline layout training](../lib/pulmu/README.md#embedded-win64-calls).
The report flags a mismatch between per-thread totals and per-entry
snapshots. JSON output preserves instruction and call counts as strings.

`--functions` combines all threads for each image, RVA and tier. The
`disk` column counts translation instances sourced from persistent storage.
`longest` is the maximum number of instructions completed in one dispatch.
`skipped` counts visits passed straight to kwemu after repeated misses.
`shortBudget` counts misses with less than the entry block's required
instruction budget. Older traces show zero for unavailable counters.
`--limit` affects the displayed rows only. Totals include every match.
Use `--trace-dir` to inspect the two unmeasured Pulmu launches in
`cold.json` and `warm.json`. The separate `timings.json` records each
untraced launch in execution order with the original millisecond values.
Match samples by `round`. The `jit` and `pulmu` runs use the current build,
and `baseJit` and `basePulmu` use the optional baseline. Both JIT modes
retain the DLL optimizations shipped with their respective runtimes.
With `--compare-cache`, `fresh` and `baseFresh` replace the JIT samples.
Godot also reports loading the executable, startup up to the script
request, and script request to exit. With `--split`, loop and shutdown
are subintervals of that last phase.
The interactive `dev:apps`, `dev:blender`, `dev:chrome` and `dev:godot`
launchers accept `--trace-pulmu` for inspecting `window.pulmuStats()`,
`window.pulmuThreads()` and `window.pulmuFunctions()` in the host browser.

To refresh the DLL profile from multiple workloads, record each launch
against the same test runtime. In this example `PATH` is the directory
containing `tests/pulmu-libraries.json`. Use separate output directories.

```sh
pnpm bench:pulmu --runtime PATH --dll alloc --trace-dir build/alloc
pnpm bench:pulmu --runtime PATH --godot --iterations 500000 --trace-dir build/script
pnpm train:pulmu --runtime PATH --base lib/pulmu/standard.json --trace build/alloc/cold.json --trace build/alloc/warm.json --trace build/script/cold.json --trace build/script/warm.json --out build/candidate.json
node lib/build.js --with-tests --aot-profile build/candidate.json build/trained
pnpm train:pulmu --runtime build/trained --verified build/candidate.json --out build/selected.json
```

Use `--trace` once per final snapshot. Chrome and Godot also produce
`pulmu.json` for this purpose. The tool pools votes across all launches
before deciding whether a branch has a majority. It rejects repeated
sessions and DLL image keys absent from the specified build. For older
traces without a session identifier it detects repeated file paths only.
The optional `--base` preserves hints selected in that build for code
absent from the new observations. Its votes are never added to fresh
ones. The final command keeps only layouts, interior entries and pack
preferences selected by the rebuilt runtime. Review `build/selected.json`
and rebuild with it before replacing the standard profile.

Use `--baseline PATH` to include a second Pulmu-capable runtime, for
example a previous directory under `build/windows-dev`. Each round runs
both selected conditions on each build. Separate browser origins isolate the Pulmu
profiles. DLL benchmarks serve the same test page and PE from the
current build on both origins, so the older build can predate the test.

```sh
pnpm bench:pulmu --dll heap --baseline PATH --rounds 8
```

`--godot` measures end-to-end startup of a local Win64 Godot build,
including local executable transfer and a small headless GDScript
calculation. The default Godot path is the same as for `dev:godot`.
The benchmarks run locally.

The Godot report also divides each run at two browser resource timings.
The first interval ends when the EXE response finishes. The second covers
the remaining startup work until Godot requests the script. The third
includes script loading, parsing, execution and shutdown. Increase
`--iterations` from the default 50,000 to vary the amount of work in the
last interval. Each interval has its own median, so the three medians may
sum to a different value than the median total.

Use `--split` to see how much time a longer GDScript loop takes within
the last interval. The script reads two small local files immediately
before and after the loop. The time between the two request starts
includes the first read. The final interval includes the second read
and shutdown. These markers are omitted from the default benchmark.

Each run checks the guest result. Separate diagnostic launches verify
the CPU path, profile write and replay before alternating five timed pairs
with telemetry off. The reported ratio divides the first condition's
median by the second's. The pair count shows how often the second finished
sooner in the same round. See [Pulmu](../lib/pulmu/README.md) for the
compilation model.

## Windows apps

On Windows, run `pnpm dev:apps` from the repository root, then open the
printed loopback link in desktop Chrome. The first run builds the runtime
in `build/windows-dev`. Double-click an icon in Execute or select
a startup action with `--open`.

```powershell
pnpm dev:apps
pnpm dev:apps --open file
pnpm dev:apps --open sumatra --sumatra "D:\Tools\SumatraPDF.exe"
pnpm dev:apps --open bandizip
pnpm dev:apps --open convert
pnpm dev:apps --open render
```

The launcher detects the usual Program Files locations and the latest
installed Blender version. It also checks the SumatraPDF folder under
LocalAppData and `build/windows-apps-input/SumatraPDF.exe` for a portable
copy. Use `--sumatra`, `--bandizip`, `--bandiview` or `--blender` with the
executable path to select another installation. Keep adjacent DLLs and data
folders intact. Only detected apps appear. No app installers are downloaded.

| Startup action | What to try |
| --- | --- |
| `file` | Choose a local file and an installed app or command-line task. The extension suggests a task and you can change it. |
| `sumatra` | Open `pages.pdf`, search for `three` with Ctrl+F and use Page Down or Home. Ctrl+O opens the guest file picker. |
| `bandizip` | Open `sample.zip`, test the archive and extract `자료\한글.txt`. Its contents are `Execute 42`. Use `메모.txt` to create a new archive. |
| `bandiview` | Open `sample.png` in BandiView. The tested 7.25 GUI currently reports initialization error 3. |
| `convert` | Run `bv.exe conv` and preview the JPEG produced from the PNG test card. |
| `blender` | Start Blender with factory settings and offline mode. For the 5.2 GUI with Vulkan or software OpenGL, use [the isolated Blender desktop](#isolated-blender-desktop). |
| `render` | Run Blender in the background, save and reopen `first.blend`, then render a 96×96 PNG with Cycles on the CPU. This can take a few minutes. |

Right-click empty desktop space to run the two command-line tests in
separate tabs or choose **내 파일로 앱 실행…**. The latter is also available at
`#file`. Only the selected file is copied into `C:\Samples\입력` in the
new tab. Its contents stay in the browser. You can test a PDF, rename
an entry in a ZIP with F2, convert an image with BandiView's CLI, or
render a local .blend scene with Blender's CLI. The render test uses
the same single-sample 96×96 CPU settings for the selected scene and
keeps Blender's automatic script execution disabled.

The result panel offers downloads for the converted JPEG or rendered PNG
and the saved .blend file. To retrieve a modified archive or another guest
file, right-click the desktop and choose **가상 디스크 파일 다운로드…**.
The file picker opens at `C:\Samples`. Each tab gets a fresh guest
disk and registry. Reloading discards edits. No guest network transport or
host write access is provided. Keep the link private because it serves
local program files and selected Windows fonts.

Stop with Ctrl+C. The Windows launchers share the test build in
`build/windows-dev`. Starting a launcher after changing Execute sources
builds a new copy, so an open server keeps using its original files. Use
`--rebuild` to force a fresh build after toolchain or local vendor edits,
or `--runtime <directory>` to select a specific `--with-tests` build.
Run `node --test dev/windows-apps.test.mjs` to check app discovery, samples,
the lazy filesystem and the local HTTP routes without installed apps.

## Helltaker on Direct3D 11

Put your local Windows installation in `build/graphics/helltaker` or pass
`--game PATH` with the directory containing `Helltaker.exe`. Use the URL
printed by the command to play on the Execute desktop. The server reads the
game binaries, Unity data, Mono and dialogue JSON files. The guest has no
external network and its saves last only for this page load.

```sh
pnpm dev:helltaker --pulmu-cpu
pnpm dev:helltaker --pulmu-cpu --first-frame --repeat 2
pnpm dev:helltaker --runtime build/pulmu-process --measure 10 --out build/helltaker-run
pnpm dev:helltaker --tier1 --measure 18 --puzzle --out build/kwemu-board
pnpm dev:helltaker --pulmu-cpu --tier1 --measure 18 --puzzle --out build/pulmu-board
pnpm dev:helltaker --tier1-mode worker --measure 5 --puzzle --out build/pulmu-worker
pnpm dev:helltaker --interpreter --measure 5 --out build/kwemu-interpreter
pnpm dev:helltaker --pulmu-cpu --interpreter --measure 5 --out build/pulmu-interpreter
pnpm dev:helltaker --tier0 --measure 5 --puzzle --out build/pulmu-tier0
```

Use `--tier1` to compare the two baseline JITs. It turns off both
background optimization and packaged DLL translations for this launch.
Baseline code sharing between guest threads and verified host service
entries stay enabled. `--no-pulmu` alone still permits packaged DLL code.

`--tier1-mode` selects the Pulmu CPU and implies `--tier1`. Use `sync`
for synchronous compilation, `module` to send emitted Wasm to the browser
broker, and `worker` to move page translation to the compiler pool too.
All three accept the same `--runtime` and leave it unchanged. Use a
separate run with `--trace-pulmu --out DIR` for detailed counters.
Tracing keeps the worker for each Windows thread alive to preserve its
per-thread counters. Ordinary standalone runs can release the host worker
while a secondary x64 thread sleeps in a supported wait. Measure time and
memory in an untraced run, especially for applications with large pools.
`pulmu.json` contains per-thread and total `baseline` statistics. Delivery
time includes queueing and compilation. The time from receipt to linking
can include a long wait for a parked guest to return to the page.

Use `--interpreter` to keep the same setup and postpone all Tier 1
compilation for a diagnostic run. This uses the same pre-promotion mode
as `dev/bench-tier1.mjs`. The launcher rejects unexpected JIT work and
keeps the on-disk runtime intact. Compare the same game milestone with
`--tier1` in a fresh launch.

Use `--tier0` to exercise Pulmu's standalone interpreter. It selects
the MoonBit CPU automatically and runs without promotion, compiled DLLs
or host leaf shortcuts. It also accepts `--live-cpu` or an explicit
Pulmu build via `--runtime`. Use `--interpreter` for comparisons with
kwemu that include the usual host services and warmup counters.

For short CPU development cycles, both Helltaker and Godot accept
`--live-cpu`. This compiles the current MoonBit bridge and serves it with
its JS bindings from memory. The first run needs a Windows build. Later
runs reuse the cached Windows side after edits under `pulmu/`. You can also
select a compatible standalone build with `--runtime`. A change to Windows
code or to the process ABI needs an updated base runtime.

```sh
pnpm dev:helltaker --live-cpu --first-frame
pnpm dev:helltaker --runtime build/pulmu-process --live-cpu --measure 10
pnpm dev:godot --live-cpu --play
```

If the compiler bytes differ, the live session runs DLLs through the
current JIT and skips stale AOT packs. A matching compiler keeps the
packs. The selected build and other running sessions stay unchanged.
Use `--pulmu-cpu` without `--live-cpu` to test a complete release-style
set of freshly verified packs.

For a quick startup check, `--first-frame` stops after the first successful
draw of a WebGPU bitmap. This can be the splash screen. Use `--measure N`
to wait for the stock opening prompt, send Enter and count new bitmaps
for N seconds starting with the first dialogue portrait. The test uses
pixel samples from the opening scene and assumes the original artwork.
With `--puzzle`, it continues through the dialogue until the first board,
including the masked sprites and bottom hints, is visible. It verifies
the player moved left and down and starts the sample at that point.
Both modes use a disposable browser. `--repeat N` reloads on the same
origin in that browser, so a later run can reuse compiled code and profiles.
Each run starts with a fresh virtual disk.

With `--out DIR` the command saves `frames.json` and `window.png`. Interactive
measurements also save `prompt.png` and puzzle runs save `board.png`
before the moves. Multiple runs get numbered subdirectories
and a combined `runs.json`. Times are in milliseconds from page navigation.
Use `--trace-pulmu` with `--out` to record a live profile separately from
untraced timing runs. The profile can lag the final frame.

## Godot on Vulkan

Use a WebGPU browser on Windows and the standard (GDScript)
[Godot 4.5.1 Win64 editor](https://github.com/godotengine/godot/releases/tag/4.5.1-stable).
Extract `Godot_v4.5.1-stable_win64.exe` into `build/godot/`. Copy the
`2d/pong` and `3d/csg` directories from the
[official demos](https://github.com/godotengine/godot-demo-projects/tree/52e30044658448149b04e8f69b475eebbfbd8f6e)
under `build/godot/projects/`. Keep each project's `project.godot` and
resources together. The executable and demos stay outside Git.

```sh
pnpm dev:godot
pnpm dev:godot --play
pnpm dev:godot --project build/godot/projects/3d/csg --method forward_plus
pnpm dev:godot --project build/godot/projects/3d/csg --play
pnpm dev:godot --project build/godot/projects/3d/csg --play --method forward_plus
pnpm dev:godot --exe D:/Godot/Godot.exe --project D:/demo
pnpm dev:godot --manager
```

Open the printed local URL. The default opens Pong in the editor. With
a fresh guest on the test PC, the timer cleared after about 4 minutes
and `pong.tscn` opened a few seconds later. Select **2D** to see the court.
Click **Run Project** (or press F5 with the guest focused) and use W
and S to move the left paddle. Close the game to return to the editor
and check the Vulkan device in **Output**.

For a 3D check, open the CSG editor with `--method forward_plus`. Wait
for the blue shapes and checkerboard floor. The loading timer can disappear
while Godot is still building the first frame. In a fresh guest on the test
PC, the timer cleared at about 4½ minutes and the scene appeared at about
5 minutes. Drag with the middle mouse button in the viewport. Press F5,
then use Right and Left to move from **Union** to **Subtraction** and back.
After closing the game, look for `Forward+` and `kwvk (WebGPU)` in **Output**.

`--play` imports the project with Godot's headless importer, then launches
the game from the same virtual disk. With CSG and Forward+, the import
took about 3 minutes 45 seconds and the game took another 70 seconds to
start updating continuously. The first frame can stay still for several
seconds. Use **Next** or the arrow keys to switch between shapes, drag to
orbit the camera and use the wheel to zoom. `--manager` starts the project
manager with an empty project list.

To time a game in a disposable headless Chrome profile, add
`--measure SECONDS` to `--play`. Use a separate run for Pulmu diagnostics.

```sh
pnpm dev:godot --play --measure 30 --out build/godot-frames
pnpm dev:godot --play --measure 30 --trace-pulmu --out build/godot-trace
pnpm report:pulmu --trace build/godot-trace/pulmu.json --functions --limit 10
pnpm report:pulmu --trace build/godot-trace/pulmu-end.json --since build/godot-trace/pulmu-start.json --functions --limit 10
```

The first two timestamps start at navigation. They mark the end of
the headless import and the first copy of a WebGPU bitmap to a 2D
surface. The sample starts five seconds after that first copy. A bitmap
counts once, even if the desktop draws it again. This measures frame
delivery within Execute. Monitor presentation and input latency are
outside its scope. The median and 95th percentile use intervals between
deliveries within the sample. The game runs without synthetic input.

`--out` saves the samples in `frames.json` and a subsequent `window.png`.
With `--trace-pulmu` it also saves `pulmu.json` and a matching
`aot-profile.json` for training bundled DLLs. The runner tries the
guest window's close button after sampling to flush the counters. If the
game stays open, `closed` is false and work since the latest reports
may be missing. Use `--no-pulmu` for a separate launch without
dynamic compilation. The measurement uses its own temporary loopback
port and leaves the interactive launcher unchanged.

The trace also saves `pulmu-start.json` and `pulmu-end.json` around the
frame sample, before shutdown. Use `--since` with these files to find
which functions ran while playing. Each snapshot pairs function counts
with the most recent detailed CPU report for each worker. Reports are
asynchronous, so the interval is approximate. The command prints the
actual time between snapshots. It counts active translations, including
those replaced during play, and omits cumulative maxima and package
totals. The two snapshots must come from the same session. For other
launchers with tracing enabled, save `window.pulmuSnapshot()` as JSON at
both endpoints. Measure frame delivery separately with tracing off.

The launcher requests Vulkan with the Mobile renderer. The Forward+
example exercises clustered lighting, shadows and subgroup operations
and needs a WebGPU adapter with the `subgroups` feature.
To select the same backend for the game launched from the editor,
the launcher supplies a guest-only
`C:\Project\override.cfg` unless the project already has one.
The launcher excludes symbolic links, version control directories and the
host's `.godot` cache. Keep the URL private since it serves the executable
and files in the selected project. Guest processes can communicate over
session-local TCP. There is no external network provider or host write
access. Reloading the tab loses all edits and imported data.
Stop the server with Ctrl+C.

## Isolated Blender desktop

Use the Windows x64 installation in `%ProgramFiles%\Blender Foundation\Blender 5.2`.
For Vulkan, open the printed URL in a WebGPU browser. This runs the
installed Blender with `--gpu-backend vulkan` on Execute's Win64 driver.
With Blender 5.2.1 LTS in a fresh guest on the test PC, the window appeared
within 10 seconds and Quick Setup took just over 3 minutes. Dismiss Quick
Setup and the splash screen. Drag with the middle mouse button to orbit
the default cube, then try the editing controls below. No extra driver
DLLs are needed.

```sh
pnpm dev:blender --vulkan
```

For the default software OpenGL path, use a local copy of `pal1000/mesa-dist-win`'s
`mesa3d-26.3.2-release-mingw.7z`. Put just `x64/opengl32.dll` and
`x64/libgallium_wgl.dll` in `build/mesa3d-26.3.2/x64/` under the repository,
or point `--mesa` at their directory. Leave the installed Blender and
Windows directories untouched. The launcher verifies both files by SHA-256
and serves the verified bytes only to the local test page. The project
does not fetch or distribute the drivers.

```sh
pnpm dev:blender
pnpm dev:blender --mesa D:/mesa/x64 --rebuild
```

Open the printed loopback URL in a desktop browser. Keep the link private
because it serves local program files. The guest starts automatically.
Software OpenGL took about seven minutes to display the first scene on
the test PC. The startup timer continues while the window is blank.
Click outside Quick Setup, move the pointer over the viewport and press
G, X, 2, Enter to move the cube. Try Ctrl+Z, Tab to enter Edit Mode, S,
Z, 2, Enter and Tab to stretch its mesh. Wait for the redraw between
operations. Ctrl+S and Ctrl+O save and reopen a scene on the guest disk.

This desktop has no external network access, host file picker or file downloads.
Blender starts in offline mode with automatic script execution disabled.
**Closing or reloading the tab discards saved files.** Use the separate
Windows apps desktop for CPU rendering of a local scene or downloading
the CLI test output. Stop the server with Ctrl+C.

## Windows Chrome

The launcher in `dev/windows-chrome.mjs` runs an installed Windows x64
`chrome.exe` inside Execute. A separate native browser hosts the Wasm
runtime. The launcher reads the version from the guest executable and
matches it to the adjacent versioned directory. Keep the installation
intact, including `Locales`, the V8 snapshot, resource packs and DLLs.
Chrome binaries and Windows fonts stay local.

### Open a local link

On Windows, install the build tools and dependencies described at the top
of this page. From the repository root, run one of these commands and open
the printed `http://127.0.0.1:…` link in desktop Chrome on the same machine.

```powershell
pnpm dev:chrome
pnpm dev:chrome --url https://ko.wikipedia.org/
pnpm dev:chrome --url https://execute.rieul.app/ --folder "$HOME\Desktop\pika"
pnpm dev:chrome --offline
pnpm dev:chrome --webgl
pnpm dev:chrome --webcodecs
pnpm dev:chrome --shader
pnpm dev:chrome --disable-gpu
pnpm dev:chrome --youtube-search
pnpm dev:chrome --shadertoy --allow-host challenges.cloudflare.com
```

The first command launches Windows Chrome on the Execute desktop and opens
DuckDuckGo. Click the guest address bar to navigate. The outer browser handles
its own shortcuts. Drag a corner to resize Chrome or maximize it to follow the
desktop size. Reopen Chrome with its desktop shortcut. Each outer tab gets a
separate virtual profile, even while your usual Windows Chrome is running.
Reloading the outer tab clears the guest profile and downloads. Use test data
and keep the local link private.

Each `--folder DIR` copies a directory tree into `C:\Users\User\Desktop`
when the server starts. To try the nested Execute example above, use these
steps in the guest Chrome window.

1. Choose **Japanese** in the inner page's locale menu. The page reloads
   with a Japanese Windows locale for programs. Its toolbar stays in English.
2. Click **Open folder**. In the virtual file dialog choose **Desktop**
   (**바탕 화면**), select **pika** and click **Select Folder** (**폴더 선택**).
3. Allow the site to access the guest copy. Double-click the executable on
   the inner desktop or select it and press Enter. Initial loading can take
   a while in the nested runtime.

The local server never writes guest changes back to your PC. To refresh
the copy after editing local files, restart the server. Only share test
data you trust every guest process to read. Links, invalid Windows names
and duplicate destination paths are rejected.

The default, `--duckduckgo` and `--url` modes allow web browsing. The local
server resolves public DNS names to IPv4, pins each answer for the session
and connects on TCP ports 80 and 443. Chrome handles HTTP and TLS in the guest.
Local, private and special-use addresses, IPv6 and UDP are unavailable.
Use `--offline` for the local test page. Type a name, click **Say hello**,
then **Next page**. Local file fixtures stay offline. Explicit `--site`,
YouTube and Shadertoy tests use [pinned HTTPS hosts](#optional-https).

The command serves the browser test on loopback without launching another
native browser. It uses Korean and fonts from `%WINDIR%\Fonts` by default.
When installed, the MS Gothic collection supplies Japanese characters,
including half-width katakana. Pass `--lang en-US` for English.
The first run builds the same test runtime as
`pnpm dev:apps`. Restart after editing Execute to pick up the changes, or use
`pnpm dev:chrome --rebuild` to force a build. Stop the server with Ctrl+C.
Each start prints a new link.

### Open a separate app window

For the automation harness in a disposable native browser window, build
the test runtime once and start the interactive driver. This path manages
the guest windows directly to observe process events and canvas coordinates.

```powershell
node lib/build.js --with-tests build/windows-chrome-runtime
node dev/windows-chrome.mjs --interactive --lang ko --fonts-dir "$env:WINDIR\Fonts"
```

The default layout is `%ProgramFiles%\Google\Chrome\Application\chrome.exe`.
Use `--chrome PATH` to select a different guest executable. Set `CHROME` to
choose the native host browser. `--runtime DIR` selects the directory
containing `assets` and `tests/windows-chrome.html`. The launcher looks in
`build/windows-chrome-runtime` and then `build/windows-tests`.
The default guest language is English. Korean UI requires `Locales\ko.pak`
and a fonts directory containing `malgun.ttf`.

The home page is `http://execute.test:8080/`. Two in-memory endpoints
serve the page, JSON, SVG and a UTF-8 text attachment through the Windows
browser's network stack. Enter a name, try the link and use the browser's
Back button. **Download text** saves `execute.txt` to the guest folder
`C:\Users\User\Downloads`. **Check file** opens a picker for that folder
and posts the selected text file back to the in-memory server for comparison.
The files stay in the session's virtual drive.
Shift-click **Next page** to open a separate guest window. The bottom
window list appears when there are multiple browser windows or a window is
minimized. Select a title to switch windows or restore a minimized one.
Ctrl+S saves the current page. Ctrl+P opens print preview, where **Save as PDF**
creates a file in that same directory. Ctrl+O opens saved files. The picker
stays within the virtual Downloads folder, even if an application suggests
another folder. It has no access to the host's files or printers.
Use the guest tab strip for shortcuts reserved by the host. Other starting points
include `--interactive --url chrome://version`, `--interactive --html .\page.html`
for one self-contained HTML file, or `--interactive --pdf .\sample.pdf`
to open a document with the guest's built-in viewer. These file options
copy only the selected input into `C:\Test` as `page.html` or `document.pdf`.
Windows Chrome can drop internal URLs supplied on its command line.
For an explicit `--url chrome://...`, the launcher waits for the local
page, enters the address in the guest omnibox and presses Enter. In an
interactive session, let this step finish before taking over the keyboard.

Closing the guest window offers **Reopen Chrome** with the same in-memory
drive, registry and data protection key. Closing the outer window discards
the session. The guest has a fresh profile under `C:\Test\Profile` and a
guest-only clipboard. Use test data. The compatibility layer implements a
subset of Windows security, graphics and system services. It does not
provide the isolation guarantees of native Windows. Chrome uses Windows
ANGLE with D3D11 by default. Execute translates its shaders to WGSL and
submits them to the outer browser's WebGPU device. DirectComposition
presents the GPU process's DXGI swap chain in a child of the browser
window. The host needs WebGPU for this mode. Use `--disable-gpu` for
software composition without WebGL.

### Optional HTTPS

The automated and `--interactive` drivers start offline. To visit a public
HTTPS site with a fixed set of hosts, pass `--site`. Add each extra resource host
explicitly. For example, this opens the Korean Wikipedia article on Hangul.

```powershell
node dev/windows-chrome.mjs --interactive --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --site "https://ko.wikipedia.org/wiki/%ED%95%9C%EA%B8%80" `
  --allow-host thumb.wikimedia.org --allow-host upload.wikimedia.org
```

The launcher resolves each name once and permits TCP to that IPv4 address
on port 443 for the session. It excludes local and special-use addresses.
The restriction covers destination IP addresses and ports. It cannot
restrict URL paths or distinguish sites sharing the
same IP. TLS runs inside the guest. The host passes encrypted bytes through
a loopback server scoped to the launcher. Other hosts, UDP, redirects to
unlisted hosts and additional resources may fail. Use trusted test sites
and avoid sensitive logins. The launcher does not change the default
network policy of other Execute applications.

The loopback server polls up to two batches of 16 sockets at once. Larger
sets rotate between polls. Each response carries up to 64 KiB, leaving
room in the host browser's HTTP connection pool for writes. Small writes
go directly to TCP. The guest performs TLS and validates certificates.
Read polls keep quiet connections alive while buffered media plays.
Per-host counters record refused connections, abandoned sockets and TCP errors. The YouTube playback checks
save a copy of the media host counters at each checkpoint and include
current values in the minute-by-minute progress messages.

For URLs under `https://www.youtube.com/`, `--youtube-media` lets the
guest resolve video edge names of the form
`rrN---sn-….googlevideo.com` or `rrN---sn-….c.youtube.com`. Each name is
checked for a public address and pinned for the session. Concurrent
lookups share a request. Chrome can retry a failed lookup and each
retry goes through the same checks. Other Google services stay disabled.

These optional checks open public pages with fresh, signed-out profiles.
Use a separate output folder for each run.

```powershell
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --duckduckgo --out build/duckduckgo
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --duckduckgo-wiki --out build/duckduckgo-wiki
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --youtube --out build/youtube
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --youtube-search --out build/youtube-search
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --youtube-long --out build/youtube-long
```

`--duckduckgo` opens the home page, enters `한글 위키백과` (or `Wikipedia`
in English), checks the results title and connection, then waits for at
least two visible link headings before scrolling. It verifies that both
the scrollbar and the list move. It also allows the links, external-content
and icons hosts under duckduckgo.com.

`--duckduckgo-wiki` always searches for `한글 위키백과`. It finds
`ko.wikipedia.org` in the results with Chrome's Find box, opens the
link below the match and checks the article title, connection, header
and body. It scrolls only after the result list has been replaced.
It then uses Back and checks that the search results scroll
again. This option also allows ko.wikipedia.org, upload.wikimedia.org
and thumb.wikimedia.org for the article and its images.

`--youtube-search` starts on the YouTube home page. It waits for the
logo, search button and input focus before entering `jawed zoo`. On
the results page it uses Chrome's Find box to locate *Me at the zoo*
in the first title row. It opens the highlighted result in a new tab
with Ctrl+Shift+click. The screenshots and `search` fields record each
step. The player must then pass the same checks as `--youtube`.
Interactive mode opens the home page for manual use.

Opening a search result can start playback immediately. The launcher
observes the muted guest audio from just before the click and records
`playbackStart` as `result` if the clip starts on its own. When a click
is needed, the test moves the pointer onto the guest play button and
waits for it to highlight. If already highlighted, it first moves away
and checks that the button changes back. The player can respond before
the sidebar finishes loading. The test starts checking as soon as a
poster and media traffic are visible, or the full page has appeared.
`01-player-ready` records the time from sending the pointer event
through capture of the highlight in `settledAfterMs`.

`playClickMs` records the initial play click. `pcm.firstSoundMs` and
`pcm.lastSoundMs` record when the host received the first and most recent
non-silent stereo buffers at each checkpoint. All three times are in
milliseconds since the test started. They exclude speaker latency.

After clicking, the launcher records `playbackStart` as `button`.
In both cases the test looks for changes in the picture along
with non-silent samples sent to the host's muted Web Audio mixer at 48 kHz.
If no sound has arrived after a minute, the test checks
for a stationary poster, a highlighted play button and a silent sample
count that has stopped changing for at least ten seconds. In this case
it clicks once more, saves `01-retry.png` and records `playRetryMs`
and `silentFrames` on the `01-player-ready` checkpoint.

`--youtube` and `--youtube-search` play *Me at the zoo* and require at least
18 seconds of non-silent output plus a red seek bar filled to its final
position in the guest window. The elapsed time and duration on the
player must also match. A full bar can still read 0:18 / 0:19. In that
case the launcher saves `02-bar.png` and waits for matching digits.
The pointer moves to keep the bar visible.
A change to another video during playback or 20 seconds of non-silent
output fails the check. The test locates the play triangle as the sidebar
settles and recognizes three seek bar lengths in the default layout.
Inspect the last screenshot if the site changes its controls.
The check observes pixels and audio without access to the
guest player's end event. It needs a distinct picture in
each of three intervals starting at 2, 7 and 12 seconds of non-silent
audio and ending before 7, 12 and 18 seconds respectively. The
`motion.audioSeconds` field records the measured sample count in seconds.
It can differ from the time on the guest player. `--youtube-long` plays *Big Buck
Bunny* and requires at least 90 seconds of non-silent output. The latter
can fail even if the short clip finishes. All three use `--youtube-media` and
allow i.ytimg.com, yt3.ggpht.com, www.gstatic.com, fonts.gstatic.com
and fonts.googleapis.com. A missed picture interval fails the check.
The launcher saves an `02-missed-*.png` screenshot and continues observing
the later intervals to distinguish delayed playback from a frozen player.
The `missedPictures` array in `failure.json` records the gaps.
The launcher also checks for YouTube's error icon next to a message.
When that panel persists for three seconds without fresh audio, it stops
the check and saves `last.playerError` and the screenshot in the output.

These checks depend on live content and the current desktop page layout.
They default to a 900-second timeout. For manual testing, replace `--out`
and its argument with `--interactive` and operate the guest window yourself.
When a step is pending for a minute, the automated site checks record
the transfer and display counters and save a `*-waiting.png` screenshot.
They update that image once per minute until the step finishes. On failure,
`failure.json` contains the last observations and completed checkpoints.

```powershell
node dev/windows-chrome.mjs --interactive --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --shadertoy --allow-host challenges.cloudflare.com
```

`--shadertoy` selects the Shadertoy homepage. Add `--site` with a public
work URL on `www.shadertoy.com` to open that work directly. The only extra
hostname available in this mode is the site's verification service.
Use this mode only for content you trust. The launcher leaves any site verification
to the user. Reaching a verification page does not establish that a shader
can be viewed.

### Automated test

```powershell
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --bookmark --upload --restart --out build/chrome-check --timeout 360
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --html dev/chrome-web-tests.html --expect-title "Execute checks passed" --scroll --out build/chrome-web
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --audio --out build/chrome-audio
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --midi --out build/chrome-midi
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --html dev/chrome-video-tests.html --expect-title "Video checks passed" --out build/chrome-video
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --webgl --out build/chrome-webgl
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --webcodecs --out build/chrome-webcodecs
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --shader --out build/chrome-shader
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" `
  --offline-app --out build/chrome-offline
node --test dev/chrome-tcp.test.mjs dev/chrome-search.test.mjs dev/chrome-playback.test.mjs dev/chrome-stream.test.mjs
```

The automated test sends keyboard, composition, mouse and wheel events
to the outer browser over a private debugging pipe.
It checks the guest window title, rendered pixels, popup windows, HTTP
requests and process exits. The test covers Unicode composition in Korean
mode, clipboard paste, local storage, reload, context menu, navigation,
scrolling, maximize and restore, tab creation, `chrome://version`,
middle-click and a clean exit. `--windows` opens a link in a second window
with Shift+click, scrolls it and switches back and forth using the window
buttons. It closes the second window, reloads the first without clicking
inside it, minimizes it and restores it. `--bookmark` saves the page with Ctrl+D, dismisses
the popup with Enter and immediately searches for text with Ctrl+F. It checks
the rendered match highlight and the URL in the guest's Bookmarks file.
`--download` checks the download completion
popup and compares the file in the guest Downloads directory byte for byte
with the HTTP response. `--upload` includes that check, selects the downloaded
file through Chrome's file input, reads it as an ArrayBuffer and posts the
File. The server compares the entire request body with the original bytes.
`--print` exercises print preview, the PDF save dialog and reopening through
Ctrl+O. It checks the PDF header and cross-reference offset, then looks for
the original illustration in the PDF viewer. `--save-page` uses Ctrl+S and
checks the saved HTML for the original heading and title. It then selects
the single-file MHTML format, checks the archive, reopens it and confirms
that the illustration renders without another image request. Both run before
the keyboard tests, so the expected file names use the original page title.
For example, run `node dev/windows-chrome.mjs --print --save-page --out build/chrome-print`.
`--restart` additionally starts a second browser process group and checks
that the saved name and any test bookmark or download survive.
`--idle 210` leaves the first page open for
three and a half minutes to exercise background activity before the first
keystroke. `--devtools` opens the guest console, types an expression that
sets the page title, checks the title and closes the console. Both options
increase the default timeout. An explicit `--timeout` covers the entire run.
See the PNGs and `result.json` under
`--out` (default `build/windows-chrome`). A failure produces a nonzero
exit code and a screenshot when available. Each checkpoint reports how many
processes started, how many are still active, and how often Wine assigned a
previously used process ID within a session (reusedPids). IDs can repeat in a
long run with multiple tabs, printing and file dialogs. A new process gets
its own handle ownership even when this happens.

The second command opens a single local file in Windows Chrome. Its ten
checks cover Canvas 2D, a Web Worker, OffscreenCanvas, IndexedDB, WebAssembly,
Korean number formatting, EUC-KR decoding, Hangul grapheme segmentation,
gzip compression and PNG encoding and decoding. The scroll check captures
the last few tests and the final count.

`--audio` opens a local page and clicks its play button. Windows Chrome
generates a one-second 440 Hz tone with Web Audio. The test measures
stereo PCM at the host Web Audio mixer, including sample rate, peak,
cycle count and agreement between channels. Automated playback is muted.
Use `--interactive --audio` to play the tone yourself. The WebM test passes
a canvas stream through the guest's VP8 encoder and HTML video decoder.
It checks the colors and timestamps of decoded frames in sequence.
Both tests use synthetic input without reading a camera or microphone.

To measure continuous playback independently of a public video service,
run the optional offline streaming tests with FFmpeg on the host PATH.
Both use lavfi test sources. The MP4 test needs libx264 and the AAC
encoder. The WebM test needs libvpx-vp9 and libopus.

```powershell
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --stream --out build/chrome-stream
node dev/windows-chrome.mjs --lang ko --fonts-dir "$env:WINDIR\Fonts" --webm-stream --out build/chrome-webm
```

Add `--stream-http` to either command to request video as it plays. For
example, `--webm-stream --stream-http` streams two independent tracks.
The guest opens `http://execute.test:8080/player` on a private in-memory
peer. It fetches explicit byte ranges for each append and verifies the
206 responses. The next fetch waits while that track has more than
eight seconds buffered. The peer has no connection to the Internet.
Every track must request new data after the 60-second checkpoint.
The `ranges` field in the final page checkpoint lists bytes, total
requests and requests through the first minute for each track.

FFmpeg generates a 96-second, 640 × 360, 24 fps color pattern and a low
440 Hz tone in memory. With `--stream`, Windows Chrome appends fragmented
MP4 to a Media Source buffer in 256 KiB chunks. With `--webm-stream`, it
appends VP9 video and Opus audio to two independent buffers in 256 KiB
and 48 KiB chunks respectively. At 10, 60 and 90 seconds the launcher
reads the frame number from the black and white cells in the rendered
guest video. It checks that the picture is within two seconds of the
440 Hz tone delivered to the host mixer. Each `stream` record in
`result.json` contains both times. These are spot checks of the guest
output. They do not measure speaker latency. Both tests also require
the end event, at least 480 displayed frames and at least 90 seconds
of non-silent stereo samples. Inspect the final page title for total
and dropped frames, waits and chunk count. The interactive test plays
the tone audibly for the duration of the clip.

The automated streaming checks also observe the focused guest window on
the host. Each entry in `frames.json` is a source frame number, elapsed
milliseconds since observation began and cumulative tone cycles submitted
to Web Audio. For GPU composition the observer reads only the clock area,
including visible child windows in paint order. A full repaint must still
be current at the next host animation callback. Repeated numbers and
overwritten updates produce no new sample. `presentation` on the `01-page` checkpoint reports distinct
frames, average frame rate from first to last observation, gaps of at
least half a second, and the difference between tone and picture time.
Positive values mean the tone was ahead. These numbers describe the
guest canvas and audio buffers. The monitor and speaker may add latency.
Chrome's own dropped-frame count in the title covers an earlier stage
of the pipeline.

`--webgl` opens the bundled graphics test with the same D3D11 path used by
the desktop. The fixture reads pixels from a WebGL 1 triangle and a WebGL 2
cube whose hidden faces are drawn last to test depth. The launcher also
counts samples of the triangle and each visible face in the final guest
window. The counts are recorded in `webglPixels` in `result.json`.
Use `--interactive --webgl` to keep the result on screen. This configuration
is restricted to the bundled test. It rejects custom pages and HTTPS hosts.
For comparison, add `--swiftshader` to `--webgl`, `--shader` or `--shadertoy`
to run Chrome's CPU shader compiler and software compositor. Keep this
option limited to trusted test content.

`--webcodecs` runs an offline round trip inside Windows Chrome. For each
available H.264, VP9, HEVC Main and AV1 Main pair, the guest encodes 12 moving NV12 frames,
decodes the key and delta packets, checks timestamps and YUV samples,
and reads the rendered colors back from a canvas. The 30 fps label
describes the timestamps of the test input. This is a correctness test.
Use `pnpm dev:chrome --webcodecs` to open it on the Execute desktop.

The automated command also checks the color bars in the final guest window
and listens to host Chrome's Media diagnostics for the worker using the
platform codecs. See `accelerators` and `checkpoints[].webcodecsPixels` in
`result.json`. A missing hardware pair is shown as unavailable. The test
requires at least one working pair and fails if an advertised pair fails
or the host cannot confirm platform acceleration. The host needs WebGPU
and hardware WebCodecs support. Frame transfers still involve copies.

The offline `--shader` test runs two original WebGL 2 works. *Evening
orbit* uses analytic ray intersections. *Aurora tide* renders a sky into
a texture and samples it through `iChannel0` to draw the sky and its
reflection. Both use `iTime` and `iResolution` in `mainImage` and check
readbacks inside Windows Chrome. The launcher compares pixels inside
the displayed scene, excluding the frame counter. It switches works,
pauses for at least 1.5 seconds, resumes and returns to the first scene.
See `motion` and `stillMs` in `result.json` for the measurements.
Use `--interactive --shader` to try the buttons or use the left and
right arrow keys and the space bar. This test makes no request to
Shadertoy.

`--offline-app` installs a small memo application with a service worker
at a guest-only loopback address. Chrome caches the application shell and
saves text in IndexedDB. The test closes all guest processes and reopens
the same in-memory profile after removing the HTTP peer. It checks the
restored text and rejects any response from the old peer. In interactive
mode, save a memo and close the inner window, then choose **Reopen Chrome**.

The automated `--midi` test opens only the bundled MIDI test page, clicks
Allow in the guest, and compares all six Note On and Note Off messages at
the muted software synthesizer. To hear the notes, run the interactive
command below. Click the button and allow MIDI in the temporary Windows browser
to play three notes. The page looks specifically for `Execute Web Audio MIDI`.
The guest sees a software synthesizer and no MIDI input devices. Closing the
host window discards the guest permission along with the profile.

```powershell
node dev/windows-chrome.mjs --interactive --lang ko --fonts-dir "$env:WINDIR\Fonts" --midi
```

Use `--expect-title` with `--html`, `--pdf`, `--url` or `--site` to wait for a page
title prefix and visible content, take a screenshot and close the guest.
For a network check, replace `--interactive` in the HTTPS example with
`--expect-title "한글" --scroll`.
The scroll check requires a visible vertical scroll bar and verifies that
the thumb and page contents move. External pages can change independently
of the runtime. Use the offline test for reproducible regression checks.

## Auditing guest DLLs

After building the runtime, run `node dev/audit-wine-imports.mjs --all-exports`
to list the Wine spec entries for the bundled and embedded DLLs. The output is
tab-separated. AMD64 Advapi32 exports resolve in every launch. Registry access
still depends on the launch's registry provider.

For per-DLL counts, use `--by-dll` with the same source revision and
runtime assets. With no input images, the denominator is the callable
Wine spec entries for each module in the selected runtime catalog.
Each named entry is counted once even if it also has an ordinal. Data and
Wine stubs are excluded. Forwarders and partial implementations count as
provided. This measures the exported API surface. Test the behavior needed
by each application separately.

```powershell
node dev/audit-wine-imports.mjs --by-dll --assets build/windows-chrome-runtime/assets
node dev/audit-wine-imports.mjs --by-dll --i386 --assets build/windows-chrome-runtime/assets
node dev/audit-wine-imports.mjs --by-dll --all-wine --assets build/windows-chrome-runtime/assets
```

Use `--all-wine` to include modules with no Execute implementation. It
uses the user-mode modules under `vendor/wine/dlls` with a matching spec
and a Makefile declaring a DLL, DRV, ACM, CPL, OCX, AX or DS module. It
lists the two versions of Common Controls separately. Rows with no
callable entries show zero for both counts and no percentage. Add
`--i386` for the 32-bit inventory. To inspect individual symbols, use
`--all-wine --all-exports` without `--by-dll`.

With input images, `--by-dll` counts distinct imported symbols per resolved
host DLL across all the images, including delay imports. It skips symbols
supplied by explicit external providers. The ungrouped report lists the
individual symbols and their import modes.

To inspect an application, pass its EXE and any dependency images as positional
arguments. Add `--provider path/to/example.dll` for each external DLL available
to the guest. A provider also needs to be a positional argument to audit its
own imports. Use `--assets DIR` to select a different runtime asset build.

Add `--d3d11` when auditing an AMD64 desktop session with a WebGPU adapter.
This selects the graphics providers used by that session, including Direct2D,
the full DirectWrite build and the deferred D3D12 library. Leave it off for
the default inventory without adapter selection.

Add `--i386` for a 32-bit program. This checks the PE32 images named
`i386-*.dll` in the requested asset directory. The report marks legacy UD2
exports as `stop`. Missing functions still count as `missing` when Execute
can defer an unused Windows import to its first call. Application DLLs,
unknown names, and explicit LoadLibrary calls are resolved at load time.
Supply the application's own
32-bit libraries explicitly. For example, from the repository root with
`$game` set to a local TrackMania Nations Forever directory, run

```powershell
node dev/audit-wine-imports.mjs --i386 `
  --provider "$game/d3dx9_30.dll" --provider "$game/binkw32.dll" `
  "$game/TmForever.exe" "$game/TmForeverLauncher.exe"
```

The report distinguishes eager and delay imports and checks the selected
host's export table. AMD64 uses API-set names and the i386 loader uses
literal DLL names. A `provider` match shows an export in a supplied file.
It does not check relocation, DLL initialization, or the ability to
load that library's dependencies. The Wine columns identify the
spec line, any explicit target, and whether Wine declares a stub, imports or
forwards the entry, or has an implementation to review. An exported name
can still lead to an unsupported operation. Check the implementation's lower
level dependencies and exercise the relevant code path in the guest before
counting a function as working.

For forwarding candidates, `forward_candidates` lists the explicit Wine
forward target or matching exports among the DLL's declared Wine import
libraries. `exported_targets` narrows that list to targets visible in the
selected runtime. Review competing providers, ordinal assignments and
downstream forwarders before wiring a candidate into a guest DLL.
For numbered Wine exports, `ordinal_conflict` shows guest export names
occupying that slot when they differ from the Wine spec. Ordinal imports
with a known mismatch in an Execute DLL count as missing. Unnamed PE
exports still require a behavioral check to establish their identity.

The System32 Notepad in Windows build 26100.9949 requests Common Controls
6.0.0.0 in its executable manifest. Audit its ordinal imports with the v6
Wine spec after building the default runtime:

```powershell
node dev/audit-wine-imports.mjs --registry --comctl32-v6 "$env:windir\System32\notepad.exe"
```

Here `comctl32!#345` is `TaskDialogIndirect` and `comctl32!#381` is
`LoadIconWithScaleDown`. To test the window itself, use the Windows host
test page described above with the same executable path. It reports the
first unresolved import encountered by the browser loader.

Compare the two direct-import audits with
`node dev/prioritize-notepad-imports.mjs SYSTEM32.tsv PACKAGED.tsv`.
The output groups missing imports by implementation candidate, with shared
work first. For example, imports from Kernel32 and KernelBase may lead to
the same Wine function. The tool follows a Wine forwarding candidate only
when the audit lists a single target. Review its dependencies before counting
the implementation as connected.

The [Notepad Wine review](notepad-wine-review.tsv) tracks the 138 direct
imports marked `source-review` and missing for x64 Notepad 11.2609.11.0 at
Execute commit `64515c0`. Each row identifies the import DLL, the host DLL
selected by its API set, and the export in Wine 11.23 (`6a4bd25b`).
Read `wine_spec` relative to `vendor/wine/dlls`. A `connected` row describes
the guest implementation and its scope. A `partial` row exposes an entry
point with a known unsupported mode. A `blocked` row names the dependency
or upstream behavior that prevents connecting it. Re-run the import audit
against current assets to check whether the recorded export coverage has changed.

## CPU benchmarks

The [standalone x64 JIT comparison](x64-jit/README.md) runs matched x86-64
loops through Execute’s kwemu and a pinned v64 compiler under Node.

## Local graphics compatibility runs

Build the test pages with `node lib/build.js --with-tests build/windows-tests`.
Point `CHROME` at Chrome or Chromium and use your own local inputs. The runner
serves a fixed list of files over loopback, starts a fresh headless profile
and runs the executable inside Execute. It keeps guest writes in memory.
It does not install a game, invoke its launcher on the host, or mount your
registry. No third-party binaries are checked in.

```powershell
node dev/graphics-targets.mjs --tm "C:\Games\TmForever.exe" --out build/screens
node dev/graphics-targets.mjs --tm "$game\TmForever.exe" --tm-solo --fonts-dir "$env:SystemRoot\Fonts" --out build/solo
node dev/graphics-targets.mjs --chess "C:\Games\Chess\chess.exe" --system-dir "$env:SystemRoot\System32" --fonts-dir "$env:SystemRoot\Fonts" --out build/screens
node dev/graphics-targets.mjs --aio "C:\Tests\AIO-Graphics-Test-64bit.exe" --api dx9 --out build/screens
node dev/graphics-targets.mjs --aio "C:\Tests\AIO-Graphics-Test-64bit.exe" --api dx11 --compiler-dir "$env:SystemRoot\System32" --out build/screens
node dev/graphics-targets.mjs --aio "C:\Tests\AIO-Graphics-Test-64bit.exe" --api gui --compiler-dir "$env:SystemRoot\System32" --out build/screens
```

Use `--system-dir` to test the DLL names that an embedding application can
resolve on a Windows machine. Point it at System32 for AMD64 or SysWOW64 for
i386. The runner indexes regular DLL files in that directory, uses the API
set from apisetschema.dll when present and reads individual images on demand.
The report records the index size in `systemFiles`, the images read in
`systemReads` and the use of the Windows API set in `systemApiSet`. This
can reveal missing imports that stay dormant in a minimal guest. Omitting
the option keeps the minimal file set.

With `--fonts-dir` the guest also sees the installed regular and bold Segoe UI
files under `C:\Windows\Fonts`. The report includes the files actually read.
The runner leaves both fonts on the local machine and copies neither into the
build. Without this option, the same command exercises the Wine fallback.

The TrackMania Nations Forever probe requires the adjacent files listed in
[graphics-inputs.js](../lib/tests/graphics-inputs.js). It clicks Cancel at
the English network check and checks for exit code zero.

The PE32 runtime provides OpenAL playback through the same Web Audio output
as DirectSound and WinMM. It sends each uploaded PCM buffer to the browser
once and schedules voices on the audio clock. The probe does not require
the application's OpenAL router or software mixer. It does not open a
microphone or provide EFX. An embedding application can select an
application-provided OpenAL library with
`dllSearch.filesystemFirst: ["openal32.dll"]` when both it and its backend
are mounted.

For the longer `--tm-solo` test, set `$game` to a complete English installation.
The runner indexes regular files under `GameData` and `Packs` and serves the
ones the guest opens. It keeps the player profile in memory. The test accepts
the initial network check in the offline guest, selects Stay Offline and
creates a local profile, then opens Play Solo, White and A01. It holds the
up arrow at the start and checks the speed, a two-digit or longer distance
and a change in the road ahead while the car and race timer remain visible.
The JSON report includes stage times, file counts and bytes read. The default
timeout is 25 minutes. This test stops after verifying motion.

To compare texture settings, save each preset in the game's launcher and
pass a copy of `Default.SystemConfig.Gbx` with `--tm-system-config FILE`.
The runner snapshots that file alone. Guest changes stay in memory. An
automated run records `systemConfigSha256` and checks that the guest read
the snapshot. The driver locates the in-game offline button in the English
and Korean layouts. The separate Windows network check still needs the
English dialog. Use the same file hash for speed comparisons. A preset can
still enable automatic quality changes or dialogs, so check the screenshots
as well. Omit this option to measure a fresh configuration.

For a full session test, use `--tm-roundtrip`. After verifying motion it
leaves the race, checks the track list, returns to the main menu and quits
through the confirmation dialog. This requires exit code zero after all the
stages. Use the frame budget on slow machines. Several seconds of simulation
per frame can otherwise prevent the game from reacting to Esc. Neither test
scores a lap.

```powershell
node dev/graphics-targets.mjs --tm "$game\TmForever.exe" --tm-roundtrip --tm-frame-ms 94 --fonts-dir "$env:SystemRoot\Fonts" --out build/roundtrip
```

For an A01 CPU comparison, build both runtimes with tests. Use the same
installation, settings snapshot, frame budget and inputs for each run.
Add `--tm-engine kwemu` or `--tm-engine kwemu-nojit` to the corresponding
kwemu runtime. With a standalone Pulmu runtime select `tier0`, `worker`
(asynchronous Tier 1) or `promote` (automatic Tier 2). These modes start
Chrome with a fresh profile and disable compiled packs. Check the
`engine`, `inputs`, `sha256`, `systemConfigSha256` and `ok` fields in
`tm.json`. Keep `--trace-pulmu` for separate diagnostics in a Pulmu run
with `--out`. It saves the CPU samples in `pulmu.json`.

Use `--tm-engine profile` and `--tm-engine profile-aot` with the same
standalone build, `--out`, `--tm-fixed-step` and `--tm-roundtrip`.
Each command runs A01 twice in a fresh Chrome profile. The first run
trains the page history with packs disabled. The second starts a fresh
guest on the same origin. Only `profile-aot` enables packs on this run.
Both runs disable persistence and restoration of compiled pages.
The main `tm.json` reports the second drive and includes the first drive
under `history.training`. The first screenshots are in `training/`.
The harness checks the profile count, the empty compiled page store and
pack transfers after exit. Pack bytes measure downloads. Check actual
Tier 3 execution separately with `--trace-pulmu`. Pass the main reports
to `compare-trackmania.mjs` in AB BA order.

For x87 diagnostics, set `PULMU_X87_TRACE=1` when building a separate
Pulmu runtime. Then run with `--trace-pulmu`. This adds observation calls
to the generated Tier 0 and JIT code. They are absent from regular builds.
The harness also saves cumulative CPU counts at menu, White, ready, start,
drive and driven in `pulmu-*.json`. Subtract matching counters for a given
thread and mode to isolate a phase. Detailed snapshots can lag by a few
seconds, so compare performance only with tracing off.

The `x87` arrays group stack operations by tier, opcode (without memory
address bits), precision and rounding controls, exception mask, raised
flags and C1. Path 0 is stack-only work, 1 and 2 are exact loads and
stores, 3 and 4 are general conversions and arithmetic. Path 6 uses
single-precision arithmetic. Paths 5, 7 and 8 use extended arithmetic
due to control settings, input encoding or result range. Path 9 compares
ordered encodings directly and 10 handles exceptional comparisons. Path
11 converts to a signed integer directly. Path 12 rounds to an ordinary
binary32 or binary64 memory value. Each row with an arithmetic
descriptor retains one raw operand pair in hexadecimal. Path 13 counts
instructions committed by a binary32 expression. Its intermediate
status is unavailable. The pair table marks consecutive addresses with
`adjacent` and identifies expression members with `fromSingle` and
`toSingle`. The `guards` rows classify failed attempts by reason at the
restart opcode. Failed attempts stay out of operation and pair totals.
Outside expressions the counters describe attempts at the status update,
before the destination store. A faulting store can appear twice. A nonzero
`dropped` count means the per-CPU table filled.

```powershell
node dev/graphics-targets.mjs --runtime build/windows-pulmu --tm "$game\TmForever.exe" --tm-engine worker --tm-roundtrip --tm-frame-ms 94 --tm-system-config "$preset" --tm-openings 1 --tm-drive-ms 180000 --fonts-dir "$env:SystemRoot\Fonts" --out build/worker-a01
```

To measure sustained driving, add `--tm-drive-ms 66000` to either automated
solo test. After it confirms acceleration and road motion, the driver keeps
the throttle down without polling pixels. The `drive` section reports copies
of presented bitmaps to the game canvas per wall second, canvas size, and
the median, 90th percentile and worst gap between consecutive copies. At
least two frames must arrive during that interval. The guest clock may run
slower than wall time. Compare the HUD in the `drive` and `driven` screenshots
to check how much race time passed.

Use `--tm-fixed-step` for a repeatable A01 drive. This opts the local test
server into a separate clock after the race HUD appears. A successful
present advances guest time by 40 ms during driving. While the car is
stationary, the driver adds 1 ms to every third step until the HUD advances
by an extra 10 ms. It aligns that digit change with the 40 ms grid.
`drive.simulation.phaseMs` reports how many single milliseconds this took.
The test rejects a missing boundary or any later correction. The shipped
runtime retains its regular clock.
Use a separate ordinary run to check real-time pacing.

```powershell
node dev/graphics-targets.mjs --runtime build/windows-pulmu --tm "$game\TmForever.exe" --tm-engine worker --tm-roundtrip --tm-fixed-step --tm-system-config "$preset" --fonts-dir "$env:SystemRoot\Fonts" --out build/fixed-worker
```

The defaults are one start and a five-minute wall limit per measured
drive. The driver waits for the no-opponent row to be highlighted and
checks the starting grid for a medal. It holds the accelerator from
countdown and presses and releases right, left, right, left and left
at fixed HUD times. `drive.inputs`
records the requested key transitions and their corresponding frames.
The page sends real arrow events three frames early. The test server
holds them until the specified present, before it resumes the rendering
thread. `drive.steeringTicks` must match all ten HUD sample ticks
at which the server accepted the keys. This catches scheduling jitter
between a browser draw and delivery to the guest keyboard queue.
The HUD reader samples race time, speed and distance on every copy from
1.60 to 8.00 seconds inclusive. This expects the original 1264 × 805
layout. `drive.simulation.rate` divides 6400 ms by the wall time between
the first and last of 161 samples. An unreadable digit, missing tick,
eight-second clock stall, missed steering event or full second without
distance gain invalidates this score. The displayed speed and distance
are rounded observations. Agreement does not establish equality of
internal vehicle state or the exact time when the game polls its queue.

To check a single run without installing a second CPU, use the recorded
[A01 reference](fixtures/trackmania-a01.json). The two kwemu JIT and two
Pulmu Tier 1 runs recorded on 2026-12-26 agreed on all 161 displayed speeds
and distances. See the [run log](../pulmu/PROGRESS.md) for the conditions.

```powershell
node dev/compare-trackmania.mjs --check-reference build/fixed-worker/tm.json
```

The command accepts one or more reports and fails if the game, settings,
controls or drive sequence differ. It prints the number of changed samples
and the earliest divergent time and values. It makes no timing comparison.

For a separate rendering check, add `--tm-views` to each fixed drive.
The server records the view transform used most often for perspective
geometry on each frame. The window pairs it with the HUD using the
presentation tick. Compare the 16 raw binary32 words per frame with

```powershell
node dev/compare-trackmania.mjs --compare-views build/kw-view/tm.json build/worker-view/tm.json
```

The command reports the first differing sample and matrix word. Missing,
ambiguous, nonfinite or stationary views invalidate the comparison.
The camera transform can reveal differences too small for the HUD.
It cannot replace a full vehicle state snapshot. Keep these captures
out of timing comparisons. A CPU trace may accompany this check.

With `--tm-views`, `--check-reference` also checks all 2,576 matrix words
against the recorded drive and reports the first mismatching element.
In a diagnostic run the HUD and the view have separate change counts.

Pass the `tm.json` files to the comparison tool in launch order. The
first pair defines A and B. Reverse the order every other pair. Use
fresh runs with one fixed start and a full menu round trip each time.

```powershell
node dev/compare-trackmania.mjs build/kw1/tm.json build/worker1/tm.json build/worker2/tm.json build/kw2/tm.json
```

The tool verifies the CPU policies, settings, game, controls, clock and
stage sequence. It reports B minus A, B divided by A and the median
absolute deviation. A win means B took less wall time. `loadMs` spans
White to ready and `gridMs` spans opponent selection to the starting
grid. `motionMs` measures the time to confirmed movement from launch.
`wallMs` measures the fixed drive. Check `hud` for the earliest speed and
distance differences, the largest spread within each engine and the
first time the two observed ranges do not overlap. A single pair cannot
measure repeatability. Run additional pairs before interpreting small
differences.

Add `--tm-steer` with `--tm-drive-ms` to compare the A01 opening turns.
The driver sends left and right arrow events on fixed presentation counts.
`drive.opening` measures the 67 gaps from the first to the 68th delivered
frame. The probe fails if the interval ends before that frame. Compare this
interval separately, since later jumps and collisions can change how much
work is visible. The same input sequence can produce slightly different
trajectories as the guest clock changes.

Use `--tm-openings 3` to separate the initial start from two restarts in
the same process. This enables steering. Each start must deliver 80 frames
within `--tm-drive-ms`, including the final steering key release. The driver
presses Delete between starts and waits for the distance counter to reset
before accelerating again. Only the first 68 frames count toward each score.
If the game offers to lower the graphics quality, the probe captures the
prompt and fails the run. Check `ok` before using any score. An interrupted
drive records its reason in `driveError` and omits the median.

```powershell
node dev/graphics-targets.mjs --tm "$game\TmForever.exe" --tm-roundtrip --tm-openings 3 --tm-drive-ms 95000 --fonts-dir "$env:SystemRoot\Fonts" --out build/a01
```

Compare `medianOpeningFps` across runs with the same CPU allocation, window
size, frame budget and settings. The `openings` array includes every start's
timings, canvas size, steering events and frame gaps. `stages.start` is the
first start and `drive` holds the last drive. Review the numbered screenshots
for changes in the scene or dialogs before comparing results.

To measure a running fullscreen D3D9 game in a release build, run
[`d3d9-fps.js`](d3d9-fps.js) as a browser DevTools snippet. Keep one game
visible in the same pane for 15 seconds. The console reports bitmap copies
to its canvas per wall second and the canvas resolution. The snippet restores
the drawing method after sampling. It reads no pixels. Measure menus and
driving separately. The browser's own refresh rate and the guest clock
can both differ from this delivery rate.

For hands-on play, use `--interactive`. This opens a separate Chrome app
window without a debug port. It sends no simulated input and runs until you
close the window. The guest can use audio. Each launch starts fresh, including
the offline player and its records. The same switch works with `--chess` and
`--aio`. Omit `--out` and `--timeout` in this mode.

```powershell
node dev/graphics-targets.mjs --tm "$game\TmForever.exe" --interactive --tm-frame-ms 94 --fonts-dir "$env:SystemRoot\Fonts"
```

Choose **Stay Offline**, create a local player, and open **Play Solo → White
→ A01-Race**. Wait for the loading bar and the key prompt. Select no opponents
and use the arrow keys to drive, Enter to respawn, or Esc for the race menu.

Slow PE32 games automatically use a 94 ms budget after two consecutive
late frames with repeated draws. A sparse frame or inactivity restores
wall speed. The timeout is four frame intervals, bounded to 5–30 seconds.
For a fixed budget from the first frame, pass
`--tm-frame-ms 94` to set the `d3d9FrameBudgetMs` launch parameter. After
a successful D3D9 Present, the group's monotonic clock runs at normal speed
for the chosen budget and at 1/64 speed for any excess until the next frame.
This keeps input timestamps, tick counts, relative waits and the performance
counter together. Queued OpenAL streams follow the measured ratio of guest
time to wall time, so the guest does not have to decode a full queue every
frame. Short PCM buffers use overlap-add to preserve pitch. Very small
buffers or expansions over the memory limit use playback rate alone.
Static effects, DirectSound, WinMM, UTC, external I/O and elapsed times stay
on the host clock. Closing the last presenting device restores normal speed.
Use `--tm-real-time` for measurements with an unpaced guest clock.

For Windows 7 Chess Titans (AMD64), place `chess.exe`, `chess.dll` and
`en-US/chess.exe.mui` together. The 150-second test waits for the default
camera and both pawn ranks, dismisses the tip and selects e2. It checks
that e3 and e4 light up before clicking e4, then looks for the white pawn
on e4 and a black piece on rank five or six. The test closes the title bar
and checks the two localized folders and both moves in the saved game.
It launches a new process in the same in-memory profile, accepts the resume
prompt, verifies the restored board and closes it again. Both processes
must exit successfully. The report records each milestone in milliseconds.
Interactive sessions leave all moves and close actions to the player.

Use [AIO Graphics Test 2.3.1](https://github.com/The412Banner/AIO-Graphics-Test/releases/tag/2.3.1)
with `--api dx7`, `ddraw2d`, `dx8`, `dx9`, `dx10`, `dx11`, `dx12`, `gl` or `vk`.
DirectDraw, D3D7 through D3D9 and WGL share the WebGL2 path. D3D10 through
D3D12 share the WebGPU runtime. Supply `--compiler-dir` for those three
benchmarks to compile the application's HLSL. Vulkan loads the unkernel
ICD and translates SPIR-V to WGSL using Execute's shader translator.

Use `--api gui` with the same compiler directory to test AIO's default
interactive shell. The automated test maximizes the window, selects each
of the eight graphics backends in list view and returns to D3D11. For each
selection it checks the active row and motion inside the scene, excluding
the frame graph and FPS display. It restores the window to its original
client size, verifies motion again, and closes it. The default timeout for
this test is two minutes. Add `--interactive` to drive the shell yourself.

Each individual API test runs a three-second benchmark. The test requires at least three changes
in the center of the client canvas across half a second of consecutive colored
samples. It checks for a benchmark report with frames, clicks its OK button
and requires a successful exit. The test deliberately leaves failure
dialogs in its report. The optional `--compiler-dir` copies only `d3dcompiler_47.dll`
and `msvcp_win.dll` into AIO's in-memory directory for a local compiler comparison.

Use `--runtime DIR` for a different test build, `--timeout MS` to change the
30-second limit, and `--out DIR` to retain screenshots and the JSON report.
The report includes the EXE SHA-256. Timing is relative to page navigation.
Canvas sampling adds overhead to the benchmark. Compare startup times and
reported frame rates under the same test conditions. Set `EXECUTE_TEST_WEBGPU=1`
for `lib/tests/desktop.mjs` to include the self-contained D3D10/D3D11 resource
interoperability and pixel readback test.
