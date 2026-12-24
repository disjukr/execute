import type { ExecuteRegistry, RegistryKey, RegistryValue } from "../browser/registry";
import type { installedFiles } from "./installed-files";

type Value = RegistryValue & { name: string };
type Key = { name: string; children: Map<string, Key>; values: Map<string, Value> };

// Each launch gets a new in-memory registry, including an explicit inventory
// of the only fonts copied to its C: drive.
export function profileRegistry(fonts: Record<string, string>,
  storage?: ReturnType<typeof installedFiles>["storage"]): ExecuteRegistry {
  const profile="C:\\Users\\User";
  const folders={
    Desktop:"Desktop", Personal:"Documents", "My Pictures":"Pictures", "My Music":"Music", "My Video":"Videos",
    "{374DE290-123F-4565-9164-39C4925E467B}":"Downloads",
    AppData:"AppData\\Roaming", "Local AppData":"AppData\\Local",
    "{A520A1A4-1780-4FF6-BD18-167343C5AF16}":"AppData\\LocalLow",
  };
  if (storage) {
    storage.createDirectory("C:\\Users");
    storage.createDirectory(profile);
    for (const path of ["AppData",...Object.values(folders),"AppData\\Local\\Temp"])
      storage.createDirectory(profile+"\\"+path);
  }
  const roots = new Map<string, Key>();
  function lookup(key: RegistryKey, create = false) {
    const root = key.hive + key.view;
    let node = roots.get(root);
    if (!node) {
      node = { name: key.hive, children: new Map(), values: new Map() };
      roots.set(root, node);
    }
    for (const name of key.path.split("\\").filter(Boolean)) {
      let next: Key | undefined = node.children.get(name.toLowerCase());
      if (!next) {
        if (!create) return;
        next = { name, children: new Map(), values: new Map() };
        node.children.set(name.toLowerCase(), next);
      }
      node = next;
    }
    return node;
  }
  for (const view of [32,64] as const) {
    // RegisterGPNotification opens the parent for KEY_NOTIFY even in
    // a clean profile with no policy values installed.
    for (const hive of ["HKEY_CURRENT_USER","HKEY_LOCAL_MACHINE"] as const)
      lookup({hive,view,path:"Software\\Policies"},true);
    function setString(hive: RegistryKey["hive"], path: string, name: string, value: string) {
      const key = lookup({hive, view, path}, true)!;
      const bytes = new Uint8Array(Uint16Array.from(value + "\0", c => c.charCodeAt(0)).buffer);
      key.values.set(name.toLowerCase(), { name, type: 1, bytes });
    }
    for (const [file, family] of Object.entries(fonts))
      setString("HKEY_LOCAL_MACHINE", "Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts",
        family + " (TrueType)", file);
    setString("HKEY_CURRENT_USER","Volatile Environment","USERPROFILE",profile);
    for (const [name,path] of Object.entries(folders))
      setString("HKEY_CURRENT_USER","Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders",
        name,profile+"\\"+path);
  }
  return {
    hasKey: key => !!lookup(key),
    createKey(key) {
      if (lookup(key)) return false;
      lookup(key, true);
      return true;
    },
    readValue: (key, name) => lookup(key)?.values.get(name.toLowerCase()),
    writeValue(key, name, value) {
      lookup(key, true)!.values.set(name.toLowerCase(), { ...value, name });
    },
    enumerateValue: (key, i) => [...lookup(key)?.values.values() ?? []][i],
    enumerateKey(key, i) {
      const item = [...lookup(key)?.children.values() ?? []][i];
      return item && { name: item.name, className: "", lastWriteTime: 0n };
    },
    queryKeyInfo(key) {
      const item = lookup(key);
      if (!item) return;
      const values = [...item.values.values()];
      return { className: "", lastWriteTime: 0n, subkeyCount: item.children.size, maxSubkeyClassLength: 0,
        maxSubkeyNameLength: Math.max(0, ...[...item.children.values()].map(x => x.name.length)),
        valueCount: values.length, maxValueNameLength: Math.max(0, ...values.map(x => x.name.length)),
        maxValueDataLength: Math.max(0, ...values.map(x => x.bytes.length)) };
    },
    deleteValue: (key, name) => !!lookup(key)?.values.delete(name.toLowerCase()),
    deleteKey(key) {
      const item = lookup(key);
      if (!item) return "missing";
      if (item.children.size || !key.path) return "hasSubkeys";
      const path = key.path.split("\\").slice(0,-1).join("\\");
      lookup({...key, path})!.children.delete(item.name.toLowerCase());
      return "deleted";
    },
  };
}
