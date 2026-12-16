import type { ExecuteWindowsPackageData } from "./launch-spec";
import type { ExecuteRegistry, RegistryKey } from "./registry";
import type { ExecuteDllSearch } from "./dll-search";

const cache = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModel\\StateRepository\\Cache\\";
const packages = "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages\\";
const machine = (path: string): RegistryKey => ({ hive:"HKEY_LOCAL_MACHINE", view:64, path:cache+path });

/** The classic XAML dispatcher is outside the application's dependency graph.
 * Narrow the machine index to the current user's registered x64 runtimes. */
async function registeredDispatchers(registry: ExecuteRegistry, signal: AbortSignal) {
  if (!registry.enumerateKey || !registry.queryKeyInfo) return [];
  const read = async (key: RegistryKey, name: string) => {
    const value = await registry.readValue(key, name, signal);
    if (value?.type === 1) return new TextDecoder("utf-16le").decode(value.bytes).replace(/\0+$/, "");
  };
  const index = machine("PackageFamily\\Index\\PackageFamilyName\\Microsoft.WindowsAppRuntime.2_8wekyb3d8bbwe");
  const family = (await registry.enumerateKey(index, 0, signal))?.name;
  if (!family || !/^[0-9a-f]+$/i.test(family)) return [];
  const versions = machine("Package\\Index\\PackageFamily\\" + family);
  const count = (await registry.queryKeyInfo(versions, signal))?.subkeyCount;
  if (!count || count > 128) return [];
  const roots = await Promise.all(Array.from({length:count}, async (_, i) => {
    const id = (await registry.enumerateKey!(versions, i, signal))?.name;
    if (!id || !/^[0-9a-f]+$/i.test(id)) return;
    const name = await read(machine("Package\\Data\\" + id), "PackageFullName");
    const match = name?.match(/^Microsoft\.WindowsAppRuntime\.2_(\d+\.\d+\.\d+\.\d+)_x64__8wekyb3d8bbwe$/i);
    if (!match || !name) return;
    const path = await read({hive:"HKEY_CURRENT_USER", view:64, path:packages+name}, "PackageRootFolder");
    if (!path || !/^[a-z]:\\[^:<>?*"|\0]+$/i.test(path) ||
        !path.toLowerCase().endsWith("\\" + name.toLowerCase()) || /\\\.{1,2}\\/.test(path)) return;
    return {path, version:match[1].split(".").map(Number)};
  }));
  // Prefer standalone dispatchers. Newer releases additionally need FrameworkUdk.
  const ordered = roots.filter(root => root !== undefined).sort(({version:a},{version:b}) =>
    Number(b[1]<6)-Number(a[1]<6) || b[0]-a[0] || b[1]-a[1] || b[2]-a[2] || b[3]-a[3]);
  return ordered.map(({path}) => path);
}

/** Use a package's own App SDK first. A package without a declared runtime
 * may use the system XAML stack. Only resolve the account's dispatcher when
 * that process actually requests a bridge dependency. */
export function withAppSdkDispatcher(
  pkg: ExecuteWindowsPackageData | undefined, registry: ExecuteRegistry | undefined,
  search: ExecuteDllSearch | undefined, signal: AbortSignal,
): ExecuteDllSearch | undefined {
  if (!pkg || search?.useAppSdkDispatcher) return search;
  if (pkg.packageDirectories?.some(entry => /^Microsoft\.WindowsAppRuntime\./i.test(entry.fullName)))
    return { ...search, useAppSdkDispatcher: true };
  if (!registry?.enumerateKey || !registry.queryKeyInfo) return search;

  let roots: Promise<string[]> | undefined;
  return { ...search, useAppSdkDispatcher: true, async packageCandidates(request) {
    const paths = await search?.packageCandidates?.(request) ?? [];
    if ((request.name !== "coremessagingxp.dll" && request.name !== "microsoft.internal.frameworkudk.dll") ||
        request.executablePath.toLowerCase() !== pkg.executablePath.toLowerCase()) return paths;
    signal.throwIfAborted();
    const registered = await (roots ??= registeredDispatchers(registry, signal));
    return [...paths, ...registered.map(path => path + "\\" + request.name)];
  }};
}
