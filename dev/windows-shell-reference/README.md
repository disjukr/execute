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
