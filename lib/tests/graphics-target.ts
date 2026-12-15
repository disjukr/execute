// Private test entry point. Only a fixed set of files is copied into the guest.
// Never give a compatibility probe the host file system, registry or shell.
import { memoryFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";
import "../browser/style.css";

const targets = {
  fixture: ["desktop-ansi.exe"],
  tm: ["TmForever.exe", "binkw32.dll", "d3dx9_30.dll", "OpenAL32.dll", "wrap_oal.dll", "Nadeo.ini"],
  chess: ["chess.exe", "chess.dll", "en-US/chess.exe.mui"],
  aio: ["AIO-Graphics-Test-64bit.exe"],
};
const params = new URLSearchParams(location.search);
const target = (params.get("target") ?? "fixture") as keyof typeof targets;
const api = params.get("api") ?? "dx11";
const display = document.querySelector("main")!;
const status = document.querySelector("#graphics-status")!;
const events: {ms: number, kind: string, title?: string}[] = [];
const output = new TextDecoder();
const probe = { events, stdout: "", files: [] as string[] };
Object.assign(window, { graphicsProbe: probe });

try {
  if (!Object.hasOwn(targets, target)) throw Error("Unknown graphics target");
  const files = targets[target];
  const cwd = "C:\\Graphics\\";
  const path = cwd + files[0];
  const initial = await Promise.all(files.map(async name => {
    const url = target === "fixture" ? name : "content/" + target + "/" + name;
    const response = await fetch(url);
    if (!response.ok) throw Error("Missing input " + name);
    return [cwd + name.replaceAll("/", "\\"), await response.blob()] as const;
  }));
  const storage = memoryFileSystem(Object.fromEntries(initial));
  const fileSystem = {
    ...storage,
    writeFile(name: string, data: Uint8Array) {
      if (probe.files.length < 50 && !probe.files.includes(name)) probe.files.push(name);
      return storage.writeFile(name, data);
    },
  };
  const args = target === "aio" ? ["--cube", api, "--bench", "3", "--autoclose", "1"] : [];
  const code = await runExecutable({path, cwd, args, d3d11Preview: target === "aio" && api === "dx11"}, {
    assetsURL: "../assets/", display, fileSystem, isMuted: () => true,
    signal: new AbortController().signal,
    onOutput(chunk) {
      if (probe.stdout.length < 2048) probe.stdout += output.decode(chunk).slice(0, 2048);
    },
    onShellEvent(event) {
      if (events.length < 100) events.push({ ms: Math.round(performance.now()), kind: event.kind,
        ...("title" in event ? {title: String(event.title).slice(0, 180)} : {}) });
    },
  });
  status.textContent = "Exit code " + code;
} catch (error) {
  status.textContent = String(error);
}
