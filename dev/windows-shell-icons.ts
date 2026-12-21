import { readFileSync } from "node:fs";
import { join } from "node:path";
import { executableIcon } from "../lib/browser/executable-icon.ts";
import type { ExecuteShellIcons } from "@disjukr/execute";

type ShellIconName = keyof ExecuteShellIcons;

// Only used for local, interactive previews. No host path is accepted from
// HTTP or guest code, and neither the PE files nor the icons enter dist.
export async function windowsShellIcons(): Promise<ExecuteShellIcons> {
  const windows = process.env.SystemRoot ?? "";
  const icons: ExecuteShellIcons = {};
  if (process.platform !== "win32" || !windows) return icons;

  async function read(file: string, groups: Partial<Record<ShellIconName, number | null>>) {
    let image: Buffer;
    try { image = readFileSync(join(windows, file)); }
    catch { return; }
    for (const [name, id] of Object.entries(groups)) {
      const frames: Record<number,string> = {};
      for (const size of [16, 20, 24, 32, 40, 48, 64]) {
        const frame = executableIcon(image, id ?? undefined, size);
        if (frame) frames[size] = "data:image/x-icon;base64," + Buffer.from(await frame.arrayBuffer()).toString("base64");
      }
      if (Object.keys(frames).length) icons[name as ShellIconName] = frames;
    }
  }

  // Explorer's Start menu shortcut specifies image index zero. The first
  // RT_GROUP_ICON can have a string name, so don't assume a numeric ID.
  await read("explorer.exe", {explorer:null});
  await read("SystemResources/shell32.dll.mun", {file:1, folder:4, drive:9, home:51380});
  // Known-folder resources selected by Explorer's FolderDescriptions.
  await read("SystemResources/imageres.dll.mun", {computer:109, text:102, image:70, archive:174,
    desktop:183, downloads:184, documents:112, pictures:113, music:108, videos:189});
  return icons;
}
