import { readBytes, type ExecuteFileSystem } from "./file-system.js";
import { prepareLaunch, type ExecuteWindowsPackageData } from "./launch-spec";
import { packageFolders } from "./package-folders";
import type { ExecuteRegistry } from "./registry";
import { stageRegisteredClasses } from "../wine/winrt/package-classes.mjs";

const foundation = "http://schemas.microsoft.com/appx/manifest/foundation/windows10";

/** Use only with an ordered, registered Windows package graph from the host.
 * Never infer package membership from an arbitrary executable's directory.
 * Supply the same account's registry to discover its existing package stores. */
export async function readRegisteredPackage(
  fs: ExecuteFileSystem, executablePath: string, packageFullName: string, searchPaths: readonly string[],
  account?: { registry: ExecuteRegistry; signal: AbortSignal },
): Promise<ExecuteWindowsPackageData> {
  if (!searchPaths.length || searchPaths.length > 129) throw Error("Invalid package search paths.");
  const directories = searchPaths.map(root => {
    const path = root.replace(/\\+$/, "");
    return { path, fullName: path.slice(path.lastIndexOf("\\") + 1) };
  });
  const owner = directories.find(entry => entry.fullName.toLowerCase() === packageFullName.toLowerCase());
  if (!owner) throw Error("Registered package root missing for " + packageFullName);
  const [name,,,,publisherId] = owner.fullName.split("_");
  const packageFamilyName = name + "_" + publisherId;
  const pkg = prepareLaunch({ path: executablePath, packageData: {
    executablePath, packageFamilyName, packageFullName: owner.fullName, packageDirectories: directories,
  }}).packageData!;
  const ordered = [owner, ...directories.filter(entry => entry !== owner)];
  let applicationUserModelId: string | undefined;
  const sources = await Promise.all(ordered.map(async ({path,fullName}, priority) => {
    const bytes = await readBytes(fs, path + "\\AppxManifest.xml");
    if (!bytes || bytes.length > 8 * 1024 * 1024) throw Error("Cannot read package manifest for " + fullName);
    const manifestText = new TextDecoder("utf-8", {fatal:true}).decode(bytes);
    if (/<!DOCTYPE|<!ENTITY/.test(manifestText)) throw Error("Invalid package manifest for " + fullName);
    const root = new DOMParser().parseFromString(manifestText, "application/xml").documentElement;
    const children = (tag: string) => Array.from(root.children).filter(
      node => node.namespaceURI === foundation && node.localName === tag);
    const publisher = children("Identity")[0]?.getAttribute("Publisher");
    if (!publisher) throw Error("Package publisher missing for " + fullName);
    if (!priority) {
      const apps = Array.from(children("Applications")[0]?.children ?? []).filter(node =>
        node.namespaceURI === foundation && node.localName === "Application" &&
        (path + "\\" + node.getAttribute("Executable")?.replaceAll("/", "\\")).toLowerCase() === executablePath.toLowerCase());
      const id = apps.length === 1 && apps[0].getAttribute("Id");
      if (id) applicationUserModelId = packageFamilyName + "!" + id;
    }
    const property = (tag: string) => children("Properties")[0]?.getElementsByTagNameNS(foundation, tag)[0]?.textContent === "true";
    return { packageFullName: fullName, packageRoot: path, publisher, priority, manifestText,
      flags: property("ResourcePackage") ? 2 : (priority ? 0x20 : 0x10) | (property("Framework") ? 1 : 0), readable: [] };
  }));
  const checked = new Map<string, Promise<boolean>>();
  const classes = stageRegisteredClasses(owner.fullName, executablePath, sources.filter(source => !(source.flags & 2)), path => {
    let result = checked.get(path);
    if (!result) {
      result = (async () => (fs.probeRead ? await fs.probeRead(path) : await fs.readFile(path)) !== undefined)();
      checked.set(path, result);
    }
    return result;
  });
  const [catalog, folders] = await Promise.all([classes,
    account && packageFolders(fs, pkg.packageFamilyName, account.registry, account.signal),
  ]);
  return { ...pkg, ...folders, applicationUserModelId, packagePublisher: sources[0].publisher, winrtCatalog: catalog.bytes,
    packageDirectories: sources.map(({packageFullName:fullName,packageRoot:path,publisher,flags}) =>
      ({fullName,path,publisher,flags})) };
}
