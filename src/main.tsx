import { render } from "@solidjs/web";
import { For, createSignal, onCleanup, onSettled } from "solid-js";
import { ExecuteDesktop, type ExecuteLocale } from "@disjukr/execute";
import "@disjukr/execute/style.css";
import { directoryPicker, type LinkedFolder } from "./folder-storage";
import { createPreviewIcons } from "./preview-icons";
import * as library from "./library";
import "./style.css";

const locales = {
  ko_KR: "Korean",
  ja_JP: "Japanese",
  zh_CN: "Chinese (Simplified)",
  zh_TW: "Chinese (Traditional)",
} satisfies Record<ExecuteLocale, string>;
function localeFrom(value: string | null): keyof typeof locales {
  return value && Object.hasOwn(locales, value) ? value as keyof typeof locales : "ko_KR";
}

function App() {
  const icons = createPreviewIcons();
  const locale = localeFrom(localStorage.getItem("execute.wineLocale"));
  const [entries, setEntries] = createSignal<Awaited<ReturnType<typeof library.desktopEntries>>>({ shortcuts: [], reconnect: [] });
  const [busy, setBusy] = createSignal(true);
  const [expanded, setExpanded] = createSignal(true);
  const [sound, setSound] = createSignal(false);
  const updates = new BroadcastChannel("wine-preview-attachments");
  const refresh = async () => setEntries(await library.desktopEntries());
  updates.onmessage = () => void refresh().catch(console.error);
  onCleanup(() => updates.close());
  onSettled(() => {
    void library.restore().then(refresh).catch(console.error).finally(() => setBusy(false));
  });
  async function openFolder() {
    if (!directoryPicker) return;
    setBusy(true);
    try {
      await library.linkFolder(await directoryPicker({ mode: "readwrite" }));
      updates.postMessage("changed");
      await refresh();
    } catch (error) {
      if (!(error instanceof DOMException && error.name === "AbortError")) console.error(error);
    } finally {
      setBusy(false);
    }
  }
  async function reconnect(handle: LinkedFolder) {
    try {
      if (await handle.requestPermission({ mode: "readwrite" }) === "granted") {
        await refresh();
        updates.postMessage("changed");
      }
    } catch (error) {
      console.error(error);
    }
  }
  async function changeShortcut(path: string, label?: string) {
    try {
      await library.changeShortcut(path, label);
      updates.postMessage("changed");
      await refresh();
    } catch (error) {
      console.error(error);
    }
  }
  return (
    <>
      <header class="toolbar-header">
        <h1 hidden={!expanded()}>Execute</h1>
        <div id="toolbar" hidden={!expanded()}>
          <div class="actions">
            <button disabled={busy() || !directoryPicker} onClick={openFolder}
              title={directoryPicker ? undefined : "This browser does not support local folder access"}>
              Open folder
            </button>
            <For each={entries().reconnect}>{(handle) =>
              <button onClick={() => void reconnect(handle)}>Reconnect {handle.name}</button>
            }</For>
            <button
              disabled={busy()}
              aria-pressed={sound() ? "true" : "false"}
              onClick={() => setSound(!sound())}
            >
              {sound() ? "Mute sound" : "Enable sound"}
            </button>
            <span class="locale-picker">
              <select
                aria-label="Wine locale"
                title="Change Wine locale and restart"
                disabled={busy()}
                onChange={(e) => {
                  localStorage.setItem("execute.wineLocale", localeFrom(e.currentTarget.value));
                  location.reload();
                }}
              >
                {Object.entries(locales).map(([value, label]) => (
                  <option value={value} selected={value === locale}>{label}</option>
                ))}
              </select>
            </span>
            <button disabled={busy()} onClick={() => location.reload()}>
              Restart
            </button>
          </div>
        </div>
        <button
          class="toggle"
          aria-controls="toolbar"
          aria-expanded={expanded() ? "true" : "false"}
          aria-label={expanded() ? "Collapse toolbar" : "Expand toolbar"}
          title={expanded() ? "Collapse toolbar" : "Expand toolbar"}
          onClick={() => setExpanded(!expanded())}
        >
          <span aria-hidden="true" />
        </button>
      </header>
      <main>
        <ExecuteDesktop
          fileSystem={library.fileSystem}
          fileShell={{initialFolder: library.desktop, icons: icons()}}
          shortcuts={entries().shortcuts}
          locale={locale}
          muted={!sound()}
          onShortcutRemove={changeShortcut}
          onShortcutRename={changeShortcut}
        />
      </main>
    </>
  );
}

render(() => <App />, document.getElementById("app")!);
