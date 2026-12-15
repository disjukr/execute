import type { ExecuteFileSystem } from "./file-system";
import { packageDrivePath } from "./launch-spec.ts";
import type { ExecuteRegistry } from "./registry";

/** Only for a family already checked against the registered launch graph.
 * A host without native ApplicationData paths may expose the current
 * account's existing package stores via its registry and filesystem. */
export async function packageFolders(
  fs: ExecuteFileSystem, family: string, registry: ExecuteRegistry, signal: AbortSignal,
) {
  signal.throwIfAborted();
  if (!fs.stat) return {};
  const value = await registry.readValue({
    hive: "HKEY_CURRENT_USER", view: 64,
    path: "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",
  }, "Local AppData", signal);
  signal.throwIfAborted();
  if (value?.type !== 1 || !value.bytes.length || value.bytes.length % 2) return {};
  let root: string;
  try {
    const path = new TextDecoder("utf-16le", { fatal: true }).decode(value.bytes)
      .replace(/\0+$/, "").replace(/\\+$/, "");
    root = packageDrivePath(path) + "\\Packages\\" + family;
    if (root.length + "\\RoamingState".length >= 260) return {};
  } catch {
    return {};
  }
  const resolve = async (name: string) => {
    const path = root + "\\" + name;
    const entry = await fs.stat!(path);
    signal.throwIfAborted();
    return entry?.kind === "directory" ? path : undefined;
  };
  const [localFolder, roamingFolder, temporaryFolder] = await Promise.all(
    ["LocalState", "RoamingState", "TempState"].map(resolve),
  );
  return { localFolder, roamingFolder, temporaryFolder };
}
