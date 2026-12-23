// Named PE assets available to an ordinary AMD64 guest. Embedded DLLs are built separately.
export const amd64Libraries = [
  "kernelbase.dll", "user32.dll", "gdi32.dll", "dwmapi.dll", "shell32.dll", "dcomp.dll",
  "comctl32.dll", "comdlg32.dll", "propsys.dll", "combase.dll", "ole32.dll", "dxgi.dll",
  "d3d9.dll", "rpcrt4.dll", "shlwapi.dll", "ucrtbase.dll", "crypt32.dll", "cryptsp.dll", "oleaut32.dll",
  "uiautomationcore.dll", "sechost.dll", "shcore.dll", "version.dll", "urlmon.dll", "iertutil.dll", "bcrypt.dll",
  "gdiplus.dll", "winspool.drv", "uxtheme.dll", "elscore.dll", "dwrite.dll", "bcp47langs.dll",
  "powrprof.dll", "wintypes.dll", "imm32.dll", "cfgmgr32.dll", "userenv.dll", "profapi.dll", "winmm.dll", "msctf.dll",
];

export const amd64DeferredLibraries = [
  "bcryptprimitives.dll", "mpr.dll", "avicap32.dll", "avrt.dll", "ncrypt.dll", "netapi32.dll", "pdh.dll",
  "setupapi.dll", "winhttp.dll", "wininet.dll", "wintrust.dll", "dbghelp.dll",
  "icu.dll", "atl.dll", "wtsapi32.dll", "psapi.dll", "secur32.dll",
  "slc.dll", "gameux.dll", "dinput8.dll", "hid.dll", "dsound.dll", "oleacc.dll", "windowscodecs.dll",
  "msimg32.dll", "cabinet.dll", "xinput9_1_0.dll", "xinput1_3.dll", "xinput1_4.dll", "usp10.dll",
  "ws2_32.dll", "wsock32.dll", "iphlpapi.dll", "mmdevapi.dll", "mfplat.dll", "mf.dll", "d3d8.dll", "ddraw.dll", "opengl32.dll", "vulkan-1.dll",
];
