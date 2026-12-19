import type { SendCommand, ShellEvent, SurfaceOpen } from "../browser/launch";

// The standalone page uses runExecutable without ExecuteDesktop's taskbar.
// Track independent browser windows in activation order. Chrome's menus,
// tooltips and modal windows keep the runtime's normal owner handling.
export function chromeWindows(bar: HTMLElement, lang: string) {
  type Frame = SurfaceOpen & {
    button: HTMLButtonElement;
    titleObserver: MutationObserver;
    shown: boolean;
    minimized: boolean;
    order: number;
  };
  bar.setAttribute("aria-label",lang==="ko" ? "크롬 창" : "Chrome windows");
  const windows=new Map<number, Frame>();
  let order=0, front: Frame | undefined;

  function refresh() {
    const visible=[...windows.values()].filter(w=>w.shown);
    bar.hidden=visible.length<2 && !visible.some(w=>w.minimized);
    for (const w of windows.values()) {
      w.button.hidden=!w.shown;
      w.button.setAttribute("aria-pressed",String(front===w));
      w.button.toggleAttribute("data-minimized",w.minimized);
    }
  }

  function raise(w:Frame) {
    if (w.minimized || !w.shown || w.element.inert) return;
    front=w;
    w.element.style.zIndex=String(w.order=++order);
    refresh();
  }

  function activate(w: Frame, send: SendCommand) {
    if (!w.shown || w.element.inert || w.element.hasAttribute("data-dwm-cloaked")) return;
    // Wine responds to GUI_HOST_ACTIVATE on a minimized window with
    // SC_RESTORE. Wait for the style change before showing its canvas.
    if (!w.minimized) w.canvas.focus({preventScroll:true});
    send({kind:"activate",tid:w.tid,hwnd:w.hwnd});
  }

  function leave(w: Frame, send: SendCommand) {
    if (front===w) {
      front=undefined;
      const next=[...windows.values()].filter(other=>other.shown && !other.minimized &&
        !other.element.hidden && !other.element.inert && !other.element.hasAttribute("data-dwm-cloaked"))
        .sort((a,b)=>b.order-a.order)[0];
      if (next && (document.activeElement===document.body || w.element.contains(document.activeElement)))
        activate(next,send);
    }
    refresh();
  }

  function remove(w: Frame) {
    windows.delete(w.hwnd);
    w.titleObserver.disconnect();
    w.button.remove();
  }

  return (event:ShellEvent,send:SendCommand) => {
    if (event.kind==="drained" || event.kind==="processClosed") {
      for (const w of windows.values()) if (event.kind==="drained" || event.pid===w.pid) {
        if (w===front) front=undefined;
        remove(w);
      }
      refresh();
      return;
    }
    if (!("hwnd" in event)) return;
    if (event.kind==="surfaceOpen") {
      if (event.owner || (event.style&0xc00000)!==0xc00000 || (event.exStyle&0x08000080)) return;
      const button=document.createElement("button");
      const update=()=>{ button.title=button.textContent=event.canvas.getAttribute("aria-label") || "Chrome"; };
      const titleObserver=new MutationObserver(update);
      titleObserver.observe(event.canvas,{attributeFilter:["aria-label"]});
      update();
      const w:Frame={...event,button,titleObserver,shown:!!(event.style&0x10000000),
        minimized:!!(event.style&0x20000000),order:0};
      windows.set(w.hwnd,w);
      w.element.setAttribute("data-browser-window","");
      w.element.addEventListener("focusin",()=>{ if (windows.get(w.hwnd)===w) raise(w); });
      button.onclick=()=>activate(w,send);
      bar.append(button);
      if (w.shown) raise(w);
      refresh();
      return;
    }
    const w=windows.get(event.hwnd);
    if (!w) return;
    if (event.kind==="surfaceShown") {
      w.shown=true;
      raise(w);
    } else if (event.kind==="surfaceClosed" || event.kind==="surfaceHidden") {
      w.shown=false;
      if (event.kind==="surfaceClosed") remove(w);
      leave(w,send);
    } else if (event.kind==="surfaceMinimized") {
      w.minimized=event.minimized;
      w.element.hidden=w.minimized;
      if (w.minimized) leave(w,send);
      else activate(w,send);
    }
  };
}
