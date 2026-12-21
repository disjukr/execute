import { createEffect, createMemo, createSignal, For, onSettled } from "solid-js";
import { FolderIcon, Mark, type MarkName } from "./icons";
import { localeText } from "./labels";
import type { FolderView } from "./view";
import { samePath, within } from "./workspace";

interface NavigationProps {
  view: FolderView;
  ko: boolean;
  picker: boolean;
}

export function Tool(props: {
  icon: MarkName; title: string; disabled?: boolean; size?: number; run: (button:HTMLButtonElement) => void;
  label?: string; active?: boolean;
}) {
  return <button class="es-tool" type="button" title={props.title} aria-label={props.title}
    data-up={props.icon === "up" ? "" : undefined} data-active={props.active}
    disabled={props.disabled} onClick={e => props.run(e.currentTarget)}>
    <Mark name={props.icon} size={props.size ?? 16} />{props.label}
  </button>;
}

export function Navigation(props: NavigationProps & {
  register: (address: () => void, search: () => void) => void;
  locations: (button: HTMLButtonElement, items: {path:string; run:() => void; active?:boolean}[]) => void;
}) {
  const view = props.view, t = localeText(props.ko);
  let input!: HTMLInputElement, search!: HTMLInputElement, crumbs!: HTMLDivElement;
  const [address, setAddress] = createSignal(false);
  const chain = createMemo(() => view.folder() ? view.workspace.ancestors(view.folder()) : []);
  const [start, setStart] = createSignal(0);
  function fit() {
    if (!crumbs || !crumbs.clientWidth) return;
    const width = crumbs.clientWidth;
    const elements = Array.from(crumbs.querySelectorAll<HTMLElement>(".es-crumb"));
    let at = elements.length, space = 0;
    while (at) {
      const el = elements[at-1];
      space += el.offsetWidth;
      if (space + (at > 1 ? 22 : 0) > width && at < elements.length) break;
      --at;
    }
    setStart(at);
  }
  onSettled(() => {
    const observer = new ResizeObserver(fit);
    observer.observe(crumbs);
    return () => observer.disconnect();
  });
  function edit() {
    setAddress(true);
    input.value = view.folder();
    requestAnimationFrame(() => { if (input.isConnected && address()) { input.focus(); input.select(); } });
  }
  function openHistory(button: HTMLButtonElement) {
    const {index, stack} = view.history();
    props.locations(button,stack.map((path,i) => ({path, run:() => void view.travel(i), active:index === i})));
  }
  function openChain(button: HTMLButtonElement) {
    props.locations(button,chain().map(path => ({path, run:() => void view.navigate(path), active:path === view.folder()})));
  }
  props.register(edit, () => { search.focus(); search.select(); });
  createEffect(() => [view.folder(),view.places()], () => {
    setAddress(false);
    requestAnimationFrame(fit);
  });
  return <div class="es-navigation">
    <div class="es-nav-buttons">
      <Tool title={t("Back (Alt+Left)","뒤로(Alt+왼쪽)")} icon="back"
        disabled={view.history().index <= 0} run={() => void view.travel(view.history().index-1)} />
      <Tool title={t("Forward (Alt+Right)","앞으로(Alt+오른쪽)")} icon="forward"
        disabled={view.history().index >= view.history().stack.length-1} run={() => void view.travel(view.history().index+1)} />
      {props.picker && <Tool title={t("Recent locations","최근 위치")} icon="down" size={11}
        disabled={view.history().stack.length < 2} run={openHistory} />}
      <Tool title={t("Up (Alt+Up)","위로(Alt+위쪽)")} icon="up"
        disabled={!view.folder() || !view.workspace.up(view.folder())} run={() => void view.up()} />
      {!props.picker && <Tool title={t("Refresh (F5)","새로 고침(F5)")} icon="refresh" run={() => void view.refresh()} />}
    </div>
    <div class="es-address" onClick={e => { if (!e.target.closest("button,input")) edit(); }}>
      {view.folder().length === 3 ? <Mark name="drive"/> : <FolderIcon place={view.place(view.folder())?.icon} />}
      <div class="es-crumbs" ref={crumbs} hidden={address()}>
        {start() > 0 && <button class="es-ancestors" type="button" onClick={e => openChain(e.currentTarget)}
          title={t("Parent folders","상위 폴더")}>«</button>}
        <For each={chain()}>{path => <button type="button" title={path}
          class="es-crumb" data-clipped={chain().indexOf(path) < start()}
          onClick={() => void view.navigate(path)}>
          <span>{view.label(path)}</span><Mark name="next" size={10} />
        </button>}</For>
      </div>
      <input class="es-path-input" ref={input} hidden={!address()} aria-label={t("Address","주소")} spellcheck={false}
        autocomplete="off" onKeyDown={e => {
          if (e.isComposing) return;
          if (e.key === "Enter" || e.key === "Escape") {
            e.preventDefault();
            e.stopPropagation();
            if (e.key === "Enter") void view.navigate(input.value.trim());
            setAddress(false);
            input.closest(".es-shell")?.querySelector<HTMLElement>(".es-list")?.focus();
          }
        }} onBlur={() => setAddress(false)} />
      <span hidden data-folder="">{view.folder()}</span>
      <Tool title={t("Previous locations","이전 위치")} icon="down" size={11} run={openHistory}/>
      {props.picker && <Tool title={t("Refresh (F5)","새로 고침(F5)")} icon="refresh" size={15}
        run={() => void view.refresh()} />}
    </div>
    <label class="es-search">
      <input ref={search} value={view.search()} type="text" aria-label={t("Search","검색")} autocomplete="off"
        placeholder={t("Search " + view.title(), view.title() + " 검색")}
        onInput={e => view.searchFor(e.currentTarget.value)}
        onKeyDown={e => {
          if (e.key === "Escape" && view.search()) {
            e.stopPropagation(); e.preventDefault(); view.searchFor("");
          } else if (e.key === "Enter") {
            e.preventDefault();
            search.closest(".es-shell")?.querySelector<HTMLElement>(".es-list")?.focus();
          }
        }} />
      {view.search() ? <Tool title={t("Clear search","검색 지우기")} icon="close" size={13}
        run={() => { view.searchFor(""); search.focus(); }}/> : <Mark name="search" size={15} />}
    </label>
  </div>;
}

function TreeItem(props: NavigationProps & { path: string; level: number }) {
  const {view, path, level} = props;
  const [manual,setManual] = createSignal<boolean | undefined>(undefined);
  const [children,setChildren] = createSignal<string[]>([]);
  const selected = () => samePath(view.folder(),path);
  const expanded = () => manual() ?? (!view.place(view.folder()) && (level === 0 || within(path,view.folder()) && !selected()));
  createEffect(() => within(path,view.folder()), active => { if (active) setManual(undefined); });
  createEffect(() => expanded() && (selected() ? view.entries() : true), items => {
    if (!items) return;
    const ctrl = new AbortController();
    const source = items === true ? view.workspace.list(path,ctrl.signal) : Promise.resolve(items);
    source.then(rows => {
      if (ctrl.signal.aborted) return;
      setChildren(rows.filter(row => row.kind === "directory" && (view.hidden() || !((row.attributes ?? 0) & 2)))
        .map(row => row.path).sort((a,b) => a.localeCompare(b, props.ko ? "ko" : "en", {numeric:true})));
    }).catch(() => {});
    return () => ctrl.abort();
  });
  return <>
    <div role="treeitem" aria-level={level+1} aria-selected={selected() && !view.place(path) ? "true" : "false"}
      aria-expanded={expanded() ? "true" : "false"} style={{"padding-left":(level*14+5)+"px"}}>
      <button type="button" class="es-expander" aria-label={expanded() ? "−" : "+"}
        onClick={() => setManual(!expanded())}><Mark name={expanded() ? "down" : "next"} size={11}/></button>
      <button class="es-tree-folder" type="button" title={path} onClick={() => void view.navigate(path)}>
        {path.length === 3 ? <Mark name="drive"/> : <FolderIcon place={view.place(path)?.icon}/>}
        <span>{view.label(path)}</span>
      </button>
    </div>
    {expanded() && <For each={children()}>{child => <TreeItem {...props} path={child} level={level+1}/>}</For>}
  </>;
}

export function Tree(props: NavigationProps) {
  const view = props.view, t = localeText(props.ko);
  const [roots,setRoots] = createSignal<string[]>([]);
  onSettled(() => {
    let disposed = false;
    void view.workspace.roots().then(drives => { if (!disposed) setRoots(drives); });
    return () => { disposed = true; };
  });
  return <nav class="es-tree" role="tree" aria-label={t("Navigation pane","탐색 창")}>
    <button class="es-home" type="button" onClick={() => {
      const path = view.history().stack[0];
      if (path) void view.navigate(path);
    }}><Mark name="home"/>{t("Home","홈")}</button>
    <For each={view.places()}>{place =>
      <div role="treeitem" aria-level={1} aria-selected={samePath(place.path,view.folder()) ? "true" : "false"}
        class="es-place" data-place={place.icon}>
        <button class="es-tree-folder" type="button" title={place.path} onClick={() => void view.navigate(place.path)}>
          <FolderIcon place={place.icon}/><span>{place.title}</span>
        </button>
      </div>}
    </For>
    <div class="es-pc"><Mark name="computer"/>{t("This PC","내 PC")}</div>
    <For each={roots()}>{path => <TreeItem {...props} path={path} level={0}/>}</For>
  </nav>;
}
