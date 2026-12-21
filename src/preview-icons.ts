import type { ExecuteShellIcons } from "@disjukr/execute";
import { createSignal, onSettled } from "solid-js";

export function createPreviewIcons() {
  const [icons, setIcons] = createSignal<ExecuteShellIcons>();
  if (import.meta.env.DEV) onSettled(() => {
    const request = new AbortController();
    void fetch("/@execute/shell-icons", {signal: request.signal}).then(async r => {
      if (r.ok && r.headers.get("Content-Type")?.startsWith("application/json")) setIcons(await r.json());
    }).catch(() => { /* The built-in artwork is always available. */ });
    return () => request.abort();
  });
  return icons;
}
