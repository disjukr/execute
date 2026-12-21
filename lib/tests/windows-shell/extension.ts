import type { ExecuteRegistry, RegistryKey } from "../../browser/registry";

const handler = "{E8A35044-B26F-4C2E-9F63-2803B1993D83}";

function text(value: string) {
  const units = new Uint16Array(value.length + 1);
  for (let i = 0; i < value.length; i++) units[i] = value.charCodeAt(i);
  return {type:1,bytes:new Uint8Array(units.buffer)};
}

export function extensionRegistry(view: 32 | 64, path: string): ExecuteRegistry {
  const values = new Map<string, Record<string,string>>();
  function add(key: string, value: string) {
    const parts = key.toLowerCase().split("\\");
    for (let n = 1; n < parts.length; n++) {
      const parent = parts.slice(0,n).join("\\");
      if (!values.has(parent)) values.set(parent,{});
    }
    values.set(key.toLowerCase(),{"":value});
  }
  add(".txt","Execute.Text");
  add("Execute.Text\\shellex\\ContextMenuHandlers\\Inspect",handler);
  add("Directory\\Background\\shellex\\ContextMenuHandlers\\Inspect",handler);
  add("CLSID\\"+handler+"\\InprocServer32",path);
  values.get(("CLSID\\"+handler+"\\InprocServer32").toLowerCase())!.threadingmodel = "Apartment";
  function lookup(key: RegistryKey) {
    if (key.hive !== "HKEY_CLASSES_ROOT" || key.view !== view) return;
    return values.get(key.path.toLowerCase());
  }
  return {
    hasKey(key) { return !!lookup(key); },
    readValue(key, name) {
      const value = lookup(key)?.[name.toLowerCase()];
      if (value !== undefined) return text(value);
    },
    enumerateKey(key,index) {
      if (!lookup(key)) return;
      const prefix = key.path.toLowerCase()+"\\";
      const name = Array.from(values.keys()).filter(path => path.startsWith(prefix) &&
        !path.slice(prefix.length).includes("\\"))[index]?.slice(prefix.length);
      if (name) return {name, className:"",lastWriteTime:0n};
    },
  };
}
