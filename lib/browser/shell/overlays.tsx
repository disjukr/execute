import { createSignal, For, onCleanup, onSettled, Show } from "solid-js";
import type { MenuItem } from "../launch";
import type { MenuHost } from "./extensions";
import { ShellButton } from "../shell-button";
import type { Text } from "./labels";
import { Mark, type MarkName } from "./icons";

export interface Action {
  text: string;
  key?: string;
  icon?: MarkName;
  checked?: boolean;
  disabled?: boolean;
  separate?: boolean;
  children?: Action[];
  command?: number;
  run?: () => void;
}
export type Popup = {
  x: number; y: number; items: Action[];
  extend?: (signal: AbortSignal, offer: MenuHost["offer"]) => void;
};

export interface Prompt {
  title: string;
  text: string;
  yes?: string;
  no?: string;
  run?: () => void;
  keep?: () => void;
}

export function tabFocus(e: KeyboardEvent, frame: HTMLElement) {
  if (e.key !== "Tab") return;
  const controls = Array.from(frame.querySelectorAll<HTMLElement>(
    "button:enabled, input:enabled, select:enabled, [tabindex='0']"
  )).filter(el => el.tabIndex >= 0 && el.getClientRects().length > 0 && !el.closest("[inert]"));
  const index = controls.indexOf(document.activeElement as HTMLElement);
  if (index < 0 || (e.shiftKey ? index === 0 : index === controls.length-1)) {
    e.preventDefault();
    controls[e.shiftKey ? controls.length-1 : 0]?.focus();
  }
}

function guestActions(items: MenuItem[], separate = false) {
  const actions: Action[] = [];
  for (const item of items) {
    const flags = item.flags ?? 0;
    if (flags & 0x800) { separate = true; continue; }
    const [text,key] = item.text.replace(/&&|&/g, token => token === "&&" ? "&" : "").split("\t");
    if (!text) continue;
    const children = item.children?.length ? guestActions(item.children) : undefined;
    actions.push({text,key,separate,children,checked:!!(flags & 8),disabled:!!(flags & 3) ||
      (!children?.length && !item.id),command:item.id});
    separate = false;
  }
  return actions;
}

export function CommandMenu(props: { menu: Popup; hide: () => void }) {
  const {menu} = props;
  const previous = document.activeElement;
  const events = new AbortController();
  const panels = new Set<HTMLElement>();
  const [extra, setExtra] = createSignal<Action[]>([]);
  let pending: ((id: number) => void) | undefined;
  function reply(id: number) {
    const send = pending;
    pending = undefined;
    send?.(id);
  }
  onCleanup(() => {
    events.abort();
    reply(0);
  });
  onSettled(() => {
    document.addEventListener("pointerdown", e => {
      for (const panel of panels) if (panel.contains(e.target as Node)) return;
      props.hide();
    }, {capture:true,signal:events.signal});
    window.addEventListener("blur", props.hide, {signal:events.signal});
    menu.extend?.(events.signal,(items,send) => {
      if (events.signal.aborted) return send(0);
      const actions = guestActions(items,true);
      if (!actions.length) return send(0);
      pending = send;
      setExtra(actions);
    });
  });
  function dismiss() {
    props.hide();
    if (previous instanceof HTMLElement && previous.isConnected) previous.focus({preventScroll:true});
  }
  type Branch = {item: Action; anchor: HTMLButtonElement; keyboard: boolean; back: () => void};
  function Level(level: {branch?: Branch}) {
    const {branch} = level;
    let element!: HTMLDivElement;
    const [child,setChild] = createSignal<Branch>();
    const buttons = () => Array.from(element.querySelectorAll<HTMLButtonElement>("button:enabled"));
    function open(item: Action, anchor: HTMLButtonElement, keyboard: boolean) {
      if (item.disabled || !item.children?.length) return setChild(undefined);
      const back = () => { setChild(undefined); anchor.focus({preventScroll:true}); };
      setChild({item,anchor,keyboard,back});
    }
    function position() {
      const bounds = element.offsetParent?.getBoundingClientRect();
      if (!bounds) return;
      const box = branch?.anchor.getBoundingClientRect();
      let x = box ? box.right + 3 : menu.x;
      if (box && x + element.offsetWidth > bounds.right) x = box.left - element.offsetWidth - 3;
      const y = box ? box.top - 4 : menu.y;
      element.style.left = Math.max(1, Math.min(x-bounds.left, bounds.width-element.offsetWidth-2))+"px";
      element.style.top = Math.max(1, Math.min(y-bounds.top, bounds.height-element.offsetHeight-2))+"px";
    }
    onSettled(() => {
      panels.add(element);
      position();
      // Registered handlers may add rows after the first paint. Keep the
      // menu in the client area without replacing or refocusing its buttons.
      const resize = new ResizeObserver(position);
      resize.observe(element);
      if (!branch || branch.keyboard) buttons()[0]?.focus({preventScroll:true});
      return () => { resize.disconnect(); panels.delete(element); };
    });
    function key(e: KeyboardEvent) {
      e.stopPropagation();
      if (e.key === "Tab" || e.key === "Escape" || (branch && e.key === "ArrowLeft")) {
        e.preventDefault();
        if (branch && e.key !== "Tab") branch.back(); else dismiss();
        return;
      }
      const list = buttons();
      const at = list.indexOf(document.activeElement as HTMLButtonElement);
      if (e.key === "ArrowRight" && list[at]?.hasAttribute("aria-haspopup")) {
        e.preventDefault();
        list[at].click();
        return;
      }
      if (!["ArrowUp","ArrowDown","Home","End"].includes(e.key)) return;
      e.preventDefault();
      setChild(undefined);
      list[e.key === "Home" ? 0 : e.key === "End" ? list.length-1 :
        (at + list.length + (e.key === "ArrowDown" ? 1 : -1)) % list.length]?.focus();
    }
    return <>
      <div class="es-popup" role="menu" ref={element} onKeyDown={key} onScroll={() => setChild(undefined)}>
        <For each={branch ? branch.item.children : [...menu.items,...extra()]}>{item => <>
          {item.separate && <hr/>}
          <button type="button" role="menuitem" data-shell-command={item.command} disabled={item.disabled}
            aria-haspopup={item.children ? "menu" : undefined}
            aria-expanded={item.children ? child()?.item === item ? "true" : "false" : undefined}
            onPointerEnter={e => open(item,e.currentTarget,false)}
            onClick={e => {
              if (item.children) return open(item,e.currentTarget,true);
              reply(item.command ?? 0);
              dismiss();
              item.run?.();
            }}>
            <span>{item.checked ? <Mark name="tick"/> : item.icon && <Mark name={item.icon}/>}</span>
            <span>{item.text}</span>{item.key && <small>{item.key}</small>}
            {item.children && <Mark name="next" size={12}/>}
          </button>
        </>}</For>
      </div>
      <Show when={child()} keyed>{value => <Level branch={value}/>}</Show>
    </>;
  }
  return <Level/>;
}

export function Message(props: { prompt: Prompt; dismiss: () => void; t: Text }) {
  const {prompt, t} = props;
  let panel!: HTMLDivElement, first!: HTMLButtonElement;
  onSettled(() => { first.focus(); });
  function keep() { props.dismiss(); prompt.keep?.(); }
  function accept() { props.dismiss(); prompt.run?.(); }
  return <div class="es-block">
    <div ref={panel} class="es-message" role="alertdialog" aria-modal="true" aria-label={prompt.title}
      onKeyDown={e => {
        e.stopPropagation();
        if (e.key === "Escape") { e.preventDefault(); keep(); }
        else tabFocus(e,panel);
      }}>
      <div class="es-caption"><span>{prompt.title}</span>
        <button type="button" class="es-close" aria-label={t("Close","닫기")} onClick={keep}><Mark name="close"/></button>
      </div>
      <div class="es-message-text"><Mark name="info" size={26}/><div>{prompt.text}</div></div>
      <div class="es-actions">
        <ShellButton primary ref={el => { first = el; el.dataset.replace = ""; }} onClick={accept}>
          {prompt.yes ?? t("OK","확인")}
        </ShellButton>
        {prompt.run && <ShellButton ref={el => { el.dataset.keep = ""; }} onClick={keep}>
          {prompt.no ?? t("Cancel","취소")}
        </ShellButton>}
      </div>
    </div>
  </div>;
}
