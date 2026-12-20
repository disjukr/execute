// DOM focus follows pointerdown synchronously. The guest first dequeues
// WM_LBUTTONDOWN and asks WM_MOUSEACTIVATE. Only that mouse activation
// may retry keys sent from the clicked surface during the transition.
export function createClickFocus(deliver, timers=globalThis) {
  let pending;
  function cancel(hwnd) {
    if (!pending || (hwnd!==undefined && hwnd!==pending.hwnd)) return;
    timers.clearTimeout(pending.timer);
    pending=undefined;
  }
  function clicked(tid,hwnd) {
    cancel();
    // A window can decline activation or stop pumping messages.
    pending={tid,hwnd,keys:[],timer:timers.setTimeout(cancel,1000)};
  }
  function key(event) {
    if (deliver(event) || !pending || pending.hwnd!==event.hwnd ||
        pending.tid!==event.tid || pending.keys.length>=64) {
      cancel();
      return;
    }
    pending.keys.push(event);
  }
  function activated(tid,hwnd,mouse) {
    const click=pending;
    cancel();
    if (mouse && click?.hwnd===hwnd && click.tid===tid)
      for (const event of click.keys) deliver(event);
  }
  return {clicked,key,activated,cancel};
}
