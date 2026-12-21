import { createEffect, createMemo, createSignal, For, onSettled } from "solid-js";
import { FileIcon, FolderIcon, Mark } from "./icons";
import { formatDate, formatSize, localeText, typeName } from "./labels";
import type { ShellItem } from "./workspace";
import type { Column, FolderView } from "./view";

export interface ListProps {
  view: FolderView;
  ko: boolean;
  picker: boolean;
  open: (item: ShellItem) => void;
  menu: (x: number, y: number, item: ShellItem | undefined, extended: boolean) => void;
  rename: () => void;
  remove: () => void;
  icon?: (item: ShellItem) => string | undefined;
}

function NameEditor(props: { view: FolderView; item?: ShellItem }) {
  const view = props.view;
  let input!: HTMLInputElement;
  const name = props.item?.name ?? view.newName();
  let done = false;
  function end(commit: boolean) {
    if (done) return;
    done = true;
    void view.finishEdit(commit ? input.value : undefined).finally(() => { done = false; });
  }
  onSettled(() => {
    input.focus();
    const dot = props.item?.kind === "file" ? name.lastIndexOf(".") : -1;
    input.setSelectionRange(0, dot > 0 ? dot : name.length);
  });
  return <input ref={input} class="es-rename" value={name} autocomplete="off" spellcheck={false}
    onClick={e => e.stopPropagation()} onDblClick={e => e.stopPropagation()}
    onBlur={() => end(true)} onKeyDown={e => {
      e.stopPropagation();
      if (e.isComposing || !["Enter", "Escape"].includes(e.key)) return;
      e.preventDefault();
      end(e.key === "Enter");
    }} />;
}

export function FileList(props: ListProps) {
  const view = props.view, t = localeText(props.ko);
  const columns: [Column, string][] = [["name", t("Name","이름")],["date", t("Date modified","수정한 날짜")],
    ["kind", t("Type","유형")],["size", t("Size","크기")]];
  const [widths, setWidths] = createSignal(props.picker ? [265,144,120,80] : [265,172,136,86]);
  let grid!: HTMLDivElement;
  let prefix = "", previousKey = 0;
  const [scroll, setScroll] = createSignal(0);
  const [height, setHeight] = createSignal(0);
  const rowHeight = () => props.picker ? 21 : 28;
  const range = createMemo(() => {
    const rows = view.rows();
    if (view.layout() !== "details" || !height()) return {rows, offset:0, end:0};
    const h = rowHeight();
    const first = Math.max(0, Math.min(rows.length, Math.floor(scroll()/h)) - 3);
    const end = Math.min(rows.length, Math.ceil((scroll()+height())/h) + 3);
    return {rows:rows.slice(first, end), offset:first*h, end:(rows.length-end)*h};
  });
  onSettled(() => {
    const observer = new ResizeObserver(() => setHeight(grid.clientHeight));
    observer.observe(grid);
    return () => observer.disconnect();
  });
  function show(path: string) {
    const index = view.rows().findIndex(item => item.path === path);
    if (index < 0 || !grid) return;
    if (view.layout() === "details") {
      const h = rowHeight(), top = index*h;
      if (top < grid.scrollTop) grid.scrollTop = top;
      if (top+h+30 > grid.scrollTop+grid.clientHeight) grid.scrollTop = top+h+30-grid.clientHeight;
      setScroll(grid.scrollTop);
    } else grid.querySelectorAll<HTMLElement>("[data-entry]")[index]?.scrollIntoView({block:"nearest"});
  }
  createEffect(() => [view.folder(), view.search(), view.filterIndex(), view.layout(), view.sort()],
    () => {
      grid.scrollTop = 0;
      setScroll(0);
      if (view.cursor()) show(view.cursor());
    });
  createEffect(() => view.cursor(), value => { if (value) show(value); });
  createEffect(() => view.editing(), entry => {
    if (entry === "new") { grid.scrollTop = 0; setScroll(0); }
  });
  function resize(event: PointerEvent, index: number, el: HTMLElement) {
    event.stopPropagation();
    event.preventDefault();
    const start = event.clientX, width = widths()[index];
    el.setPointerCapture(event.pointerId);
    el.onpointermove = e => setWidths(old => old.map((w,i) => i === index ? Math.max(48, width + e.clientX-start) : w));
    el.onlostpointercapture = () => { el.onpointermove = null; };
  }
  function key(e: KeyboardEvent) {
    if (e.isComposing || e.altKey) return;
    const rows = view.rows(), index = rows.findIndex(item => item.path === view.cursor());
    const item = rows[index], icons = view.layout() === "icons";
    const step = icons ? Math.max(1, Math.floor(grid.clientWidth/100)) : 1;
    const page = icons ? step*Math.max(1,Math.floor(grid.clientHeight/92)) :
      Math.max(1,Math.floor((grid.clientHeight-26)/rowHeight()));
    let next = index;
    switch (e.key) {
      case "a": case "A": if (e.ctrlKey) { e.preventDefault(); view.selectAll(); return; } break;
      case "ArrowLeft": if (!icons) return; next--; break;
      case "ArrowRight": if (!icons) return; next++; break;
      case "ArrowDown": next = index === -1 ? 0 : index + step; break;
      case "ArrowUp": next -= step; break;
      case "Home": next = 0; break;
      case "End": next = rows.length-1; break;
      case "PageUp": next -= page; break;
      case "PageDown": next += page; break;
      case " ": if (item) { e.preventDefault(); view.select(item,e); } return;
      case "Enter": if (item) { e.preventDefault(); props.open(item); } return;
      case "F2": e.preventDefault(); props.rename(); return;
      case "Delete": e.preventDefault(); props.remove(); return;
      case "ContextMenu": case "F10": {
        if (e.key === "F10" && !e.shiftKey) return;
        e.preventDefault();
        const rect = (grid.querySelector('[data-cursor="true"]') ?? grid).getBoundingClientRect();
        props.menu(rect.left + 20, rect.top + 14, item, e.shiftKey && e.key !== "F10");
        return;
      }
      default: if (e.key.length !== 1) return;
    }
    if (e.key.length === 1) {
      if (e.ctrlKey || e.metaKey) return;
      const char = e.key.toLowerCase();
      prefix = performance.now()-previousKey > 900 ? char : prefix + char;
      previousKey = performance.now();
      const start = index < 0 ? 0 : index + (prefix === char ? 1 : 0);
      for (let i=0; i<rows.length; i++) {
        const at = (i+start)%rows.length;
        if (rows[at].name.toLowerCase().startsWith(prefix)) { next=at; break; }
      }
    }
    e.preventDefault();
    const target = rows[Math.max(0, Math.min(rows.length-1, next))];
    if (!target) return;
    if (e.ctrlKey && !e.shiftKey) view.setCursor(target.path);
    else view.select(target, e);
  }
  return <div class="es-list" data-entries="" role="grid" ref={grid} tabindex={0} aria-label={t("Items","항목")}
    aria-rowcount={view.rows().length+1} aria-busy={view.busy() ? "true" : "false"} aria-multiselectable={view.multiple ? "true" : "false"}
    data-layout={view.layout()} style={{"--columns":widths().map(w => w+"px").join(" ")}}
    onScroll={e => setScroll(e.currentTarget.scrollTop)}
    onKeyDown={key}
    onClick={e => { if (!e.target.closest(".es-row,.es-heading,.es-new")) view.clear(); }}
    onContextMenu={e => {
      if (e.target.closest(".es-row,.es-rename")) return;
      e.preventDefault();
      view.clear();
      props.menu(e.clientX,e.clientY,undefined,e.shiftKey);
    }}>
    {view.layout() === "details" && <div class="es-heading" role="row" aria-rowindex={1}>
      <For each={columns}>{([column,label]) => {
        const i = columns.findIndex(([id]) => id === column);
        const order = () => view.sort().column === column ? view.sort().descending ? "descending" : "ascending" : "none";
        return <button role="columnheader" type="button" aria-sort={order()} onClick={() => view.orderBy(column)}>
          {label}<span class="es-sizer" onPointerDown={e => resize(e,i,e.currentTarget)}
            onClick={e => e.stopPropagation()} />
        </button>;
      }}</For>
    </div>}
    <div class="es-items" role="rowgroup" style={{"padding-top":range().offset+"px", "padding-bottom":range().end+"px"}}>
      {view.editing() === "new" && <div class="es-new"><FolderIcon large={view.layout() === "icons"}/><NameEditor view={view}/></div>}
      <For each={range().rows}>{item => <div class="es-row" role="row" data-entry={item.name}
        data-kind={item.kind} data-cursor={item.path === view.cursor() ? "true" : undefined} aria-selected={view.selected().has(item.path) ? "true" : "false"}
        onClick={e => { grid.focus({preventScroll:true}); view.select(item,e); }}
        onDblClick={() => props.open(item)}
        onContextMenu={e => {
          if (e.target.tagName === "INPUT") return;
          e.preventDefault();
          grid.focus({preventScroll:true});
          if (!view.selected().has(item.path)) view.select(item);
          props.menu(e.clientX,e.clientY,item,e.shiftKey);
        }}>
        <div role="gridcell" class="es-name" title={item.name}>
          <FileIcon item={item} place={view.place(item.path)?.icon} large={view.layout() === "icons"} src={props.icon?.(item)} />
          {view.editing() === item ? <NameEditor view={view} item={item} /> : <span>{view.displayName(item)}</span>}
        </div>
        <div role="gridcell">{formatDate(item.lastWriteTime, props.ko)}</div>
        <div role="gridcell">{typeName(t,item)}</div>
        <div role="gridcell">{item.kind === "file" ? formatSize(item.size, props.ko) : ""}</div>
      </div>}</For>
    </div>
    {!view.rows().length && !view.busy() && !view.editing() && <div class="es-empty">
      {view.search() ? t("No items match your search.", "검색 조건에 맞는 항목이 없습니다.")
        : t("This folder is empty.", "이 폴더는 비어 있습니다.")}
    </div>}
  </div>;
}
