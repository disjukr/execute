import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import type { ExecuteRegistry } from "../browser/registry";
import { runExecutable } from "../browser/launch";

const path = "C:\\shell-known-folders.exe";
const mode = new URLSearchParams(location.search).get("mode") ?? "1";
const result = document.querySelector<HTMLElement>("#result")!;
const verified: string[] = [];
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./shell-known-folders.exe").then(response => response.blob()),
});
const userFolders = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
const profile = "D:\\Profiles\\测试";
const registry: ExecuteRegistry = {
  hasKey(key) { return [userFolders, "Volatile Environment"].includes(key.path); },
  readValue(key, name) {
    let type = 1, text: string | undefined;
    if (key.path === "Volatile Environment" && name === "USERPROFILE") text = profile;
    else if (key.hive === "HKEY_CURRENT_USER") {
      if (name === "Local AppData") {
        text = "%USERPROFILE%\\Cache";
        type = 2;
      } else if (name === "Personal") text = "E:\\Docs";
      else if (name === "My Pictures") text = "C:\\..\\Hidden";
      else if (name === "My Video") throw Error("Permission denied");
    } else if (name === "{374DE290-123F-4565-9164-39C4925E467B}") {
      text = "%SystemDrive%\\Shared\\Inbox";
      type = 2;
    }
    if (text !== undefined) return {
      type, bytes: new Uint8Array(Uint16Array.from((text + "\0").split(""), c => c.charCodeAt(0)).buffer),
    };
  },
};
if (mode === "1") files.stat = async path => {
  verified.push(path);
  if (path === "E:\\Docs") return { kind: "file" };
  if (["C:\\windows", profile + "\\Cache"].includes(path)) return { kind: "directory" };
};
try {
  const code = await runExecutable({path, args: [mode]}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    signal: new AbortController().signal, fileSystem: files, registry: mode === "0" ? undefined : registry,
    onShellEvent() {},
  });
  result.dataset.verified = JSON.stringify(verified);
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
