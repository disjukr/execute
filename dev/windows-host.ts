import { spawn } from "node:child_process";
import { createHash, randomBytes, timingSafeEqual } from "node:crypto";
import { createReadStream, createWriteStream } from "node:fs";
import { link, lstat, mkdir, mkdtemp, open, readdir, readFile, realpath, rename, stat, statfs, unlink } from "node:fs/promises";
import type { IncomingMessage, ServerResponse } from "node:http";
import { join, win32 } from "node:path";
import { createInterface } from "node:readline";
import { pipeline } from "node:stream/promises";
import type { Plugin } from "vite";
import type { ExecuteWindowsPackageData } from "../lib/browser/launch-spec.ts";
import { prepareApiSetSchema } from "../lib/browser/api-set-schema.js";
import { wineGuiDllName, wineGuiDlls } from "./windows-host-wine.ts";

const endpoint = "/__execute_windows_host";
const hives = new Map([
  ["HKEY_CLASSES_ROOT", "ClassesRoot"], ["HKEY_CURRENT_USER", "CurrentUser"],
  ["HKEY_LOCAL_MACHINE", "LocalMachine"], ["HKEY_USERS", "Users"],
  ["HKEY_CURRENT_CONFIG", "CurrentConfig"],
]);

class HttpError extends Error {
  readonly status: number;
  constructor(status: number, message: string) {
    super(message);
    this.status = status;
  }
}

export function drivePath(input: unknown): string {
  if (typeof input !== "string") throw new HttpError(400, "Expected a Windows drive path");
  const path = input.replaceAll("/", "\\");
  if (!/^[a-z]:\\/i.test(path) || /[\x00-\x1f:*?"<>|]/.test(path.slice(2)) ||
      path.slice(3).split("\\").some((part) =>
        /[. ]$/.test(part) || /^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[. ]|$)/i.test(part)))
    throw new HttpError(400, "Expected an absolute local drive path, without device names or streams");
  return win32.normalize(path);
}

function keyText(value: unknown) {
  if (typeof value !== "string" || value.length > 16383 || value.includes("\0"))
    throw new HttpError(400, "Invalid registry name");
  return value;
}

export function registryPathInRoot(path: string, root: string) {
  if (!path || path.split("\\").some(part => !part || part === "." || part === "..")) return false;
  const key = path.toLowerCase(), ancestor = root.toLowerCase();
  return key === ancestor || key.startsWith(ancestor + "\\");
}

async function json(req: IncomingMessage, limit = 65536): Promise<Record<string, unknown>> {
  const chunks: Buffer[] = [];
  let length = 0;
  for await (const chunk of req) {
    if ((length += chunk.byteLength) > limit) throw new HttpError(413, "Request metadata is too large");
    chunks.push(chunk);
  }
  try {
    const value: unknown = JSON.parse(Buffer.concat(chunks).toString("utf8"));
    if (value && typeof value === "object" && !Array.isArray(value)) return value as Record<string, unknown>;
  } catch { /* malformed input */ }
  throw new HttpError(400, "Expected a JSON object");
}

type Pending = { resolve: (value: unknown) => void; reject: (error: Error) => void; timer: NodeJS.Timeout };
function windowsHelper(script: string, systemRoot: string) {
  let child: ReturnType<typeof start> | undefined;
  let requestId = 0;
  const pending = new Map<number, Pending>();
  function stop(error: Error) {
    const current = child;
    child = undefined;
    current?.kill();
    for (const request of pending.values()) {
      clearTimeout(request.timer);
      request.reject(error);
    }
    pending.clear();
  }
  function start() {
    const program = win32.join(systemRoot, "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
    // Keep the command line fixed-size. The first stdin line is the local
    // helper source, followed by newline-delimited requests on the same pipe.
    const bootstrap = "[Console]::InputEncoding=[Text.UTF8Encoding]::new($false);"+
      "([scriptblock]::Create([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String([Console]::ReadLine())))).Invoke()";
    const process = spawn(program, ["-NoLogo", "-NoProfile", "-NonInteractive", "-EncodedCommand",
      Buffer.from(bootstrap, "utf16le").toString("base64")], { windowsHide: true, stdio: ["pipe", "pipe", "pipe"] });
    const failure = () => {
      if (child === process) stop(new Error("Windows host helper stopped"));
    };
    process.once("error", failure);
    process.once("exit", failure);
    process.stdin.on("error", failure);
    process.stderr.resume();
    createInterface({ input: process.stdout }).on("line", (line) => {
      if (child !== process) return;
      try {
        const reply = JSON.parse(line) as { id: number; error?: string; value?: unknown };
        const request = pending.get(reply.id);
        if (!request) return;
        pending.delete(reply.id);
        clearTimeout(request.timer);
        if (reply.error) request.reject(new Error(reply.error));
        else request.resolve(reply.value);
      } catch { stop(new Error("Invalid Windows host helper reply")); }
    });
    process.stdin.write(Buffer.from(script,"utf8").toString("base64")+"\n","ascii");
    return process;
  }
  return {
    request(message: object) {
      const io = child ??= start();
      return new Promise<unknown>((resolve, reject) => {
        const id = ++requestId;
        const timer = setTimeout(() => stop(new Error("Windows host helper timed out")), 15000);
        pending.set(id, { resolve, reject, timer });
        io.stdin.write(JSON.stringify({ ...message, id }) + "\n", "utf8");
      });
    },
    close: () => stop(new Error("Windows host server closed")),
  };
}

// Route contracts to their guest implementations in KernelBase, GDI32 and Shell32.
// Preserve explicit DLL paths and importer-specific entries.
export function guestApiSet(schema: Buffer) {
  let bytes = Buffer.from(prepareApiSetSchema(schema));
  const u32 = (offset: number) => bytes.readUInt32LE(offset);
  const text = (field: number) => bytes.toString("utf16le", u32(field), u32(field) + u32(field + 4));
  for (let i = 0; i < u32(12); ++i) {
    const entry = u32(16) + i * 24;
    if (!u32(entry + 20)) continue;
    const contract = text(entry + 4).toLowerCase();
    const target = u32(entry + 16) + 12;
    const provider = text(target).toLowerCase();
    let replacement: string;
    if (/^api-ms-win-appmodel-runtime-l1-1-\d+$/.test(contract) && provider === "kernel.appcore.dll")
      replacement = "kernelbase.dll";
    else if (contract === "ext-ms-win-gdi-internal-uap-init-l1-1-0" && provider === "gdi32full.dll")
      replacement = "gdi32.dll";
    else if (/^ext-ms-win-shell32-shellfolders-l1-1-\d+$/.test(contract) && provider === "windows.storage.dll")
      replacement = "shell32.dll";
    else continue;
    // Both the value table and the target string may be shared.
    const host = Buffer.from(replacement, "utf16le");
    const offset = (bytes.length + 3) & ~3;
    const values = Buffer.from(bytes.subarray(target - 12, target - 12 + u32(entry + 20) * 20));
    values.writeUInt32LE(offset + values.length, 12);
    values.writeUInt32LE(host.length, 16);
    bytes.writeUInt32LE(offset, entry + 16);
    bytes.writeUInt32LE(offset + values.length + host.length, 4);
    bytes = Buffer.concat([bytes, Buffer.alloc(offset - bytes.length), values, host]);
  }
  return bytes;
}

export function extractApiSet(image: Buffer) {
  function u16(offset: number) { return image.readUInt16LE(offset); }
  function u32(offset: number) { return image.readUInt32LE(offset); }
  const pe = u32(0x3c);
  if (u16(0) !== 0x5a4d || u32(pe) !== 0x4550) throw Error("Invalid Windows API set PE");
  let offset = pe + 24 + u16(pe + 20);
  for (let i = 0; i < u16(pe + 6); i++, offset += 40) {
    if (image.toString("ascii", offset, offset + 8).replace(/\0+$/, "") !== ".apiset") continue;
    const raw = u32(offset + 20), rawSize = u32(offset + 16);
    const size = u32(raw + 4);
    if (u32(raw) !== 6 || size < 28 || size > rawSize || raw + size > image.length)
      throw Error("Invalid Windows API set namespace");
    return image.subarray(raw, raw + size);
  }
  throw Error("No .apiset section in Windows API set PE");
}

export function authorized(req: IncomingMessage, token: Buffer) {
  const host = req.headers.host;
  const from = req.headers.origin;
  if (req.socket.remoteAddress !== "127.0.0.1" ||
      typeof host !== "string" || !/^127\.0\.0\.1:[0-9]+$/.test(host) ||
      from !== "http://" + host || req.method !== "POST") return false;
  const auth = Buffer.from(req.headers.authorization ?? "");
  return auth.length === token.length && timingSafeEqual(auth, token);
}

export function windowsHostPlugin(): Plugin {
  return {
    name: "execute-local-windows-host",
    apply: (_, env) => env.command === "serve" && !env.isPreview && env.mode === "windows-host",
    async configureServer(server) {
      if (process.platform !== "win32") throw Error("The Execute Windows host test must run on Windows");
      if (server.config.server.host !== "127.0.0.1" || server.config.server.https)
        throw Error("The Windows host test must bind to http://127.0.0.1");
      const systemRoot = drivePath(process.env.SystemRoot);
      const writeRoot = process.env.EXECUTE_WINDOWS_WRITE_ROOT
        ? await realpath(drivePath(process.env.EXECUTE_WINDOWS_WRITE_ROOT)) : undefined;
      const packageDataFolders = new Map<string, Promise<{ localFolder: string; roamingFolder: string; temporaryFolder: string }>>();
      if (writeRoot && (!(await stat(writeRoot)).isDirectory() || win32.parse(writeRoot).root === writeRoot))
        throw Error("EXECUTE_WINDOWS_WRITE_ROOT must be a non-root test directory");
      // Keep command history and package settings in the scratch profile.
      // Both registry values are overlaid only for this guest.
      const roaming = writeRoot && process.env.EXECUTE_WINDOWS_PRIVATE_ROAMING === "1"
        ? await mkdtemp(win32.join(writeRoot,"roaming-")) : undefined;
      const local = roaming && writeRoot ? await mkdtemp(win32.join(writeRoot, "local-")) : undefined;
      const registryRoot = process.env.EXECUTE_WINDOWS_REGISTRY_WRITE_ROOT;
      if (registryRoot !== undefined &&
          (!/^Software\\.+/i.test(keyText(registryRoot)) || !registryPathInRoot(registryRoot, registryRoot)))
        throw Error("EXECUTE_WINDOWS_REGISTRY_WRITE_ROOT must be a subkey of HKEY_CURRENT_USER\\Software");
      const wineGui = new Map<string, { bytes: Buffer; sha256: string }>();
      if (process.env.EXECUTE_WINDOWS_WINE_GUI_DIR) {
        const directory = drivePath(process.env.EXECUTE_WINDOWS_WINE_GUI_DIR);
        for (const name of wineGuiDlls) {
          const bytes = await readFile(win32.join(directory, name));
          if (bytes.length < 64 || bytes.toString("ascii", 0, 2) !== "MZ")
            throw Error("Expected a Wine PE image: " + name);
          wineGui.set(name, { bytes, sha256: createHash("sha256").update(bytes).digest("hex") });
        }
      }
      const script = await readFile(join(server.config.root, "dev", "windows-host.ps1"), "utf8");
      const helper = windowsHelper(script, systemRoot);
      const apiSet = guestApiSet(extractApiSet(await readFile(win32.join(systemRoot, "System32", "apisetschema.dll"))));
      const secret = randomBytes(32).toString("base64url");
      const token = Buffer.from("Bearer " + secret);
      const http = server.httpServer;
      if (!http) throw Error("The Windows host test needs Vite's loopback HTTP server");
      http.once("close", helper.close);
      http.once("listening", () => {
        const address = http.address();
        if (address && typeof address === "object")
          console.log(`Windows host test: http://127.0.0.1:${address.port}/dev/windows-host.html#${secret}`);
      });
      async function route(req: IncomingMessage, res: ServerResponse, url: URL) {
        const operation = url.pathname.slice(endpoint.length + 1);
        if (!authorized(req, token)) throw new HttpError(403, "Not authorized for Windows host tests");
        async function writablePath(path: string) {
          if (!writeRoot) throw new HttpError(403, "File writes are not enabled");
          const parent = await realpath(win32.dirname(path));
          const rel = win32.relative(writeRoot, parent);
          if (rel === ".." || rel.startsWith("..\\") || win32.isAbsolute(rel))
            throw new HttpError(403, "File writes are restricted to the configured test directory");
          return win32.join(parent, win32.basename(path));
        }
        if (operation === "move" || operation === "delete") {
          const request = await json(req);
          const source = await writablePath(drivePath(request.source));
          const destination = operation === "move" ? await writablePath(drivePath(request.destination)) : undefined;
          const outcome = await (async () => {
            const file = await lstat(source);
            if (!file.isFile()) return "denied";
            if (!destination) {
              await unlink(source);
              return "deleted";
            }
            if (request.replaceExisting !== true) {
              // A new link fails atomically if another entry already exists.
              await link(source, destination);
              try { await unlink(source); }
              catch (error) {
                await unlink(destination).catch(() => {});
                throw error;
              }
            } else await rename(source, destination);
            return "moved";
          })().catch((error: NodeJS.ErrnoException) => {
            if (error.code === "EEXIST") return "exists";
            if (error.code === "EXDEV") return "notSameDevice";
            if (error.code === "ENOENT") return "missing";
            if (error.code === "EPERM" || error.code === "EACCES") return "denied";
            throw error;
          });
          res.setHeader("Content-Type", "application/json");
          res.end(JSON.stringify(outcome));
          return;
        }
        if (operation === "read" || operation === "write" || operation === "mkdir") {
          const path = drivePath(url.searchParams.get("path"));
          if (operation === "read") {
            if (!(await stat(path)).isFile()) throw new HttpError(404, "File not found");
            if (url.searchParams.get("probe") === "1") {
              const handle = await open(path, "r");
              try {
                res.end(String((await handle.stat()).size));
              } finally {
                await handle.close();
              }
              return;
            }
            res.setHeader("Content-Type", "application/octet-stream");
            const range = url.searchParams.get("offset");
            if (range !== null) {
              const start = Number(range), count = Number(url.searchParams.get("count"));
              if (!Number.isSafeInteger(start) || start < 0 || count !== (count >>> 0) || !Number.isSafeInteger(start + count))
                throw new HttpError(400, "Invalid read range");
              if (!count) return res.end();
              return pipeline(createReadStream(path, {start, end: start + count - 1, highWaterMark: 512 * 1024}), res);
            }
            return pipeline(createReadStream(path, {highWaterMark: 512 * 1024}), res);
          }
          const target = await writablePath(path);
          const parent = win32.dirname(target);
          if (operation === "mkdir") {
            const outcome = await mkdir(target).then(() => "created", (error: NodeJS.ErrnoException) => {
              if (error.code === "EEXIST") return "exists";
              throw error;
            });
            res.setHeader("Content-Type", "application/json");
            res.end(JSON.stringify(outcome));
            return;
          }
          const tmp = win32.join(parent, ".execute-" + randomBytes(16).toString("hex") + ".tmp");
          try {
            await pipeline(req, createWriteStream(tmp, { flags: "wx" }));
            await rename(tmp, target); // Replace the directory entry, never follow an existing link.
          } finally { await unlink(tmp).catch(() => {}); }
          res.statusCode = 204;
          res.end();
          return;
        }
        if (operation === "disk-space") {
          const path = drivePath(url.searchParams.get("path"));
          if (!(await stat(path)).isDirectory()) throw new HttpError(404, "Directory not found");
          const fs = await statfs(path, { bigint: true });
          res.setHeader("Content-Type", "application/json");
          res.end(JSON.stringify({available: (fs.bavail * fs.bsize).toString(),
            total: (fs.blocks * fs.bsize).toString(), free: (fs.bfree * fs.bsize).toString()}));
          return;
        }
        if (operation === "list-directory") {
          const path = drivePath(url.searchParams.get("path"));
          const names = await readdir(path).catch((error: NodeJS.ErrnoException) => {
            if (error.code === "ENOENT" || error.code === "ENOTDIR") throw new HttpError(404, "Directory not found");
            throw error;
          });
          res.setHeader("Content-Type", "application/json");
          res.end(JSON.stringify(names));
          return;
        }
        if (operation === "stat") {
          const path = drivePath(url.searchParams.get("path"));
          if (url.searchParams.get("securityZone") === "1") {
            if (!(await stat(path)).isFile()) throw new HttpError(404, "File not found");
            const securityZone = await helper.request({operation:"securityZone", path});
            res.setHeader("Content-Type", "application/json");
            res.end(JSON.stringify({kind:"file", securityZone}));
            return;
          }
          if (url.searchParams.get("driveType") === "1") {
            if (!/^[A-Z]:\\$/i.test(path)) throw new HttpError(400, "Drive root required");
            const nativeType = await helper.request({ operation: "driveType", path });
            if (nativeType === "NoRootDirectory") throw new HttpError(404, "Drive not found");
            const driveTypes = new Map<unknown, string>([
              ["Removable", "removable"], ["Fixed", "fixed"], ["Network", "network"],
              ["CDRom", "optical"], ["Ram", "ramdisk"],
            ]);
            res.setHeader("Content-Type", "application/json");
            res.end(JSON.stringify({kind:"directory",driveType:driveTypes.get(nativeType)}));
            return;
          }
          const info = await stat(path, { bigint: true }).catch((error: NodeJS.ErrnoException) => {
            if (error.code === "ENOENT" || error.code === "ENOTDIR") return undefined;
            throw error;
          });
          if (!info || (!info.isDirectory() && !info.isFile()))
            throw new HttpError(404, "Path not found");
          res.setHeader("Content-Type", "application/json");
          const kind = info.isDirectory() ? "directory" : "file";
          const temporary = url.searchParams.get("temporary") === "1"
            ? await helper.request({ operation: "temporaryAttribute", path }) : undefined;
          // Keep FILETIME's 100 ns precision across the JSON bridge.
          const fileTime = (unixNs: bigint) => ((unixNs + 11644473600000000000n) / 100n).toString();
          res.end(JSON.stringify({ kind, temporary: typeof temporary === "boolean" ? temporary : undefined,
            size: kind === "directory" ? 0 : Number(info.size),
            creationTime: fileTime(info.birthtimeNs), lastAccessTime: fileTime(info.atimeNs),
            lastWriteTime: fileTime(info.mtimeNs) }));
          return;
        }
        if (operation === "wine-gui") {
          const name = wineGuiDllName(url.searchParams.get("name") ?? "");
          const dll = name && wineGui.get(name);
          if (!dll) throw new HttpError(404, "No override for this Wine GUI image");
          res.setHeader("Content-Type", "application/octet-stream");
          res.setHeader("X-Execute-Wine-DLL-SHA256", dll.sha256);
          res.end(dll.bytes);
          return;
        }
        if (operation === "apiset") {
          res.setHeader("Content-Type", "application/octet-stream");
          res.end(apiSet);
          return;
        }
        let data: unknown;
        if (operation === "config") {
          data = { exe: process.env.EXECUTE_WINDOWS_EXE, args: process.env.EXECUTE_WINDOWS_ARGS,
            writable: !!writeRoot, registryWritable: !!registryRoot, wineGui: wineGui.size > 0 };
        } else if (operation === "launch") {
          const { exe } = await json(req);
          const path = drivePath(exe === 'ms-calculator:' ? await helper.request({ operation: 'calculator' }) : exe);
          if (!/\.exe$/i.test(path) || !(await stat(path)).isFile()) throw new HttpError(404, "EXE not found");
          const packages = await helper.request({ operation: "packages", exe: path }) as {
            executablePath: string; paths: string[]; dispatcher?: string;
            classSources?: unknown[];
            packageData?: { packageFullName: string; packageFamilyName: string; executablePath: string;
              packageResources?: ExecuteWindowsPackageData["packageResources"];
              applicationResources?: ExecuteWindowsPackageData["applicationResources"];
              applicationUserModelId?: string; localFolder?: string; roamingFolder?: string; temporaryFolder?: string; packagePublisher?: string;
              globalizationFlags?: number;
              packageDirectories?: { fullName: string; path: string; publisher?: string; flags?: number; origin?: number;
                maxVersionTested?: string; registrationStatus?: number; isMsix?: boolean }[] };
          };
          const executablePath = drivePath(packages.executablePath);
          if (!/\.exe$/i.test(executablePath)) throw new HttpError(404, "EXE not found");
          const pkg = packages.packageData;
          let guestFolders;
          if (pkg && writeRoot) {
            const family = pkg.packageFamilyName.toLowerCase();
            let folders = packageDataFolders.get(family);
            if (!folders) {
              folders = (async () => {
                if (!/^[a-z0-9][a-z0-9.-]{2,49}_[a-z0-9]{13}$/.test(family))
                  throw Error("Invalid registered package family");
                const root = local ? win32.join(local, "Packages", pkg.packageFamilyName)
                  : await mkdtemp(win32.join(writeRoot, "execute-package-"));
                if (local) await mkdir(root, { recursive:true });
                const localFolder = win32.join(root, "LocalState");
                const roamingFolder = win32.join(root, "RoamingState");
                const temporaryFolder = win32.join(root, "TempState");
                await Promise.all([mkdir(localFolder), mkdir(roamingFolder), mkdir(temporaryFolder)]);
                return { localFolder, roamingFolder, temporaryFolder };
              })();
              packageDataFolders.set(family, folders);
            }
            guestFolders = await folders;
          }
          data = {
            path: executablePath, cwd: win32.dirname(executablePath), packagePaths: packages.paths.map(drivePath),
            dispatcher: packages.dispatcher && drivePath(packages.dispatcher),
            classSources: packages.classSources,
            packageData: pkg ? {
              packageFullName: pkg.packageFullName, packageFamilyName: pkg.packageFamilyName,
              packageResources: pkg.packageResources ?? undefined,
              applicationResources: pkg.applicationResources ?? undefined,
              applicationUserModelId: pkg.applicationUserModelId,
              executablePath: drivePath(pkg.executablePath),
              packagePublisher: pkg.packagePublisher,
              globalizationFlags: pkg.globalizationFlags,
              packageDirectories: pkg.packageDirectories?.map(entry=>({...entry,path:drivePath(entry.path)})),
              localFolder: guestFolders?.localFolder ?? (pkg.localFolder ? drivePath(pkg.localFolder) : undefined),
              temporaryFolder: guestFolders?.temporaryFolder ?? (pkg.temporaryFolder ? drivePath(pkg.temporaryFolder) : undefined),
              roamingFolder: guestFolders?.roamingFolder ?? (pkg.roamingFolder ? drivePath(pkg.roamingFolder) : undefined),
            } : undefined,
          };
        } else if (["registry/key", "registry/value", "registry/enumerate-value", "registry/enumerate-key", "registry/key-info", "registry/write"].includes(operation)) {
          const write = operation === "registry/write";
          const { hive, path, view, name, type, bytes, index } = await json(req, write ? 131072 : 65536);
          const mapped = typeof hive === "string" ? hives.get(hive) : undefined;
          if (!mapped || (view !== 32 && view !== 64)) throw new HttpError(400, "Invalid registry hive or view");
          const read = operation === "registry/value";
          const key = keyText(path);
          if (write) {
            if (!registryRoot || hive !== "HKEY_CURRENT_USER" || !registryPathInRoot(key, registryRoot))
              throw new HttpError(403, "Registry writes are restricted to the configured HKCU test subkey");
            if (typeof type !== "number" || !Number.isInteger(type) || type < 0 || type > 0xffffffff ||
                typeof bytes !== "string" || /[^A-Za-z0-9+/=]/.test(bytes))
              throw new HttpError(400, "Invalid registry value");
            const payload = Buffer.from(bytes, "base64");
            if (payload.byteLength > 65536 || payload.toString("base64") !== bytes)
              throw new HttpError(400, "Invalid registry value bytes");
            await helper.request({ operation: "registryWrite", hive: mapped, path: key, view,
              name: keyText(name), type, bytes });
            res.statusCode = 204;
            res.end();
            return;
          }
          if (operation === "registry/enumerate-value" || operation === "registry/enumerate-key") {
            if (typeof index !== "number" || !Number.isInteger(index) || index < 0 || index > 0xffffffff)
              throw new HttpError(400, "Invalid registry enumeration index");
            data = await helper.request({
              operation:operation === "registry/enumerate-key" ? "registryEnumKey" : "registryEnumValue",
              hive:mapped, path:key, view, index,
            });
          } else if (operation === "registry/key-info") {
            data = await helper.request({ operation:"registryQueryInfo", hive:mapped, path:key, view });
          } else if (roaming && local && read && hive === "HKEY_CURRENT_USER" && /^(local )?appdata$/i.test(keyText(name)) &&
            /^software\\microsoft\\windows\\currentversion\\explorer\\(?:user )?shell folders$/i.test(key)) {
            const dir = keyText(name).toLowerCase() === "appdata" ? roaming : local;
            data = {type:1, bytes:Buffer.from(dir + "\0","utf16le").toString("base64")};
          } else data = await helper.request({
            operation: "registry", hive: mapped, path: key, view,
            read, name: read ? keyText(name) : "",
          });
        } else throw new HttpError(404, "Unknown Windows host operation");
        res.setHeader("Content-Type", "application/json");
        res.end(JSON.stringify(data ?? null));
      }
      server.middlewares.use((req, res, next) => {
        const path = req.url?.split("?", 1)[0];
        if (!path?.startsWith(endpoint + "/")) return next();
        res.setHeader("Cache-Control", "no-store");
        const url = new URL(req.url!, "http://127.0.0.1");
        void route(req, res, url).catch((error: NodeJS.ErrnoException) => {
          if (res.headersSent || res.destroyed) { res.destroy(); return; }
          res.statusCode = error instanceof HttpError ? error.status :
            (error.code === "ENOENT" || error.code === "ENOTDIR") ? 404 : error.code === "EACCES" ? 403 : 500;
          res.setHeader("Content-Type", "text/plain; charset=utf-8");
          res.end(res.statusCode === 404 ? "Not found" : error.message);
        });
      });
    },
  };
}
