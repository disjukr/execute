import type { PlaceIcon } from "./places.ts";
export type ShellIconName = PlaceIcon | "explorer" | "folder" | "computer" | "drive" | "home" | "text" | "file" | "image" | "archive";

/** Image URLs indexed by physical pixel size. The desktop never reads host
 * resources itself. An embedder can provide any subset of icons or sizes. */
export type ExecuteShellIcons = Partial<Record<ShellIconName, Record<number, string>>>;

export function stockIcon(icons: ExecuteShellIcons | undefined, name: ShellIconName, pixels: number) {
  const frames = icons?.[name];
  if (!frames) return;
  if (frames[pixels]) return frames[pixels];
  let larger = Infinity, smaller = 0;
  for (const size of Object.keys(frames).map(Number)) {
    if (size > pixels) larger = Math.min(larger, size);
    else smaller = Math.max(smaller, size);
  }
  return frames[Number.isFinite(larger) ? larger : smaller];
}
