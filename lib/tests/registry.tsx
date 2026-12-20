import { runExecutable } from "../browser/launch";
import { memoryFileSystem } from "../browser/file-system";
import type { ExecuteRegistry, RegistryKey } from "../browser/registry";
import { profileRegistry } from "./chrome-profile";

const expected = /^(?:Software\\ExecuteRegistryFixture)(?:\\Nested)?$/i;
const sortPath = /^System\\CurrentControlSet\\Control\\Nls\\Sorting\\Ids$/i;
const sortGuid = "{00000001-57ee-1e5c-00b4-d0000bb1e11e}\0";
const sortValue = {type:1,bytes:Uint8Array.from(Array.from(sortGuid,ch=>[ch.charCodeAt(0),0]).flat())};
const sortReads = new Map<string,number>();
const counter = { type: 4, bytes: Uint8Array.from([0x78, 0x56, 0x34, 0x12]) };
let nestedExists = true;
function sortKey(key: RegistryKey) {
  return key.hive === "HKEY_LOCAL_MACHINE" && key.view === 64 && sortPath.test(key.path);
}
function validKey(key: RegistryKey, signal: AbortSignal) {
  signal.throwIfAborted();
  return key.hive === "HKEY_LOCAL_MACHINE" && key.view === 32 && expected.test(key.path) &&
    (nestedExists || !/\\Nested$/i.test(key.path));
}
function fipsKey(key: RegistryKey) {
  return key.hive==="HKEY_LOCAL_MACHINE" && key.view===64 &&
    /^System\\CurrentControlSet\\Control\\Lsa\\FipsAlgorithmPolicy$/i.test(key.path);
}
function themeKey(key: RegistryKey) {
  return key.hive==="HKEY_CURRENT_USER" && key.view===64 &&
    /^Software\\Microsoft\\Windows\\CurrentVersion\\ThemeManager$/i.test(key.path);
}
const policies = new Set<string>();
let policyRules = false;
function restrictionKey(key: RegistryKey) {
  return key.hive==="HKEY_LOCAL_MACHINE" && key.view===64 &&
    /^Software\\Policies\\Microsoft\\Windows\\Safer\\CodeIdentifiers$/i.test(key.path);
}
const registry: ExecuteRegistry = {
  async hasKey(key, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    if (key.hive==="HKEY_CURRENT_USER" && key.view===64) return themeKey(key) || policies.has(key.path.toLowerCase());
    return restrictionKey(key) || fipsKey(key) || sortKey(key) || validKey(key, signal);
  },
  createKey(key,signal) {
    signal.throwIfAborted();
    if (key.hive!=="HKEY_CURRENT_USER" || key.view!==64 || !/^Software\\Policies\\(One|Two|Three)$/i.test(key.path))
      throw Error("Unexpected policy key");
    const size=policies.size;
    policies.add(key.path.toLowerCase());
    return size!==policies.size;
  },
  async readValue(key, name, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    if (themeKey(key)) {
      const text=name==="ThemeActive" ? "1" : name==="DllName" ? "C:\\test.msstyles" : undefined;
      if (text) return {type:1,bytes:Uint8Array.from(Array.from(text+"\0",ch=>[ch.charCodeAt(0),0]).flat())};
    }
    if (restrictionKey(key) && name==="DefaultLevel") return {type:4,bytes:Uint8Array.of(0,0,0,0)};
    if (fipsKey(key) && name==="Enabled") return {type:4,bytes:Uint8Array.of(1,0,0,0)};
    if (sortKey(key)) {
      signal.throwIfAborted();
      const id=name.toLowerCase();
      sortReads.set(id,(sortReads.get(id) ?? 0)+1);
      return sortValue;
    }
    if (!validKey(key, signal) || !/\\Nested$/i.test(key.path)) return;
    if (name === "Counter") return counter;
    if (name === "Resource") return {type:2,bytes:Uint8Array.from(
      Array.from("@registry.exe,-1337",ch=>[ch.charCodeAt(0),0]).flat())};
    if (name === "Label") return {type: 1, bytes: Uint8Array.of(0x42, 0x30, 0, 0)};
  },
  enumerateKey(key,index,signal) {
    if (validKey(key,signal) && !/\\Nested$/i.test(key.path) && index===0)
      return {name:"Nested",className:"TestClass",lastWriteTime:0x123456789abcdn};
  },
  enumerateValue(key,index,signal) {
    if (validKey(key,signal) && /\\Nested$/i.test(key.path) && index===0)
      return {name:"Counter",...counter};
  },
  queryKeyInfo(key,signal) {
    if (restrictionKey(key)) return {className:"",subkeyCount:policyRules ? 1 : 0,maxSubkeyNameLength:6,
      maxSubkeyClassLength:0,valueCount:1,maxValueNameLength:12,maxValueDataLength:4,lastWriteTime:0n};
    if (validKey(key,signal) && /\\Nested$/i.test(key.path))
      return {className:"TestClass",subkeyCount:0,maxSubkeyNameLength:0,maxSubkeyClassLength:0,
        valueCount:1,maxValueNameLength:7,maxValueDataLength:4,lastWriteTime:0x123456789abcdn};
  },
  deleteKey(key,signal) {
    if (!validKey(key,signal)) return "missing";
    if (!/\\Nested$/i.test(key.path)) return "hasSubkeys";
    nestedExists=false;
    return "deleted";
  },
};
function registryWithValueDeletion(): ExecuteRegistry {
  let deleted=false;
  return {
    ...registry,
    readValue(key,name,signal) {
      if (name==="Counter" && deleted) return;
      return registry.readValue(key,name,signal);
    },
    deleteValue(key,name,signal) {
      if (!validKey(key,signal) || !/\\Nested$/i.test(key.path) || name!=="Counter" || deleted)
        return false;
      deleted=true;
      return true;
    },
  };
}
export async function launchWithRegistry(query: URLSearchParams) {
  policyRules=query.has("rules");
  nestedExists=true;
  policies.clear();
  policies.add("software\\policies");
  sortReads.clear();
  const name = query.has("x86") ? "registry32.exe" : "registry.exe";
  const path = "C:\\" + name;
  const exe = await fetch("./" + name).then(response => response.blob());
  const mode = ["absent","container","rules","delete-value"].find(name => query.has(name));
  return runExecutable({ path, args: mode ? [mode] : [] }, {
    display: document.querySelector<HTMLElement>("#desktop")!,
    assetsURL: "../assets/",
    fileSystem: memoryFileSystem({
      [path]: exe, "C:\\test.msstyles": exe,
      "C:\\fixture.ini": new Blob(["[main]\r\nname=Test\r\n"]),
    }),
    registry: mode==="absent" ? undefined : mode==="container" ? profileRegistry({}) :
      mode==="delete-value" ? registryWithValueDeletion() : registry,
    signal: new AbortController().signal,
    onShellEvent() {},
  });
}

const result = document.querySelector<HTMLOutputElement>("#result")!;
try {
  const query = new URLSearchParams(location.search);
  const exit = await launchWithRegistry(query);
  if (exit===42 && !query.has("absent") && !query.has("x86") && !query.has("container") &&
      !query.has("delete-value") &&
      (sortReads.get("")!==1 || sortReads.get("en-us")!==1))
    throw Error("Sort lookup counts: "+JSON.stringify(Object.fromEntries(sortReads)));
  result.value = "Exit code " + exit;
} catch (error) {
  result.value = String(error);
}
