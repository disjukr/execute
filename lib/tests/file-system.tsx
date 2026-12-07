import { render } from "@solidjs/web";
import { createSignal } from "solid-js";
import { ExecuteDesktop, memoryFileSystem } from "../browser/index";
import "../browser/style.css";

const params = new URLSearchParams(location.search);
const bits = params.has("32") ? 32 : 64;
const autoLaunch = params.get("auto");
const directory = `D:\\Apps\\Writer ${bits}\\`;
const path = directory + "writer.exe";
const response = await fetch(`./Writer ${bits}.exe`);
if (!response.ok) throw Error("Missing writer fixture");
const exe = await response.blob();
const storage = memoryFileSystem({ [path]: exe });
let exeReads = 0;
const saved = document.querySelector<HTMLOutputElement>("#saved")!;
const fileSystem = {
  readFile(name: string) {
    if (name.toLowerCase() === path.toLowerCase()) {
      saved.dataset.exeReads = String(++exeReads);
    }
    return storage.readFile(name);
  },
  async writeFile(path: string, bytes: Uint8Array) {
    await new Promise((resolve) => setTimeout(resolve, 10));
    storage.writeFile(path, bytes);
    saved.value = JSON.stringify({ path, bytes: Array.from(bytes) });
  },
};
function App() {
  const [shortcut, setShortcut] = createSignal(
    autoLaunch === "late" ? [] : [{ path, label: "writer.exe" }],
  );
  return (
    <>
      {autoLaunch && (
        <button
          id="update-shortcut"
          data-auto={autoLaunch}
          onClick={() => setShortcut((items) => [{
            path,
            label: items[0]?.label === "Updated label"
              ? "Renamed again"
              : "Updated label",
          }])}
        >
          Update shortcuts
        </button>
      )}
      <ExecuteDesktop
        assetsURL="../assets/"
        fileSystem={fileSystem}
        shortcuts={shortcut()}
        autoLaunch={
          autoLaunch ? path.toLowerCase().replaceAll("\\", "/") : undefined
        }
      />
    </>
  );
}
render(() => <App />, document.getElementById("desktop")!);
