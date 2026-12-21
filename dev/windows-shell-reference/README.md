# Windows shell references

Run `node dev/windows-shell-reference/capture.mjs` from a Windows 11 desktop
with Zig and Node on PATH. The tool builds an executable with a common
controls v6 manifest and another without it. Both create their own hidden
parent and draw into memory DCs. No desktop screenshots, mouse movement or
system preference changes are needed.

Results stay in `build/shell-reference/{v6,legacy}`. The first row of
`buttons.png` shows the normal, hot, pressed, disabled, default and focused
HWND. The second row includes keyboard interaction, Explorer sub-app,
explicit classic and owner-drawn controls. The last five rows are direct
theme calls at 96, 120, 144, 168 and 192 DPI. Each DPI is a theme handle and
a scaled message font, not a change to the monitor configuration. The actual
HWND is measured at the current monitor DPI. See `buttons.txt` for property
results (hex HRESULT/value), state bits, capture and clicks.

Each BGRA file is a top-down surface. Theme suffixes 0, 1 and 2 mean black,
white and RGB f0f0f0 backgrounds. Keep these machine-local outputs out of
the package. Record independently measured colors, geometry and behavior
in the implementation. Don't make runtime drawing depend on access to a
Windows installation.

After capturing an Aero NormalColor reference, run
`node dev/windows-shell-reference/compare.mjs`. It checks the shared
push button drawing model against all six states on each of the three
backgrounds. The resulting `comparison.png` alternates native and modeled
rows. This comparison excludes text rasterization and transient animation.

## Common file dialogs

Run `node dev/windows-shell-reference/dialog.mjs` on Windows to create an
isolated sample folder and measure Open, Save As and Pick Folders at the
current monitor DPI. The test places its own modal dialogs offscreen,
verifies the folder identity, prints only the client area, masks the tree
containing pinned locations, and cancels each dialog. A fresh client GUID
and FOS_DONTADDTORECENT keep the selection separate from recent files.
The script writes `geometry.txt` and three local images to the printed
`build/shell-reference/dialog-*` directory. The address bar can include
part of the checkout path. Do not ship or commit the images.

The `event` lines in `geometry.txt` record the callback order, active file
type, HRESULTs for item queries and the selected and accepted item counts.
The sink returns `S_FALSE` from `OnFileOk`. Compare the queries at `ok` and
`veto` in the same open window. No selected document is opened or saved.

On build 26300 at 96 DPI in ko-KR the observed client is 944 × 501.
Navigation occupies 55 px and the command bar 31 px. The 160 px tree
is followed by the details view, with a 25 px header and 21 px rows.
Open reserves 83 px for its footer. Save As uses 100 px for the two
stacked fields and 59 px for actions. The default positive and cancel
buttons are 88 × 26, with a 12 px gap and 17 px right/bottom margins.
The focus starts on the name field using 12 px Malgun Gothic.

## Explorer icons

On Windows, `pnpm dev`, `pnpm dev:chrome` and `pnpm dev:apps` use the
local shell's icon frames. Open Explorer with Ctrl+Shift+E. At 100% zoom
the taskbar uses a 24 px image and the tree uses 16 px images. At 200% they
use the 48 px and 32 px originals. In between, choose the next larger
frame when Windows has no exact size. The app launcher supplies icons in
its private manifest. The Vite preview serves them to same-origin requests
from loopback. The guest sees no host paths or additional mounted files.

The File Explorer shortcut on the reference machine uses image index zero
in explorer.exe. The first group has a name. Numeric group 101 is a
different image. Folder, Home, drive, document, picture and PC icons are
in the shell32 and imageres resource satellites. To check a frame, compare
the unscaled image drawn to an opaque canvas against the vertically flipped
32-bit DIB composited over the same background. Premultiplication can round
a translucent channel by one level.

The package accepts the same table via `fileShell.icons`, with URLs keyed
by icon name and physical size, e.g. `{explorer: {24: url24, 48: url48}}`.
Missing resources and failed decodes use built-in drawings. No host icon
files are part of the package or the static site.
