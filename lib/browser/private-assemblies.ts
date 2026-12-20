import type { ExecuteDllSearch } from "./dll-search";
import type { ExecuteFileSystem } from "./file-system";
import { peResources } from "./pe-resources.ts";

const assemblyNS = "urn:schemas-microsoft-com:asm.v1";
const limit = 1024 * 1024;

function children(node: Element, tag: string) {
  return Array.from(node.children).filter(child =>
    child.namespaceURI === assemblyNS && child.localName === tag);
}

function assembly(data: Uint8Array) {
  if (!data.length || data.length > limit) return;
  const encoding = data[0] === 0xff && data[1] === 0xfe ? "utf-16le" : "utf-8";
  let text;
  try {
    text = new TextDecoder(encoding, { fatal: true }).decode(data).replace(/\0+$/, "");
  } catch {
    return;
  }
  if (/<!DOCTYPE|<!ENTITY/.test(text)) return;
  const root = new DOMParser().parseFromString(text, "application/xml").documentElement;
  if (root.namespaceURI === assemblyNS && root.localName === "assembly" &&
      !root.getElementsByTagName("parsererror").length &&
      root.getAttribute("manifestVersion") === "1.0") return root;
}

// A private assembly and every redirected file must be single local names.
// Never turn a manifest value into a relative path, device or alternate stream.
function leaf(name: string) {
  return /^[a-z0-9_][a-z0-9_.-]{0,239}$/i.test(name) && !name.endsWith(".") &&
    !/^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)/i.test(name);
}

function identity(node: Element, arch: string) {
  const ids = children(node, "assemblyIdentity");
  if (ids.length !== 1) return;
  const id = ids[0];
  const name = id.getAttribute("name") ?? "";
  const version = id.getAttribute("version") ?? "";
  const cpu = id.getAttribute("processorArchitecture")?.toLowerCase();
  const lang = id.getAttribute("language");
  if (id.getAttribute("type") !== "win32" || id.hasAttribute("publicKeyToken") ||
      (cpu && cpu !== "*" && cpu !== arch) || (lang && lang !== "*") ||
      !leaf(name) || !/^\d{1,5}(?:\.\d{1,5}){3}$/.test(version) ||
      version.split(".").some(n => Number(n) > 65535)) return;
  return { name, version };
}

async function exists(fs: ExecuteFileSystem, path: string) {
  if (fs.stat) return (await fs.stat(path))?.kind === "file";
  if (fs.probeRead) return await fs.probeRead(path) !== undefined;
  if (fs.readRange) return await fs.readRange(path, 0, 1) !== undefined;
  return await fs.readFile(path) !== undefined;
}

async function readManifest(fs: ExecuteFileSystem, path: string) {
  if (fs.readRange) {
    const bytes = await fs.readRange(path, 0, limit + 1);
    return bytes && assembly(new Uint8Array(bytes));
  }
  const file = await fs.readFile(path);
  if (file instanceof Blob) {
    if (file.size <= limit) return assembly(new Uint8Array(await file.arrayBuffer()));
  } else if (file) return assembly(file);
}

// Resolve the executable's direct, language-neutral private dependencies.
// Keep the table local to this launch, including children running the same EXE.
export function withPrivateAssemblies(path: string, image: Uint8Array, x86: boolean,
    fs: ExecuteFileSystem, search: ExecuteDllSearch | undefined, signal: AbortSignal): ExecuteDllSearch | undefined {
  const bytes = peResources(image)?.(24, 1, limit); // RT_MANIFEST, CREATEPROCESS_MANIFEST_RESOURCE_ID
  const root = bytes && assembly(bytes);
  if (!root) return search;
  const arch = x86 ? "x86" : "amd64";
  const dependencies = children(root, "dependency")
    .flatMap(d => children(d, "dependentAssembly"))
    .map(d => identity(d, arch)).filter(d => d !== undefined);
  if (!dependencies.length || dependencies.length > 32) return search;

  async function files() {
    const directory = path.slice(0, path.lastIndexOf("\\") + 1);
    const redirects = new Map<string, string>();
    for (const { name, version } of dependencies) {
      for (const prefix of [directory, directory + name + "\\"]) {
        signal.throwIfAborted();
        // A DLL with the assembly name precedes the standalone manifest.
        if (await exists(fs, prefix + name + ".dll")) break;
        signal.throwIfAborted();
        const doc = await readManifest(fs, prefix + name + ".manifest");
        if (!doc) continue;
        const id = identity(doc, arch);
        if (id?.name.toLowerCase() !== name.toLowerCase() || id.version !== version) continue;
        for (const file of children(doc, "file")) {
          const value = file.getAttribute("name") ?? "";
          const key = value.toLowerCase();
          if (leaf(value) && key.endsWith(".dll") && !redirects.has(key)) redirects.set(key, prefix + value);
        }
        break;
      }
    }
    return redirects;
  }

  let pending: ReturnType<typeof files> | undefined;
  return { ...search, async packageCandidates(request) {
    const paths = await search?.packageCandidates?.(request) ?? [];
    if (request.executablePath.toLowerCase() !== path.toLowerCase()) return paths;
    signal.throwIfAborted();
    const redirects = await (pending ??= files());
    signal.throwIfAborted();
    const local = redirects.get(request.name.toLowerCase());
    return local ? [...paths, local] : paths;
  }};
}
