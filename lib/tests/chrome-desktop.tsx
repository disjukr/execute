// SPDX-License-Identifier: GPL-2.0-or-later
import { render } from "@solidjs/web";
import { ExecuteDesktop, type ExecuteDesktopProps } from "../browser/index";

// Use the product shell for manual browsing. The automated driver owns its
// own canvas coordinates and process event hooks in windows-chrome.ts.
export function mountDesktop(display: HTMLElement, status: HTMLOutputElement,
                             version: string, props: ExecuteDesktopProps) {
  const root=document.createElement("div");
  root.id="desktop";
  display.replaceWith(root);
  const ko=document.documentElement.lang==="ko";
  status.dataset.starting="";
  status.textContent=ko ? `Chrome ${version} 시작 중…` : `Starting Chrome ${version}…`;
  function report(message: string) {
    delete status.dataset.starting;
    status.textContent=message;
    const close=document.createElement("button");
    close.textContent=ko ? "닫기" : "Close";
    close.onclick=()=>{status.hidden=true;};
    status.append(close);
    status.hidden=false;
  }
  render(() => <ExecuteDesktop {...props}
    onExit={code => {
      status.hidden=true;
      if (code) report("Chrome exited with code 0x"+(code>>>0).toString(16).padStart(8,"0"));
    }}
    onError={error => report(error.message)}
  />,root);
}
