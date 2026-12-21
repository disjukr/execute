import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import type { ExecuteRegistry } from "../browser/registry";
import { runExecutable } from "../browser/launch";

const mode = new URLSearchParams(location.search).get("mode") ?? "1";
const zones = mode === "security-zone";
const drive = mode === "drive-type" || mode === "drive-type-unavailable";
const extensionSettings = mode === "extension-settings" || mode === "extension-settings-unavailable";
const folderItem = mode === "known-folder-item" || mode === "known-folder-item-unavailable";
const folderPidl = mode === "known-folder-pidl" || mode === "known-folder-pidl-unavailable";
const cloneSpecial = mode === "clone-special" || mode === "clone-special-unavailable";
const browse = mode === "desktop-browse" || mode === "desktop-browse32";
const desktopProgram = mode === "desktop-browse32" ? "shell-desktop-folder32.exe" : "shell-desktop-folder.exe";
const desktopFolder = browse || mode === "desktop-folder" || mode === "desktop-folder-unavailable";
const filename = zones ? "urlmon-security.exe" : desktopFolder ? desktopProgram : cloneSpecial ? "shell-clone-special.exe" : drive ? "shell-drive-type.exe" : extensionSettings ? "shell-settings.exe" :
  folderItem ? "shell-known-folder-item.exe" : folderPidl ? "shell-known-folder-pidl.exe" : "shell-known-folders.exe";
const path = "C:\\" + filename;
const result = document.querySelector<HTMLElement>("#result")!;
const verified: string[] = [];
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./" + filename).then(response => response.blob()),
});
const userFolders = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
if (browse) {
  files.writeFile!("D:\\資料\\메모.txt",new Uint8Array([42]));
  files.setFileTimes!("D:\\資料\\메모.txt",{
    creationTime:0x01dbf032abcdeabcn,lastAccessTime:0x01dbf04322334455n,lastWriteTime:0x01dbf065beef7654n,
  });
  files.createDirectory!("D:\\資料\\Subfolder");
} else delete files.stat; // Each mode supplies only the provider capabilities under test.
const profile = "D:\\Profiles\\测试";
const cloneRoot="E:\\Workspaces\\共有\\";
const cloneRegistry: ExecuteRegistry = {
  hasKey(key) {
    if (key.path==="Volatile Environment") return false;
    if (key.hive!=="HKEY_CURRENT_USER" || key.path!==userFolders) throw Error("Unexpected CSIDL key");
    return true;
  },
  readValue(_key,name) {
    const paths = new Map([["AppData","Roaming"],["My Music","Missing"],["My Video","Denied"],["My Pictures","NotDirectory"]]);
    const suffix=paths.get(name);
    if (!suffix) throw Error("Unexpected CSIDL value");
    return {type:1,bytes:new Uint8Array(Uint16Array.from((cloneRoot+suffix+"\0").split(""),
      c=>c.charCodeAt(0)).buffer)};
  },
  writeValue() { verified.push("registry-write"); throw Error("CSIDL must not write"); },
};
if (mode === "clone-special") {
  const allocator = await fetch("./shell-allocator.dll").then(response=>response.blob());
  const read = files.readFile;
  files.readFile = path => path.toLowerCase()==="c:\\combase.dll" ? allocator : read(path);
  files.writeFile = () => { verified.push("filesystem-write"); throw Error("CSIDL must not write"); };
  files.stat = async path => {
    verified.push(path);
    if (path===cloneRoot+"Roaming") return {kind:"directory"};
    if (path===cloneRoot+"Denied") throw Error("Permission denied");
    if (path===cloneRoot+"NotDirectory") return {kind:"file"};
    if (path!==cloneRoot+"Missing") throw Error("Unexpected CSIDL path");
  };
}
const desktopFolderPath="E:\\Workspace\\Desktop";
const desktopFolderRegistry: ExecuteRegistry={
  hasKey(key) {
    if (key.path==="Volatile Environment") return false;
    if (key.path!==userFolders || key.hive!=="HKEY_CURRENT_USER") throw Error("Unexpected Desktop registry lookup");
    return true;
  },
  readValue(_key,name) {
    if (name!=="Desktop") throw Error("Unexpected Desktop registry value");
    return {type:1,bytes:new Uint8Array(Uint16Array.from((desktopFolderPath+"\0").split(""),
      char=>char.charCodeAt(0)).buffer)};
  },
  writeValue() { verified.push("registry-write"); throw Error("Desktop shell must not write"); },
};
if (mode==="desktop-folder") {
  const allocator=await fetch("./shell-parent-array-allocator.dll").then(response=>response.blob());
  const read=files.readFile;
  files.readFile=path=>path.toLowerCase()==="c:\\combase.dll" ? allocator : read(path);
  files.writeFile=()=>{verified.push("filesystem-write");throw Error("Desktop shell must not write");};
  files.stat=async path=>{
    verified.push(path);
    if ([desktopFolderPath,desktopFolderPath+"\\資料","C:\\Guest\\Projects"].includes(path)) return {kind:"directory"};
    if (path==="C:\\Guest\\Test.txt") return {kind:"file"};
    if (path!=="C:\\Guest\\Missing") throw Error("Unexpected Desktop stat");
  };
}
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
    if (key.path==="Volatile Environment") return false;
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
    if (key.path==="Volatile Environment") return false;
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
  const denied=path===publicFolder && verified.includes(path);
  verified.push(path);
  if (denied) throw Error("Permission denied");
  if (path==="C:\\windows" || path===publicFolder) return {kind:"directory"};
  throw Error("Unexpected folder PIDL path");
};
if (zones) files.stat = async (path, fields) => {
  verified.push(path);
  if (fields?.driveType) {
    if (path==="C:\\") return {kind:"directory",driveType:"fixed"};
    if (path==="D:\\") return {kind:"directory",driveType:"network"};
    return {kind:"directory"};
  }
  if (!fields?.securityZone) throw Error("Expected file zone request");
  switch (path) {
    case "C:\\Program Files\\Test.dll": return {kind:"file",securityZone:0};
    case "C:\\Download.dll": return {kind:"file",securityZone:3};
    case "C:\\Unknown": return {kind:"file"};
    case "C:\\Denied": throw Error("Permission denied");
    case "C:\\Bogus": return {kind:"file",securityZone:99 as never};
    case "C:\\Folder": return {kind:"directory",securityZone:0};
    default: throw Error("Unexpected file zone request");
  }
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
  const args = desktopFolder ? [browse ? "2" : mode === "desktop-folder" ? "1" : "0"] :
    cloneSpecial ? [mode === "clone-special" ? "2" : "0"] :
    extensionSettings ? [mode === "extension-settings" ? "1" : "0"] :
    folderItem ? [mode === "known-folder-item" ? "1" : "0"] :
    folderPidl ? [mode === "known-folder-pidl" ? "1" : "0"] :
    [drive ? (mode === "drive-type" ? "1" : "0") : mode];
  const pending = runExecutable({path, args, packageData}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    dllSearch: mode === "clone-special" || mode === "desktop-folder"
      ? { filesystemFirst: ["combase.dll"] } : undefined,
    // Keep the registry trace specific to shell folder and extension lookups.
    locale: "ja_JP",
    signal: new AbortController().signal, fileSystem: files, registry:
      desktopFolder ? (mode === "desktop-folder" ? desktopFolderRegistry : undefined) :
      cloneSpecial ? (mode === "clone-special" ? cloneRegistry : undefined) :
      extensionSettings ? (mode === "extension-settings" ? settings : undefined) :
      folderPidl ? (mode === "known-folder-pidl" ? pidlRegistry : undefined) :
      mode === "0" || mode === "known-folder-item-unavailable" || drive || zones ? undefined : registry,
    onShellEvent() {},
  });
  if (packageData) packageData.localFolder = "C:\\ChangedAfterLaunch";
  const code = await pending;
  result.dataset.verified = JSON.stringify(verified);
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
