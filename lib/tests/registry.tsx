import { runExecutable } from "../browser/launch";
import { memoryFileSystem } from "../browser/file-system";
import type { ExecuteRegistry, RegistryKey } from "../browser/registry";

const expected = /^(?:Software\\ExecuteRegistryFixture)(?:\\Nested)?$/i;
function validKey(key: RegistryKey, signal: AbortSignal) {
  signal.throwIfAborted();
  return key.hive === "HKEY_LOCAL_MACHINE" && key.view === 32 && expected.test(key.path);
}
const registry: ExecuteRegistry = {
  async hasKey(key, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    return validKey(key, signal);
  },
  async readValue(key, name, signal) {
    await new Promise(resolve => setTimeout(resolve, 1));
    if (!validKey(key, signal) || !/\\Nested$/i.test(key.path) || name !== "Counter") return;
    return { type: 4, bytes: Uint8Array.from([0x78, 0x56, 0x34, 0x12]) };
  },
};
export async function launchWithRegistry(query: URLSearchParams) {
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
