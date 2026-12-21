import { createEffect, createSignal, For, onCleanup, onSettled, Show } from "solid-js";
import { ShellButton } from "../shell-button";
import { fileTransfers } from "./commands";
import { FileList } from "./file-list";
import type { FileShellHost, FileWindow } from "./host";
import { FileIcon, Mark } from "./icons";
import { caption, formatDate, formatSize, localeText, problemText, typeName } from "./labels";
import { Navigation, Tool, Tree } from "./navigation";
import { CommandMenu, Message, type Action, type Popup, type Prompt } from "./overlays";
import { defaultExtension, selectPaths, selectionText, withExtension } from "./selection";
import { createFolderView } from "./view";
import { leaf, samePath, ShellError, type ShellItem } from "./workspace";

export type FileTab = {
  path?: string;
  first: boolean;
  title: () => string;
  setTitle: (text:string) => void;
  current?: string;
  address?: () => void;
  search?: () => void;
  shortcut?: (event: KeyboardEvent) => void;
  modal?: () => boolean;
};

interface PaneProps {
  host: FileShellHost;
  win: FileWindow;
  tab: FileTab;
  active: boolean;
  newTab: (folder: string) => void;
  collapse: (hide: boolean) => void;
}

export function FolderPane(props: PaneProps) {
  const {win, tab, host} = props, {request, workspace, notify, ko} = win;
  const t = localeText(ko), save = request?.mode === "save";
  const [menu, setMenu] = createSignal<Popup | undefined>(undefined);
  const [prompt, setPrompt] = createSignal<Prompt | undefined>(undefined);
  const [accepting, setAccepting] = createSignal(false);
  const [details, setDetails] = createSignal(false);
  const [collapsed, setCollapsed] = createSignal(false);
  const [showTree, setShowTree] = createSignal(true);
  const [filename,setFilename] = createSignal("");
  let pane!: HTMLDivElement, input: HTMLInputElement | undefined;
  let restore: HTMLElement | undefined;
  const lifetime = new AbortController();
  const {signal} = lifetime;
  const abort = () => lifetime.abort();
  win.signal.addEventListener("abort",abort,{once:true,signal});
  onCleanup(abort);
  let typed = true;
  const view = createFolderView({workspace, places:win.places, request, notify, ko, problem, changed(items,moved) {
    if (moved) {
      tab.current = view.folder();
      if (!save && !typed) setFilename("");
    }
    if (!request) return;
    if (notify) {
      const paths = items.map(item => item.path);
      if (!paths.length && view.folders && view.folder()) paths.push(view.folder());
      if (!paths.length && save && moved && view.history().stack.length === 1 && request.filename) {
        try { paths.push(workspace.child(view.folder(),leaf(request.filename))); }
        catch { /* An application can suggest an incomplete name. */ }
      }
      void notify({type:"selectionChange",paths});
    }
    const matching = items.filter(item => (item.kind === "directory") === view.folders);
    if (matching.length) {
      setFilename(selectionText(matching));
      typed = false;
    } else if (!save && !typed) setFilename("");
  }});
  const transfer = fileTransfers(host, view, t, problem);
  const initial = tab.first ? win.initial : undefined;
  const chooseLabel = () => request?.okLabel ? caption(request.okLabel) :
    view.folders ? t("Select Folder","폴더 선택") :
    save && view.selection()[0]?.kind !== "directory" ? t("Save","저장(S)") : t("Open","열기(O)");
  function message(value: Prompt) {
    if (signal.aborted) return;
    setMenu(undefined);
    restore = document.activeElement instanceof HTMLElement ? document.activeElement : undefined;
    setPrompt(value);
  }
  function dismiss() {
    setPrompt(undefined);
    const el = restore;
    restore = undefined;
    requestAnimationFrame(() => {
      if (signal.aborted || prompt()) return;
      if (el?.isConnected) el.focus({preventScroll:true});
      else focusList();
    });
  }
  function problem(error: unknown) {
    if (signal.aborted) return;
    message({title:win.title(), text:problemText(t,error instanceof ShellError ? error.code : "denied")});
  }
  function focusList() { pane.querySelector<HTMLElement>(".es-list")?.focus({preventScroll:true}); }
  function chooseInput() { input?.focus(); input?.select(); }
  function suggest() {
    if (!input || !view.rows().length) return;
    const bounds = input.getBoundingClientRect();
    const names = view.rows().map(item => ({
      text:item.name, run:() => {
        view.select(item);
        if (item.kind === "directory") void view.navigate(item.path);
        chooseInput();
      },
    }));
    setMenu({x:bounds.left,y:bounds.top - Math.min(names.length*30+10, pane.offsetHeight/2),items:names});
  }
  function collapse() {
    const hide = !collapsed();
    setCollapsed(hide);
    props.collapse(hide);
    if (hide) chooseInput();
  }
  async function start() {
    try {
      if (notify && request?.filterIndex) await notify({type:"typeChange",filterIndex:request.filterIndex});
      if (signal.aborted) return;
      const suggested = request?.folder || tab.path || win.start;
      const folder = initial?.folder ?? await workspace.start(suggested);
      if (signal.aborted) return;
      const ready = await view.navigate(folder, initial ? {select:initial.items,edit:initial.edit} : undefined);
      if (signal.aborted) return;
      if (!ready && initial) { win.close(); return; }
      if (request?.filename) {
        const name = leaf(request.filename);
        setFilename(save ? withExtension(name,request,request.filterIndex) : name);
      }
      requestAnimationFrame(() => {
        if (signal.aborted) return;
        if (tab.first) win.ready(ready);
        if (!props.active || prompt() || initial?.edit || host.active() !== win) return;
        if (request) chooseInput();
        else focusList();
      });
    } catch (error) {
      if (initial) win.close();
      else problem(error);
    }
  }
  onSettled(() => { void start(); });
  createEffect(() => props.active && win.visible(), active => { if (!active) setMenu(undefined); });
  createEffect(() => view.folder(), path => {
    setMenu(undefined);
    tab.current = path;
  });
  createEffect(view.title, title => { if (title) tab.setTitle(title); });
  function changeType(index: number) {
    if (!request) return;
    if (save) {
      const name = filename();
      const old = defaultExtension(request, view.filterIndex());
      const base = old && name.toLowerCase().endsWith("." + old.toLowerCase()) ? name.slice(0,-1-old.length) : name;
      setFilename(withExtension(base,request,index));
    }
    if (index !== view.filterIndex()) void notify?.({type:"typeChange",filterIndex:index});
    view.changeFilter(index);
  }
  async function accept(path?: string, confirmed?: string) {
    if (!request || accepting() || view.busy() || signal.aborted) return;
    setAccepting(true);
    try {
      const first = view.selection()[0];
      const text = path ?? (first?.kind === "directory" && !view.folders ? first.path : filename());
      let result = await selectPaths(workspace,request,{folder:view.folder(), text,
        index:view.filterIndex(), confirmed},signal);
      if (signal.aborted) return;
      if (result.kind === "overwrite" && notify) {
        const decision = await notify({type:"overwrite",path:result.path});
        if (signal.aborted || decision === "refuse" || decision === "close") return;
        if (decision === "accept") result = await selectPaths(workspace,request,{folder:view.folder(),
          text:result.path, index:view.filterIndex(), confirmed:result.path},signal);
      }
      if (result.kind === "navigate") {
        await view.navigate(result.path);
        focusList();
      } else if (result.kind === "filter") {
        view.changeFilter(view.filterIndex(),result.pattern);
      } else if (result.kind === "overwrite") {
        const name = leaf(result.path);
        message({title:t("Confirm Save As","다른 이름으로 저장 확인"),
          text:t(name + " already exists.\nDo you want to replace it?",name + " 파일이 이미 있습니다.\n바꾸시겠습니까?"),
          yes:t("Yes","예(Y)"), no:t("No","아니요(N)"), run:() => void accept(result.path,result.path)});
      } else if (result.kind === "selected") {
        const decision = await notify?.({type:"fileOk",selection:result});
        if (signal.aborted || decision === "close") return;
        if (decision === "refuse") chooseInput();
        else win.close(result);
      }
    } catch (error) { problem(error); }
    finally { setAccepting(false); }
  }
  function open(item: ShellItem) {
    if (item.kind === "directory") {
      void view.navigate(item.path);
      focusList();
    } else if (request) void accept(view.selection().length > 1 ? undefined : item.path);
    else void win.open(item.path).catch(problem);
  }
  function rename() {
    if (view.selection().length === 1) view.edit(view.selection()[0]);
  }
  const removable = () => view.selection().length > 0 && view.selection().every(item =>
    item.kind === "directory" ? workspace.fs.removeDirectory : workspace.fs.deleteFile);
  function remove() {
    const selected = view.selection();
    if (!removable()) return;
    const subject = selected.length === 1 ? "“" + selected[0].name + "”" : selected.length + t(" items","개 항목");
    message({title:t("Delete","삭제"), text:t("Permanently delete " + subject + "?", subject + "을(를) 영구적으로 삭제하시겠습니까?"),
      yes:t("Delete","삭제"), run:() => {
        void (async () => {
          try {
            for (const item of selected) {
              if (signal.aborted) return;
              await workspace.remove(item);
            }
          } catch (error) { problem(error); }
          finally { void view.refresh(); }
        })();
      }});
  }
  function properties(item: ShellItem) {
    message({title:item.name+t(" Properties"," 속성"), text:[
      item.path, typeName(t,item), item.kind === "file" ? formatSize(item.size,ko) : "",
      formatDate(item.lastWriteTime,ko),
    ].filter(Boolean).join("\n")});
  }
  function at(button: HTMLElement, items: Action[]) {
    const box = button.getBoundingClientRect();
    setMenu({x:box.left,y:box.bottom+2,items});
  }
  function showView(button: HTMLElement) {
    at(button,[
      {text:t("Details","자세히"),checked:view.layout()==="details",run:() => view.setLayout("details")},
      {text:t("Large icons","큰 아이콘"),checked:view.layout()==="icons",run:() => view.setLayout("icons")},
      {text:t("Navigation pane","탐색 창"),checked:showTree(),run:() => setShowTree(old => !old), separate:true},
      {text:t("Details pane","세부 정보 창"),checked:details(),run:() => setDetails(old => !old)},
      {text:t("Hidden items","숨긴 항목"),checked:view.hidden(),run:view.toggleHidden,separate:true},
    ]);
  }
  function actions(item?: ShellItem): Action[] {
    const actions: Action[] = [];
    if (item) {
      actions.push({text:t("Open","열기"),key:"Enter",run:() => open(item)});
      if (!request && item.kind === "directory") actions.push(
        {text:t("Open in new tab","새 탭에서 열기"),run:() => props.newTab(item.path)},
        {text:t("Open in new window","새 창에서 열기"),run:() => host.explorer(item.path)});
      actions.push(
        {text:t("Cut","잘라내기"),key:"Ctrl+X",icon:"cut",separate:true,disabled:!transfer.canCut(),run:() => transfer.copy(true)},
        {text:t("Copy","복사"),key:"Ctrl+C",icon:"copy",disabled:!transfer.canCopy(),run:() => transfer.copy(false)},
        {text:t("Rename","이름 바꾸기"),key:"F2",icon:"rename",disabled:!view.editable(item) || view.selection().length!==1,run:rename},
        {text:t("Delete","삭제"),key:"Del",icon:"delete",disabled:!removable(),run:remove},
        {text:t("Properties","속성"),key:"Alt+Enter",icon:"info",separate:true,run:() => properties(item)});
    } else {
      actions.push({text:t("Refresh","새로 고침"),icon:"refresh",key:"F5",run:() => void view.refresh()},
        {text:t("New folder","새 폴더"),icon:"plus",key:"Ctrl+Shift+N",separate:true,
          disabled:!workspace.fs.createDirectory, run:() => view.edit("new")},
        {text:t("Paste","붙여넣기"),key:"Ctrl+V",icon:"paste",disabled:!transfer.canPaste(),run:() => void transfer.paste()});
    }
    if (view.multiple) actions.push({text:t("Select all","모두 선택"),key:"Ctrl+A",separate:true,run:view.selectAll});
    return actions;
  }
  tab.modal = () => !!prompt();
  tab.shortcut = (e: KeyboardEvent) => {
    if (e.defaultPrevented || e.isComposing || prompt()) return;
    const key = e.key.toLowerCase();
    const ctrl = e.ctrlKey && !e.altKey;
    const editing = e.target instanceof HTMLInputElement || e.target instanceof HTMLSelectElement;
    const item = view.selection()[0];
    if (e.altKey && key === "arrowleft") void view.travel(view.history().index-1);
    else if (e.altKey && key === "arrowright") void view.travel(view.history().index+1);
    else if (e.altKey && key === "enter" && item) properties(item);
    else if (e.altKey && key === "arrowup" || key === "backspace" && !editing) void view.up();
    else if (key === "f5" || ctrl && key === "r") void view.refresh();
    else if (ctrl && key === "l" || e.altKey && key === "d" || key === "f4") tab.address?.();
    else if ((ctrl && (key === "f" || key === "e")) || key === "f3") tab.search?.();
    else if (ctrl && e.shiftKey && key === "n") view.edit("new");
    else if (ctrl && !editing && key === "c") transfer.copy(false);
    else if (ctrl && !editing && key === "x") transfer.copy(true);
    else if (ctrl && !editing && key === "v") void transfer.paste();
    else if (request && key === "arrowdown" && e.target === input) suggest();
    else if (request && e.altKey && key === "n") chooseInput();
    else if (request && e.altKey && (save ? key === "s" : key === "o")) void accept();
    else if (request && key === "enter" && !(e.target instanceof HTMLButtonElement) && !view.editing()) void accept();
    else if (key === "escape" && !request) view.clear();
    else return;
    e.preventDefault();
  };
  function grip(event: PointerEvent, el: HTMLElement) {
    const start = event.clientX, size = pane.querySelector<HTMLElement>(".es-tree")!.offsetWidth;
    el.setPointerCapture(event.pointerId);
    el.onpointermove = e => pane.style.setProperty("--tree", Math.max(60,Math.min(pane.offsetWidth-150,size+e.clientX-start))+"px");
    el.onlostpointercapture = () => { el.onpointermove=null; };
  }
  function organize(button: HTMLElement) { at(button,actions(view.selection()[0])); }
  function contextMenu(x: number, y: number, item: ShellItem | undefined, extended: boolean) {
    // Let the right-click selection settle before taking the immutable
    // selection snapshot shared by the built-in and guest commands.
    queueMicrotask(() => {
      if (signal.aborted || !props.active) return;
      const selection = {folder:view.folder(),items:item ? view.selection() : [],extended};
      if (item && !selection.items.some(entry => samePath(entry.path,item.path))) return;
      setMenu({x,y,items:actions(item),extend:(lifetime,offer) => host.contextMenu(selection,lifetime,offer)});
    });
  }
  const active = () => view.selection()[0];
  return <div ref={pane} class="es-tab" hidden={!props.active}
    data-collapsed={collapsed()} data-kind={request ? view.folders ? "folder" : request.mode : "explorer"}>
    <div class="es-tab-inner" inert={!!prompt()}>
      <div class="es-browse" hidden={collapsed()}>
        <Navigation view={view} ko={ko} picker={!!request}
          register={(address,search) => { tab.address = address; tab.search = search; }}
          locations={(button,items) => at(button,items.map(item => ({text:item.path,run:item.run,checked:item.active})))}/>
        <div class="es-band">
          {request ? <>
            <button class="es-organize" type="button" onClick={e => organize(e.currentTarget)}>
              {t("Organize","구성")}<span class="es-triangle"/>
            </button>
            <button type="button" disabled={!workspace.fs.createDirectory} onClick={() => view.edit("new")}>
              {t("New folder","새 폴더")}
            </button>
            <span class="es-space"/>
            <button type="button" class="es-views" aria-label={t("Change your view","보기 변경")}
              onClick={e => showView(e.currentTarget)}><Mark name={view.layout() === "details" ? "list" : "icons"} size={14}/>
              <span class="es-triangle"/></button>
            <Tool icon="pane" title={t("Details pane","세부 정보 창")} active={details()} run={() => setDetails(value => !value)}/>
            <button class="es-help" type="button" aria-label={t("Help","도움말")} onClick={() =>
              message({title:t("Keyboard shortcuts","바로 가기 키"),
                text:t("Alt+Up    Parent folder\nCtrl+L    Address\nCtrl+F    Search\nF2    Rename\nF5    Refresh",
                  "Alt+위쪽    상위 폴더\nCtrl+L    주소\nCtrl+F    검색\nF2    이름 바꾸기\nF5    새로 고침")})}>?</button>
          </> : <>
            <Tool icon="plus" title={t("New folder","새 폴더")} label={t("New folder","새 폴더")}
              disabled={!workspace.fs.createDirectory} run={() => view.edit("new")}/>
            <i/>
            <Tool icon="cut" title={t("Cut","잘라내기")} disabled={!transfer.canCut()} run={() => transfer.copy(true)}/>
            <Tool icon="copy" title={t("Copy","복사")} disabled={!transfer.canCopy()} run={() => transfer.copy(false)}/>
            <Tool icon="paste" title={t("Paste","붙여넣기")} disabled={!transfer.canPaste()} run={() => void transfer.paste()}/>
            <Tool icon="rename" title={t("Rename","이름 바꾸기")} disabled={!view.editable(active()) || view.selection().length !== 1} run={rename}/>
            <Tool icon="delete" title={t("Delete","삭제")} disabled={!removable()} run={remove}/>
            <i/>
            <Tool icon="sort" title={t("Sort","정렬")} label={t("Sort","정렬")} run={button => at(button,[
              {text:t("Name","이름"),checked:view.sort().column==="name",run:() => view.orderBy("name")},
              {text:t("Date modified","수정한 날짜"),checked:view.sort().column==="date",run:() => view.orderBy("date")},
              {text:t("Type","유형"),checked:view.sort().column==="kind",run:() => view.orderBy("kind")},
              {text:t("Size","크기"),checked:view.sort().column==="size",run:() => view.orderBy("size")},
            ])}/>
            <Tool icon="list" title={t("View","보기")} label={t("View","보기")} run={showView}/>
            <Tool icon="more" title={t("See more","자세히")} run={organize}/>
            <span class="es-space"/>
            <Tool icon="pane" title={t("Details","세부 정보")} label={t("Details","세부 정보")}
              active={details()} run={() => setDetails(value => !value)}/>
          </>}
        </div>
        <div class="es-main">
          {showTree() && <><Tree view={view} ko={ko} picker={!!request}/>
            <div class="es-divider" onPointerDown={e => grip(e,e.currentTarget)}/></>}
          <FileList view={view} ko={ko} picker={!!request} open={open} rename={rename} remove={remove}
            menu={contextMenu}/>
          {details() && <aside class="es-details">
            <Show when={active()} keyed fallback={<strong>{view.title()}</strong>}>{item => <>
              <FileIcon item={item} place={view.place(item.path)?.icon} large/><strong>{view.displayName(item)}</strong>
              {typeName(t,item)}<br/>{formatSize(item.size,ko)}<br/>{formatDate(item.lastWriteTime,ko)}
            </>}</Show>
          </aside>}
        </div>
      </div>
      {request ? <div class="es-form">
        <div class="es-fields">
          <label class="es-filename">
            <span>{request.filenameLabel ? caption(request.filenameLabel) : view.folders ? t("Folder:", "폴더:") :
              t("File name:", "파일 이름(N):")}</span>
            <input type="text" ref={el => { input = el; }} data-filename="" aria-label={t("File name","파일 이름")}
              value={filename()} autocomplete="off" spellcheck={false}
              onInput={e => { typed = true; view.clear(); setFilename(e.currentTarget.value); }} />
            {!view.folders && <button class="es-suggest" type="button" tabindex={-1}
              aria-label={t("File names","파일 이름 목록")} aria-haspopup="menu"
              disabled={!view.rows().length} onClick={suggest}><Mark name="down" size={13}/></button>}
          </label>
          {!view.folders && !!request.filters.length && <label class="es-type">
            {save && <span>{t("Save as type:", "파일 형식(T):")}</span>}
            <select data-filter="" value={String(view.filterIndex())} aria-label={t("File type", "파일 형식")}
              onChange={e => changeType(+e.currentTarget.value)}>
              <For each={request.filters}>{filter =>
                <option value={String(request.filters.indexOf(filter)+1)}>{filter.name}</option>
              }</For>
            </select>
          </label>}
        </div>
        <div class="es-actions">
          {save && <button class="es-folders-toggle" type="button" onClick={collapse}>
            <Mark name="down" size={13}/>{collapsed() ? t("Browse Folders","폴더 표시") : t("Hide Folders","폴더 숨기기")}
          </button>}
          <ShellButton primary ref={el => { el.dataset.choose=""; }} disabled={view.busy() || accepting()}
            onClick={() => void accept()}>{chooseLabel()}</ShellButton>
          <ShellButton ref={el => { el.dataset.cancel=""; }} onClick={() => win.close()}>{t("Cancel","취소")}</ShellButton>
        </div>
      </div> : <div class="es-status">
        <span>{view.rows().length + t(" items","개 항목")}</span>
        {!!view.selection().length && <span>{view.selection().length + t(" selected","개 항목 선택함")}</span>}
        <span class="es-space"/>
        <Tool title={t("Details view","자세히 보기")} icon="list" active={view.layout()==="details"}
          run={() => view.setLayout("details")}/>
        <Tool title={t("Large icons","큰 아이콘")} icon="icons" active={view.layout()==="icons"}
          run={() => view.setLayout("icons")}/>
      </div>}
    </div>
    <Show when={props.active && win.visible() && menu()} keyed>{value =>
      <CommandMenu menu={value} hide={() => setMenu(undefined)}/>}</Show>
    <Show when={prompt()} keyed>{value => <Message prompt={value} t={t} dismiss={dismiss}/>}</Show>
  </div>;
}
