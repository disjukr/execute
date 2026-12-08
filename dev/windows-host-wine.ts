// The opt-in development harness presents these modules as read-only guest files.
export const wineGuiDlls = ["user32.dll", "gdi32.dll", "win32u.dll", "dwmapi.dll", "shell32.dll"] as const;
const root = "C:\\ExecuteWineGui\\";
export function wineGuiDllName(name: string) {
  const lower = name.toLowerCase();
  return wineGuiDlls.find((dll) => dll === lower);
}
export function wineGuiDllPath(name: string) {
  const dll = wineGuiDllName(name);
  return dll ? root + dll : undefined;
}
export function wineGuiNameFromPath(path: string) {
  const normalized = path.replaceAll("/", "\\").toLowerCase();
  if (!normalized.startsWith(root.toLowerCase())) return undefined;
  return wineGuiDllName(normalized.slice(root.length));
}
