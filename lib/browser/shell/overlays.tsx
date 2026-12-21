import { createSignal, For, onSettled } from "solid-js";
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
  run: () => void;
}
export type Popup = { x: number; y: number; items: Action[]; cleanup?: () => void };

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

export function CommandMenu(props: { menu: Popup; hide: () => void }) {
  const menu = props.menu;
  let element!: HTMLDivElement;
  const buttons = () => Array.from(element.querySelectorAll<HTMLButtonElement>("button:enabled"));
  const [ready, setReady] = createSignal(false);
  const previous = document.activeElement;
  onSettled(() => {
    const bounds = element.parentElement!.getBoundingClientRect();
    element.style.left = Math.max(1, Math.min(menu.x-bounds.left, bounds.width-element.offsetWidth-2)) + "px";
    element.style.top = Math.max(1, Math.min(menu.y-bounds.top, bounds.height-element.offsetHeight-2)) + "px";
    setReady(true);
    requestAnimationFrame(() => buttons()[0]?.focus({preventScroll:true}));
    const events = new AbortController();
    const close = (e: Event) => { if (!element.contains(e.target as Node)) props.hide(); };
    document.addEventListener("pointerdown", close, {capture:true,signal:events.signal});
    window.addEventListener("blur", props.hide, {signal:events.signal});
    return () => {
      events.abort();
      menu.cleanup?.();
    };
  });
  function dismiss() {
    props.hide();
    if (previous instanceof HTMLElement && previous.isConnected) previous.focus({preventScroll:true});
  }
  return <div class="es-popup" ref={element} role="menu" data-ready={ready()} onKeyDown={e => {
    e.stopPropagation();
    if (e.key === "Escape" || e.key === "Tab") { e.preventDefault(); dismiss(); return; }
    if (!["ArrowUp","ArrowDown","Home","End"].includes(e.key)) return;
    e.preventDefault();
    const list = buttons();
    const at = list.indexOf(document.activeElement as HTMLButtonElement);
    list[e.key === "Home" ? 0 : e.key === "End" ? list.length-1 :
      (at + list.length + (e.key === "ArrowDown" ? 1 : -1)) % list.length]?.focus();
  }}>
    <For each={menu.items}>{item => <>
      {item.separate && <hr/>}
      <button type="button" role="menuitem" disabled={item.disabled} onClick={() => { dismiss(); item.run(); }}>
        <span>{item.checked ? <Mark name="tick"/> : item.icon && <Mark name={item.icon}/>}</span>
        <span>{item.text}</span>{item.key && <small>{item.key}</small>}
      </button>
    </>}</For>
  </div>;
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
