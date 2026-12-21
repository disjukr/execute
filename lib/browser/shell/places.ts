import type { ExecuteRegistry, RegistryKey } from "../registry.ts";
import type { Workspace } from "./workspace.ts";

// Match shell-known-folders.h. Read the guest's configured locations even
// when they were redirected to another drive or are outside the profile.
const locations = [
  ["desktop", "Desktop", "Desktop", "바탕 화면"],
  ["downloads", "{374DE290-123F-4565-9164-39C4925E467B}", "Downloads", "다운로드"],
  ["documents", "Personal", "Documents", "문서"],
  ["pictures", "My Pictures", "Pictures", "사진"],
  ["music", "My Music", "Music", "음악"],
  ["videos", "My Video", "Videos", "동영상"],
] as const;

export type PlaceIcon = typeof locations[number][0];
export type Place = {icon: PlaceIcon; path: string; title: string};
const decoder = new TextDecoder("utf-16le");
const folders = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";

export async function folderPlaces(workspace: Workspace, registry: ExecuteRegistry, ko: boolean,
  signal: AbortSignal): Promise<Place[]> {
  async function read(keyPath: string, name: string, profile?: string) {
    signal.throwIfAborted();
    const key: RegistryKey = {hive:"HKEY_CURRENT_USER",view:64,path:keyPath};
    try {
      if (!registry.readValueChecksKey && !await registry.hasKey(key,signal)) return;
      signal.throwIfAborted();
      const value = await registry.readValue(key,name,signal);
      if (!value || (value.type !== 1 && value.type !== 2) || value.bytes.length % 2) return;
      let path = decoder.decode(value.bytes).split("\0",1)[0];
      if (value.type === 2 && profile) path = path.replace(/%USERPROFILE%/ig, () => profile);
      if (/^[a-z]:\\/i.test(path)) return path;
    } catch { signal.throwIfAborted(); }
  }

  const profile = await read("Volatile Environment","USERPROFILE");
  const places = await Promise.all(locations.map(async ([icon,key,english,korean]): Promise<Place | undefined> => {
    const path = await read(folders,key,profile) ?? (profile && profile + "\\" + english);
    signal.throwIfAborted();
    if (!path) return;
    try {
      const item = await workspace.item(path);
      if (item?.kind === "directory") return {icon,path:item.path,title:ko ? korean : english};
    } catch { /* An inaccessible or out-of-scope folder has no shortcut. */ }
  }));
  signal.throwIfAborted();
  const seen = new Set<string>();
  return places.filter((place): place is Place => {
    if (!place || seen.has(place.path.toLowerCase())) return false;
    seen.add(place.path.toLowerCase());
    return true;
  });
}
