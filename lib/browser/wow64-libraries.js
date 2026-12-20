// Runtime assets for a 32-bit process, whether it starts the group or is
// launched by a native process later. Native dependencies are loaded separately.
export const wow64Libraries = [
  "wow64host.exe",
  ...[
    "kernel32", "kernelbase", "ntdll", "user32", "gdi32", "dsound", "openal32", "winmm", "mfplat",
    "shell32", "ole32", "combase", "comctl32", "oleaut32", "oleacc", "rpcrt4", "advapi32",
    "shfolder", "shcore", "shlwapi", "iphlpapi", "netutils", "wkscli", "version", "wtsapi32",
    "psapi", "cryptsp", "crypt32", "bcrypt", "dinput8", "d3d9", "dwrite", "urlmon", "uxtheme",
    "imm32", "msctf", "dwmapi", "wintrust", "gdiplus", "uiautomationcore", "ws2_32", "wininet", "msvcrt",
  ].map(name => "i386-" + name + ".dll"),
];
