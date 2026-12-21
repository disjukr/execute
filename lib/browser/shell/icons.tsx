import { createContext, createSignal, onSettled, useContext } from "solid-js";
import type { JSX } from "@solidjs/web";
import explorer from "./explorer.svg?inline";
import folder from "./folder.svg?inline";
import { stockIcon, type ExecuteShellIcons, type ShellIconName } from "./stock-icons";
import type { ShellItem } from "./workspace";
import type { PlaceIcon } from "./places";
import { extension } from "./view";

type Source = { ratio: () => number; url: (name: ShellIconName, size: number) => string | undefined };

export function createIconSource(icons: () => ExecuteShellIcons | undefined): Source {
  const [ratio, setRatio] = createSignal(devicePixelRatio);
  onSettled(() => {
    let resolution: MediaQueryList, scale: number;
    function update() {
      if (scale === devicePixelRatio) return;
      resolution?.removeEventListener("change",update);
      setRatio(scale = devicePixelRatio);
      resolution = matchMedia("(resolution: " + scale + "dppx)");
      resolution.addEventListener("change",update);
    }
    update();
    window.addEventListener("resize",update);
    return () => {
      resolution.removeEventListener("change",update);
      window.removeEventListener("resize",update);
    };
  });
  return {ratio, url: (name, size) => stockIcon(icons(),name,Math.round(size * ratio()))};
}
export const IconSource = createContext<Source>({
  ratio: () => 1, url: () => undefined,
});

function StockImage(props: {name: ShellIconName; size?: number; children: JSX.Element}) {
  const icon = useContext(IconSource);
  const [failed, setFailed] = createSignal<string>();
  const url = () => icon.url(props.name, props.size ?? 16);
  return <>{url() && url() !== failed()
    ? <img class="es-file-icon" data-stock-icon={props.name} src={url()} alt="" draggable={false}
        onError={e => setFailed(e.currentTarget.getAttribute("src") ?? undefined)}/>
    : props.children}</>;
}

const marks = {
  back: "M17 10H3m6-6-6 6 6 6",
  forward: "M3 10h14m-6-6 6 6-6 6",
  up: "M10 17V3M4 9l6-6 6 6",
  next: "m7 4 6 6-6 6",
  down: "m4 7 6 6 6-6",
  refresh: "M16 8a6.5 6.5 0 1 0 .1 4M16 3v5h-5",
  search: "M13 13l4.5 4.5 M14.5 8.5a6 6 0 1 1-12 0 6 6 0 1 1 12 0",
  close: "m4 4 12 12M16 4 4 16",
  minimize: "M3 10h14",
  maximize: "M3.5 3.5h13v13h-13z",
  restore: "M7 6V3h10v10h-3M3 7h10v10H3z",
  plus: "M3 10h14M10 3v14",
  more: "M3.5 9.5h1v1h-1zM9.5 9.5h1v1h-1zM15.5 9.5h1v1h-1z",
  list: "M2 4h16M2 8h16M2 12h16M2 16h16",
  icons: "M2 2h6v6H2zM12 2h6v6h-6zM2 12h6v6H2zM12 12h6v6h-6z",
  pane: "M2 3h16v14H2zM12 3v14",
  sort: "M5 3v14l-3-3M5 17l3-3m7 3V3l-3 3m3-3 3 3",
  cut: "M9 7 17 16 M3 14a3 3 0 1 0 6 0 3 3 0 1 0-6 0M3 5a3 3 0 1 0 6 0 3 3 0 1 0-6 0M9 12l8-9",
  copy: "M6.5 2.5h10v12h-10zM3 6v11.5h10",
  paste: "M7 4H4v13h12V4h-3M7 2h6v4H7zM7 10h6m-6 3h4",
  rename: "M7 2h6M7 18h6M10 2v16M7 5H2v10h5m6-10h5v10h-5",
  delete: "M2 5h16M7 5V2h6v3M4 5l1 13h10l1-13M8 8v7m4-7v7",
  info: "M18 10a8 8 0 1 1-16 0 8 8 0 1 1 16 0M10 9v5m0-8v.5",
  tick: "m2 10 5 5L18 4",
  home: "M2 9l8-7 8 7M4 8v9h4v-5h4v5h4V8",
  computer: "M2 3h16v11H2zM10 14v3m-4 0h8",
  drive: "M1.5 10.5h17v6h-17zM2 10l3-6h10l3 6M14 13.5h1",
  downloads: "M10 2v11m-5-5 5 5 5-5M3 17h14",
} as const;

export type MarkName = keyof typeof marks;
export function Mark(props: { name: MarkName; size?: number }) {
  const glyph = () => <svg aria-hidden="true" width={props.size ?? 16} height={props.size ?? 16} viewBox="0 0 20 20"
    fill="none" stroke="currentColor" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round">
    <path d={marks[props.name]} />
  </svg>;
  return <>{props.name === "home" || props.name === "computer" || props.name === "drive"
    ? <StockImage name={props.name} size={props.size}>{glyph()}</StockImage> : glyph()}</>;
}

export function FolderIcon(props: { explorer?: boolean; large?: boolean; place?: PlaceIcon } = {}) {
  const {ratio} = useContext(IconSource);
  // A separate SVG view keeps the one-pixel folder rim and optical margins
  // of larger sizes. Browsers can retain a cached 2x srcset after zooming out.
  const variant = () => props.large || ratio() > 1 ? "#large" : "";
  return <StockImage name={props.explorer ? "explorer" : props.place ?? "folder"} size={props.explorer ? 24 : props.large ? 56 : 16}>
    <img class="es-file-icon" src={(props.explorer ? explorer : folder) + variant()} alt="" draggable={false}/>
  </StockImage>;
}

export function FileIcon(props: { item: ShellItem; src?: string; large?: boolean; place?: PlaceIcon }) {
  const ext = () => extension(props.item.name);
  const color = () => {
    switch (ext()) {
      case "exe": case "msi": return "#1878ca";
      case "txt": case "log": return "#969696";
      case "pdf": return "#d3362d";
      case "jpg": case "png": case "bmp": case "gif": case "webp": return "#4d8bdc";
      case "csv": case "xlsx": return "#178344";
      default: return "#8797a7";
    }
  };
  function stock() {
    switch (ext()) {
      case "txt": case "log": return "text";
      case "jpg": case "png": case "bmp": case "gif": case "webp": return "image";
      case "zip": return "archive";
      default: return "file";
    }
  }
  return props.item.kind === "directory" ? <FolderIcon large={props.large} place={props.place} /> :
    <>{props.src ? <img class="es-file-icon" src={props.src} alt="" /> :
      <StockImage name={stock()} size={props.large ? 56 : 16}>
      <svg class="es-file-icon" aria-hidden="true" viewBox="0 0 16 16" fill="#fff" stroke={color()}>
        <path d="M2.5.5h7l4 4v11h-11Z" />
        <path d="M9.5.5v4h4" fill="none" />
        <path d="M4 3.5h4m-4 3h8m-8 2h8m-8 2h8m-8 2h6" />
      </svg></StockImage>}</>;
}
