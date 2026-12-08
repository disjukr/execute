import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import type { ExecuteRegistry } from "../browser/registry";
import { runExecutable } from "../browser/launch";

const mode = new URLSearchParams(location.search).get("mode") ?? "1";
const drive = mode === "drive-type" || mode === "drive-type-unavailable";
const extensionSettings = mode === "extension-settings" || mode === "extension-settings-unavailable";
const folderItem = mode === "known-folder-item" || mode === "known-folder-item-unavailable";
const folderPidl = mode === "known-folder-pidl" || mode === "known-folder-pidl-unavailable";
const filename = drive ? "shell-drive-type.exe" : extensionSettings ? "shell-settings.exe" :
  folderItem ? "shell-known-folder-item.exe" : folderPidl ? "shell-known-folder-pidl.exe" : "shell-known-folders.exe";
const path = "C:\\" + filename;
const result = document.querySelector<HTMLElement>("#result")!;
const verified: string[] = [];
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./" + filename).then(response => response.blob()),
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
let settingsOpens=0, settingsReads=0;
const settings: ExecuteRegistry = {
  hasKey(key) {
    verified.push("open:"+key.path);
    if (key.hive !== "HKEY_CURRENT_USER" || key.view !== 64 ||
        key.path !== "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced")
      throw Error("Unexpected setting key");
    if (++settingsOpens===9) throw Error("Key denied");
    return true;
  },
  readValue(_key,name) {
    verified.push("read:"+name);
    if (name !== "HideFileExt") throw Error("Unexpected setting value");
    const index=settingsReads++;
    const values=[[0,0,0,0],[1,0,0,0],[255,255,255,255],[0,0,0,0],[1,0,0],[1,2,3,4,5]];
    if (index===6) return undefined;
    if (index===7) throw Error("Value denied");
    return {type:index===3?3:4,bytes:Uint8Array.from(values[index])};
  },
  writeValue(_key,name) {
    verified.push("write:"+name);
    throw Error("Shell settings must not write");
  },
};
if (mode === "1" || mode === "6") files.stat = async path => {
  verified.push(path);
  if (path === "E:\\Docs") return { kind: "file" };
  if (["C:\\windows", profile + "\\Cache", "D:\\PackageData\\测试\\LocalState"].includes(path)) return { kind: "directory" };
};
if (mode === "known-folder-item") files.stat = async path => {
  verified.push(path);
  switch (path) {
    case "E:\\Docs":
    case "E:\\Docs\\Nested\\資料": return { kind: "directory" };
    case "E:\\Docs\\日本語.txt": return { kind: "file" };
    case "E:\\Docs\\Gone.txt": return undefined;
    case "E:\\Docs\\Denied.txt": throw Error("Permission denied");
    default: throw Error("Unexpected known-folder item path");
  }
};
const publicProfileKey="Software\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
const publicFolder="E:\\共有\\Public";
const pidlRegistry: ExecuteRegistry = {
  hasKey(key) {
    verified.push("open:"+key.path);
    if (key.hive!=="HKEY_LOCAL_MACHINE" || key.view!==64 || key.path!==publicProfileKey)
      throw Error("Unexpected folder PIDL registry key");
    return true;
  },
  readValue(_key,name) {
    verified.push("read:"+name);
    if (name!=="Public") throw Error("Unexpected folder PIDL registry value");
    return {type:1,bytes:new Uint8Array(Uint16Array.from((publicFolder+"\0").split(""),c=>c.charCodeAt(0)).buffer)};
  },
};
if (mode === "known-folder-pidl") files.stat = async path => {
  verified.push(path);
  if (path==="C:\\windows" || path===publicFolder) return {kind:"directory"};
  throw Error("Unexpected folder PIDL path");
};
if (mode === "drive-type") files.stat = async (path, fields) => {
  if (!fields?.driveType || !/^[A-Z]:\\$/.test(path)) throw Error("Unexpected metadata request");
  verified.push(path);
  switch (path[0]) {
    case "A": return {kind:"directory",driveType:"removable"};
    case "B": return undefined;
    case "C": return {kind:"directory",driveType:"fixed"};
    case "D": return {kind:"directory",driveType:"network"};
    case "E": return {kind:"directory",driveType:"optical"};
    case "F": return {kind:"directory",driveType:"ramdisk"};
    case "G": return {kind:"directory"};
    case "H": throw Error("Permission denied");
    case "I": return {kind:"file",driveType:"network"};
    case "J": return {kind:"directory",driveType:"unsupported" as never};
    default: throw Error("Unexpected drive");
  }
};
const packageMode = mode === "6" || mode === "bad";
const packageData = packageMode ? {
  packageFullName: "Execute.Fixture_1.0.0.0_x64__abcdefghijkl1",
  packageFamilyName: "Execute.Fixture_abcdefghijkl1",
  executablePath: mode === "bad" ? "C:\\unrelated.exe" : path,
  localFolder: "D:\\PackageData\\测试\\LocalState",
  roamingFolder: "D:\\PackageData\\测试\\RoamingState",
} : undefined;
try {
  const args = extensionSettings ? [mode === "extension-settings" ? "1" : "0"] :
    folderItem ? [mode === "known-folder-item" ? "1" : "0"] :
    folderPidl ? [mode === "known-folder-pidl" ? "1" : "0"] :
    [drive ? (mode === "drive-type" ? "1" : "0") : mode];
  const pending = runExecutable({path, args, packageData}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    signal: new AbortController().signal, fileSystem: files, registry:
      extensionSettings ? (mode === "extension-settings" ? settings : undefined) :
      folderPidl ? (mode === "known-folder-pidl" ? pidlRegistry : undefined) :
      mode === "0" || mode === "known-folder-item-unavailable" || drive ? undefined : registry,
    onShellEvent() {},
  });
  if (packageData) packageData.localFolder = "C:\\ChangedAfterLaunch";
  const code = await pending;
  result.dataset.verified = JSON.stringify(verified);
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
