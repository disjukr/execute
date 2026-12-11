import { runExecutable } from "../browser/launch";
import { memoryFileSystem } from "../browser/file-system";
import type { ExecuteRegistry, RegistryKey } from "../browser/registry";

const expected = /^(?:Software\\ExecuteRegistryFixture)(?:\\Nested)?$/i;
const counter = { type: 4, bytes: Uint8Array.from([0x78, 0x56, 0x34, 0x12]) };
let nestedExists = true;
function validKey(key: RegistryKey, signal: AbortSignal) {
  signal.throwIfAborted();
  return key.hive === "HKEY_LOCAL_MACHINE" && key.view === 32 && expected.test(key.path) &&
    (nestedExists || !/\\Nested$/i.test(key.path));
}
const registry: ExecuteRegistry = {
  async hasKey(key, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    return validKey(key, signal);
  },
  async readValue(key, name, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    if (!validKey(key, signal) || !/\\Nested$/i.test(key.path)) return;
    if (name === "Counter") return counter;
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
export async function launchWithRegistry(query: URLSearchParams) {
  nestedExists=true;
  const name = query.has("x86") ? "registry32.exe" : "registry.exe";
  const path = "C:\\" + name;
  const exe = await fetch("./" + name).then(response => response.blob());
  return runExecutable({ path, args: query.has("absent") ? ["absent"] : [] }, {
    display: document.querySelector<HTMLElement>("#desktop")!,
    assetsURL: "../assets/",
    fileSystem: memoryFileSystem({ [path]: exe }),
    registry: query.has("absent") ? undefined : registry,
    signal: new AbortController().signal,
    onShellEvent() {},
  });
}

const result = document.querySelector<HTMLOutputElement>("#result")!;
try {
  result.value = "Exit code " + await launchWithRegistry(new URLSearchParams(location.search));
} catch (error) {
  result.value = String(error);
}
