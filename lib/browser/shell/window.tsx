import { createEffect, createSignal, For, onSettled } from "solid-js";
import { FolderPane, type FileTab } from "./folder-pane";
import type { FileWindow, FileShellHost } from "./host";
import { FolderIcon, Mark } from "./icons";
import { localeText } from "./labels";
import { tabFocus } from "./overlays";

export function ShellWindow(props: { host: FileShellHost; win: FileWindow }) {
  const {host, win} = props;
  const {request} = win, t = localeText(win.ko);
  const explorer = t("File Explorer","파일 탐색기");
  const title = request?.title || (request?.mode === "save" ? t("Save As","다른 이름으로 저장") :
    request && request.options & 0x20 ? t("Select Folder","폴더 선택") : t("Open","열기"));
  function tab(path?: string, first = false): FileTab {
    const [name, setTitle] = createSignal(explorer);
    return {path, title:name, setTitle, first};
  }
  const initial = tab(win.start,true);
  const [tabs, setTabs] = createSignal([initial]);
  const [current, setCurrent] = createSignal(initial);
  const [maximized, maximize] = createSignal(false);
  const [small, collapse] = createSignal(false);
  let frame!: HTMLDialogElement;
  const caption = () => request ? title : current().title();
  createEffect(caption, name => { win.setTitle(name); });
  // Closing a tab removes the focused grid. Focus its replacement as soon
  // as Solid has switched panes, before another key can land on the body.
  function focusTab() {
    if (!request && host.active() === win && frame?.isConnected)
      frame.querySelector<HTMLElement>(".es-tab:not([hidden]) .es-list")?.focus({preventScroll:true});
  }
  createEffect(current, focusTab);
  function newTab(folder?: string) {
    if (request || current().modal?.()) return;
    const next = tab(folder);
    setTabs(old => [...old, next]);
    setCurrent(next);
  }
  function selectTab(page: FileTab) {
    if (current().modal?.()) return;
    if (current() === page) focusTab();
    else setCurrent(page);
  }
  function closeTab(page: FileTab) {
    if (current().modal?.()) return;
    const list = tabs();
    if (list.length === 1) { win.close(); return; }
    const i = list.indexOf(page);
    if (current() === page) selectTab(list[i+1] ?? list[i-1]);
    setTabs(list.filter(item => item !== page));
  }
  function key(e: KeyboardEvent) {
    if (e.defaultPrevented || e.isComposing || current().modal?.()) return;
    current().shortcut?.(e);
    if (e.defaultPrevented) return;
    const k = e.key.toLowerCase();
    if (e.altKey && k === "f4" || (request && k === "escape")) win.close();
    else if (!request && e.ctrlKey && k === "t") newTab();
    else if (!request && e.ctrlKey && k === "w") closeTab(current());
    else if (!request && e.ctrlKey && k === "n") host.explorer(current().current);
    else if (!request && e.ctrlKey && k === "tab") {
      const list = tabs();
      selectTab(list[(list.indexOf(current()) + (e.shiftKey ? list.length-1 : 1)) % list.length]);
    } else if (request && k === "tab") return tabFocus(e,frame);
    else return;
    e.preventDefault();
  }
  function toggleSize() {
    if (!small() && !current().modal?.()) maximize(value => !value);
  }
  function place(x: number, y: number) {
    const bounds = frame.parentElement!;
    frame.style.left = Math.max(0,Math.min(bounds.clientWidth-frame.offsetWidth, x))+"px";
    frame.style.top = Math.max(0,Math.min(bounds.clientHeight-frame.offsetHeight, y))+"px";
  }
  function center() {
    const parent = frame.parentElement!;
    const offset = request ? 0 : ((win.id-1)%6)*18;
    place((parent.clientWidth-frame.offsetWidth)/2 + offset, (parent.clientHeight-frame.offsetHeight)/2 + offset);
  }
  function drag(e: PointerEvent, caption: HTMLElement) {
    if (e.button || (e.target as Element).closest("button") || maximized() || current().modal?.()) return;
    const x = frame.offsetLeft - e.clientX, y = frame.offsetTop - e.clientY;
    caption.setPointerCapture(e.pointerId);
    caption.onpointermove = event => place(x+event.clientX,y+event.clientY);
    caption.onlostpointercapture = () => { caption.onpointermove = null; };
  }
  onSettled(() => {
    win.element = frame;
    frame.show();
    center();
    host.raise(win);
    const observer = new ResizeObserver(() => {
      if (win.visible() && !maximized() && frame.parentElement) place(frame.offsetLeft,frame.offsetTop);
    });
    observer.observe(frame.parentElement!);
    observer.observe(frame);
    return () => { observer.disconnect(); win.element = undefined; frame.close(); };
  });
  return <dialog ref={frame} class="es-shell" lang={win.ko ? "ko" : "en"} aria-label={caption()}
    data-guest-picker={request?.mode} data-explorer={!request ? "" : undefined} data-maximized={maximized()}
    data-active={host.active() === win} data-small={small()} hidden={!win.visible()}
    onPointerDown={() => host.raise(win)} onFocusIn={() => host.raise(win)}
    onCancel={e => { e.preventDefault(); if (!current().modal?.()) win.close(); }}
    onKeyDown={key} onContextMenu={e => { if (e.target.tagName !== "INPUT") e.preventDefault(); }}>
    <div class="es-caption" inert={current().modal?.()} onPointerDown={e => drag(e,e.currentTarget)}
      onDblClick={e => { if (!e.target.closest("button")) toggleSize(); }}>
      {request ? <><FolderIcon/><span>{title}</span></> : <>
        <div class="es-tabs" role="tablist" aria-label={explorer}>
          <For each={tabs()}>{page => <div class="es-tab-title" data-current={page === current()}>
            <button title={page.title()} type="button" role="tab" aria-selected={page === current() ? "true" : "false"}
              onClick={() => selectTab(page)} onAuxClick={e => { if (e.button === 1) closeTab(page); }}>
              <FolderIcon/><span>{page.title()}</span>
            </button>
            <button type="button" aria-label={t("Close tab","탭 닫기")} onClick={() => closeTab(page)}>
              <Mark name="close" size={12}/>
            </button>
          </div>}</For>
        </div>
        <button type="button" class="es-plus" title={t("New tab (Ctrl+T)","새 탭(Ctrl+T)")} onClick={() => newTab()}>
          <Mark name="plus" size={16}/>
        </button>
      </>}
      <i class="es-space"/>
      {!request && <>
        <button type="button" aria-label={t("Minimize","최소화")} onClick={() => host.minimize(win)}><Mark name="minimize"/></button>
        <button type="button" aria-label={maximized() ? t("Restore","이전 크기로") : t("Maximize","최대화")} onClick={toggleSize}>
          <Mark name={maximized() ? "restore" : "maximize"}/>
        </button>
      </>}
      <button type="button" class="es-close" aria-label={t("Close","닫기")} onClick={() => win.close()}><Mark name="close"/></button>
    </div>
    <For each={tabs()}>{page => <FolderPane win={win} host={host} tab={page}
      active={current() === page} newTab={newTab} collapse={hide => {
        if (hide) maximize(false);
        collapse(hide);
      }} />}</For>
  </dialog>;
}

export function ExplorerTask(props: { host: FileShellHost; ko: boolean }) {
  const {host} = props;
  const instances = () => host.windows().filter(win => !win.request);
  const label = () => props.ko ? "파일 탐색기" : "File Explorer";
  const [menu, setMenu] = createSignal(false);
  function run(newWindow: boolean) {
    const list = instances();
    if (!list.length || newWindow) host.explorer();
    else if (list.length > 1) setMenu(value => !value);
    else if (host.active() === list[0]) host.minimize(list[0]);
    else host.focus(list[0]);
  }
  return <div class="es-explorer-task" onFocusOut={e => {
    if (!e.currentTarget.contains(e.relatedTarget as Node | null)) setMenu(false);
  }}>
    <button type="button" class="es-task-button" title={label()} aria-label={label()} data-file-explorer=""
      data-active={!!host.active() && !host.active()?.request} data-running={!!instances().length}
      data-stacked={instances().length>1} aria-expanded={menu() ? "true" : "false"}
      onClick={e => run(e.shiftKey)} onAuxClick={e => { if (e.button === 1) run(true); }}>
      <FolderIcon explorer/>
    </button>
    {menu() && <div class="es-explorer-picker">
      <For each={instances()}>{win => <button type="button" onClick={() => {setMenu(false); host.focus(win);}}>
        <FolderIcon/>{win.title()}
      </button>}</For>
    </div>}
  </div>;
}
