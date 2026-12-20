import { runExecutable } from "../browser/launch";
import type { DllSearchRequest, ExecuteDllSearch } from "../browser/dll-search";
import { memoryFileSystem } from "../browser/file-system";
import { readFolderFile } from "../../src/folder-storage";

const query = new URLSearchParams(location.search);
const search = query.get("search");
const privateAssembly = search?.startsWith("private");
const bundled = query.get("bundled");
const stack = query.get("stack");
const shared = query.get("shared");
const apiSet = query.get("apiSet");
const schemaMode = query.get("schema");
const apiOverride = schemaMode ? "override-" : "";
const executable = stack ? (stack === "worker" ? "worker-loader-stack.exe" :
  stack === "guard" ? "main-stack-guard.exe" : "main-stack.exe")
  : shared ? (shared === "write" ? "shared-user-data-write.exe" : "shared-user-data.exe")
  : bundled ? (bundled === "default-user" ? "gui-basics.exe" : "dll-precedence.exe")
  : apiSet ? `api-set-${apiOverride}${apiSet}.exe`
  : privateAssembly ? "private-assembly.exe"
  : search ? "dll-search.exe"
  : query.has("dll") ? "delay-host.exe"
  : query.has("crt") ? "delay-import-crt.exe" : "delay-import.exe";
const path = (bundled === "root" ? "C:\\" : "C:\\apps\\") + executable;
const mode = query.has("skip") ? "n" : query.has("hook") ? "h" : "";
const files = memoryFileSystem();
files.writeFile(path, await fetch("./" + executable).then(response => response.blob()));
if (stack === "worker") {
  const leaf = await fetch("./worker-loader-stack.dll").then(response => response.blob());
  // The same image becomes a distinct load at each path in the attach chain.
  for (let index = 0; index < 40; ++index)
    files.writeFile("C:\\apps\\leaf" + String(index).padStart(2, "0") + ".dll", leaf);
}
if (query.has("dll") || search) {
  const name = "delay-parent.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
if (!apiSet && !mode && !bundled && !stack && !shared) {
  const name = "delay-target.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
const systemKernelbase = "C:\\windows\\system32\\kernelbase.dll";
if (bundled === "override" || bundled === "root") {
  files.writeFile(bundled === "root" ? "C:\\kernelbase.dll" : systemKernelbase,
    await fetch("./combase-fixture.dll").then(response => response.blob()));
}
if (bundled === "invalid") files.writeFile(systemKernelbase, new Uint8Array([1, 2, 3]));
const lookedUp: string[] = [];
const requested: DllSearchRequest[] = [];
let dllSearch: ExecuteDllSearch | undefined;
let apiSetSchema: Uint8Array | undefined;
if (bundled) {
  const legacy = ["override", "root", "invalid", "error"].includes(bundled);
  dllSearch = {
    filesystemFirst: legacy ? ["KERNELBASE.DLL"]
      : bundled.startsWith("linked") ? ["kernel32.dll"] : undefined,
    packageCandidates(request) {
      requested.push(request);
      if (bundled.startsWith("default-")) throw new Error("bundled modules must bypass the package hook");
      return [];
    },
  };
}
if (bundled === "default-shadow")
  files.writeFile(systemKernelbase, await fetch("./combase-fixture.dll").then(r => r.blob()));
if (apiSet) {
  files.writeFile("C:\\apps\\api-set-forward.dll",
    await fetch(schemaMode ? "./schema-forwarder-fixture.dll" : "./api-set-forward.dll").then(r => r.blob()));
  files.writeFile("C:\\package\\combase.dll",
    await fetch("./combase-fixture.dll").then(r => r.blob()));
  if (schemaMode) {
    const defaultDll = await fetch("./combase-fixture.dll").then(r => r.blob());
    for (const name of ["schema-default.dll", "ext-ms-execute-empty-l1-1-0.dll", "ext-ms-onecore-appchromeapi-l1-1-0.dll"])
      files.writeFile("C:\\package\\" + name, defaultDll);
    for (const name of ["schema-importer.dll", "schema-forward.dll"])
      files.writeFile("C:\\package\\" + name, await fetch("./" + name).then(r => r.blob()));
    if (apiSet === "child") {
      const name = "api-set-override-eager.exe";
      files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(r => r.blob()));
    }
    apiSetSchema = new Uint8Array(await fetch("./api-set-override.bin").then(r => r.arrayBuffer()));
    if (schemaMode === "invalid") new DataView(apiSetSchema.buffer).setUint32(20, 1, true);
  }
  dllSearch = {
    filesystemFirst: ["combase.dll"],
    packageCandidates(request) {
      requested.push(request);
      return ["C:\\package\\" + request.name];
    },
  };
}
if (search) {
  const parent = await fetch("./delay-parent.dll").then(r => r.blob());
  const regular = await fetch("./delay-target.dll").then(r => r.blob());
  const packaged = await fetch("./package-target.dll").then(r => r.blob());
  files.writeFile("C:\\apps\\dynamic-target.dll", regular);
  files.writeFile("C:\\explicit\\dynamic-target.dll", regular);
  files.writeFile("C:\\package\\delay-parent.dll", parent);
  files.writeFile("C:\\package\\delay-target.dll", packaged);
  files.writeFile("C:\\package\\dynamic-target.dll", packaged);
  for (const [folder, value] of [["cwd", 67], ["apps", 65], ["package", 80]] as const) {
    files.writeFile("C:\\" + folder + "\\neighbor.dat", new Uint8Array([value]));
  }
  if (privateAssembly) {
    const subdir = "C:\\apps\\1.2.3.4\\";
    const version = search === "private-mismatch" ? "2.0.0.0" : "1.2.3.4";
    const manifest = `<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
      <assemblyIdentity type="win32" name="1.2.3.4" version="${version}" processorArchitecture="amd64"/>
      <file name="delay-parent.dll"/>
      <file name="Delay-Target.DLL"/>
      <file name="..\\dynamic-target.dll"/>
    </assembly>`;
    files.writeFile(subdir + "1.2.3.4.manifest", new Blob([manifest]));
    files.writeFile(subdir + "delay-parent.dll", parent);
    files.writeFile(subdir + "delay-target.dll", packaged);
    // Presence in the assembly directory does not declare a redirect.
    files.writeFile(subdir + "dynamic-target.dll", packaged);
    if (search === "private-shadow") files.writeFile("C:\\apps\\1.2.3.4.dll", regular);
  } else if (search !== "none") {
    dllSearch = {
      async packageCandidates(request) {
        requested.push(request);
        return ["C:\\missing", search === "precedence" ? "C:\\package" : "C:\\unused"]
          .map(root => root + "\\" + request.name);
      },
    };
  }
}
let linkedLookups = 0;
const linkedDirectory = {
  async getFileHandle(name: string) {
    if (name.toLowerCase() === "kernel32.dll") {
      linkedLookups++;
      throw new TypeError("Name is not allowed.");
    }
    const file = files.readFile("C:\\apps\\" + name);
    if (file instanceof Blob) return { async getFile() { return file; } };
    throw new DOMException("File not found.", "NotFoundError");
  },
  async *keys() {
    yield executable;
    if (bundled === "linked-blocked") yield "KERNEL32.DLL";
  },
} as unknown as FileSystemDirectoryHandle;
let reads = 0;
const fileSystem = {
  readFile(path: string) {
    if (search || apiSet || bundled) lookedUp.push(path.toLowerCase());
    if ((bundled === "default-denied" || bundled === "default-user") && /[.]dll$/i.test(path))
      throw new Error("bundled modules must bypass guest DLL reads");
    if (bundled?.startsWith("linked") && path.toLowerCase().startsWith("c:\\apps\\"))
      return readFolderFile(linkedDirectory, path.slice("C:\\apps\\".length));
    if (bundled === "error" && path.toLowerCase() === systemKernelbase.toLowerCase())
      throw new Error("fixture read denied");
    if (path.toLowerCase().endsWith("\\delay-target.dll")) ++reads;
    return files.readFile(path);
  },
};
let output = "";
const decoder = new TextDecoder();
const result = document.querySelector<HTMLOutputElement>("#result")!;
try {
  const code = await runExecutable({ path, args: mode ? [mode] : [], cwd: search ? "C:\\cwd" : undefined }, {
    display: document.querySelector<HTMLElement>("#desktop")!,
    assetsURL: "../assets/",
    fileSystem,
    dllSearch,
    apiSetSchema,
    signal: new AbortController().signal,
    onShellEvent() {},
    onOutput(chunk) { output += decoder.decode(chunk, { stream: true }); },
  });
  result.value = JSON.stringify(search || apiSet || bundled ? { code, output, requested, lookedUp, linkedLookups } : { code, reads, output });
} catch (error) {
  result.value = String(error);
}
