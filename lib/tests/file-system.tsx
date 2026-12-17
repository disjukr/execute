import { render } from "@solidjs/web";
import { createSignal } from "solid-js";
import { ExecuteDesktop, memoryFileSystem } from "../browser/index";
import "../browser/style.css";

const params = new URLSearchParams(location.search);
const bits = params.has("32") ? 32 : 64;
const autoMode = params.get("auto");
const directory = `D:\\Apps\\Writer ${bits}\\`;
const path = directory + "writer.exe";
const configured = {
  path,
  args: ["", "two words", 'a"b', "a b\\", "한글"],
  cwd: "E:/guest/work folder",
};
const response = await fetch(`./Writer ${bits}.exe`);
if (!response.ok) throw Error("Missing writer fixture");
const exe = await response.blob();
const storage = memoryFileSystem({ [path]: exe });
let exeReads = 0;
const saved = document.querySelector<HTMLOutputElement>("#saved")!;
const fileSystem = {
  createDirectory: storage.createDirectory,
  listDirectory: storage.listDirectory,
  deleteFile: storage.deleteFile,
  moveFile: storage.moveFile,
  createFileLink: storage.createFileLink,
  resolveFileLink: storage.resolveFileLink,
  removeDirectory: storage.removeDirectory,
  stat(path: string, fields?: Parameters<typeof storage.stat>[1]) {
    const info = storage.stat(path, fields);
    if (info?.kind !== "file" || !path.toLowerCase().endsWith("\\kernel-file-probe.tmp")) return info;
    return {...info, creationTime:0x01da000100000001n, lastAccessTime:0x01da000200000002n,
      lastWriteTime:0x01da000300000003n};
  },
  diskSpace(path: string) {
    return storage.stat(path)?.kind === "directory" ?
      {available: 0x100000001n, total: 0x200000003n, free: 0x100000005n} : undefined;
  },
  readFile(name: string) {
    if (name.toLowerCase() === path.toLowerCase()) {
      saved.dataset.exeReads = String(++exeReads);
    }
    return storage.readFile(name);
  },
  async writeFile(path: string, bytes: Uint8Array) {
    await new Promise((resolve) => setTimeout(resolve, 10));
    storage.writeFile(path, bytes);
    if (path.toLowerCase().endsWith("\\command-line.dat")) {
      saved.dataset.commandLine = new TextDecoder("utf-16le").decode(bytes);
    } else if (path.toLowerCase().endsWith("\\save.dat")) {
      saved.value = JSON.stringify({ path, bytes: Array.from(bytes) });
    }
  },
};
function App() {
  const [shortcuts, setShortcuts] = createSignal(
    autoMode && autoMode !== "both" ? [] : [{ path, label: "writer.exe" }],
  );
  const [autoRun, setAutoRun] = createSignal(
    autoMode === "object" || autoMode === "both" ? configured
      : autoMode === "string" ? path.toLowerCase().replaceAll("\\", "/")
      : undefined,
  );
  return (
    <>
      {autoMode && (
        <button
          id="update-shortcut"
          data-auto={autoMode}
          onClick={() => setShortcuts([{ ...configured, label: "Configured Writer" }])}
        >
          Update shortcuts
        </button>
      )}
      {autoMode === "late" && (
        <button id="start-auto-run" onClick={() => setAutoRun(configured)}>
          Set AutoRun
        </button>
      )}
      <ExecuteDesktop
        assetsURL="../assets/"
        fileSystem={fileSystem}
        shortcuts={shortcuts()}
        autoRun={autoRun()}
      />
    </>
  );
}
render(() => <App />, document.getElementById("desktop")!);
