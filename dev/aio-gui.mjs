// SPDX-License-Identifier: GPL-2.0-or-later
// AIO Graphics Test 2.3.1's interactive shell exercises different paths from
// the CLI benchmarks. An embedded renderer must also deliver its frame to D3D11.
const backends=["vk","gl","dx12","dx11","dx10","dx9","dx8","dx7","dx11"];

// Runs in Chrome. Use the accent on the active row to confirm selection, then
// sample the middle of the viewport without the HUD, sidebar, or frame graph.
export function sampleAio(wnd,canvas,rect,scratch) {
  const {width:w,height:h}=canvas;
  if (w<800 || h<500) return;
  function control(name) {
    const r=wnd.querySelector('.execute-caption [data-control="'+name+'"]')?.getBoundingClientRect();
    return r?.width ? [r.x+r.width/2,r.y+r.height/2] : undefined;
  }
  const ctx=scratch.getContext("2d");
  ctx.drawImage(canvas,252,170,w-640,h-285,0,0,64,48);
  const scene=ctx.getImageData(0,0,64,48).data;
  let colored=0,changed=0;
  const prior=window.aioScene;
  for (let i=0;i<scene.length;i+=4) {
    const r=scene[i],g=scene[i+1],b=scene[i+2];
    if (Math.max(r,g,b)-Math.min(r,g,b)>60) colored++;
    if (prior && Math.abs(prior[i]-r)+Math.abs(prior[i+1]-g)+Math.abs(prior[i+2]-b)>80) changed++;
  }
  window.aioScene=scene;
  scratch.width=5;
  scratch.height=34*8;
  ctx.drawImage(canvas,w-320,160,5,scratch.height,0,0,5,scratch.height);
  const menu=ctx.getImageData(0,0,5,scratch.height).data;
  let selected=-1;
  for (let i=0;i<8;i++) {
    let hits=0;
    for (let j=34*i*20;j<(34*i+20)*20;j+=4)
      if (menu[j+1]>menu[j]+40 && menu[j+2]>menu[j]+32) hits++;
    if (hits>=15) selected=i;
  }
  return {w,h,rect:[rect.x,rect.y,rect.width,rect.height],colored,changed,selected,
    maximize:control("maximize"),restore:control("restore"),close:control("close")};
}

export function createAioDriver(click,capture,report) {
  let stage="open",initial,start,changed=0,index=0;
  report.switches=[];
  function transition(next) {
    stage=report.stage=next;
    start=undefined;
    changed=0;
  }
  function moving({colored,changed:delta},ms) {
    if (colored<150) {
      changed=0;
      start=undefined;
      return false;
    }
    if (start===undefined) start=ms;
    else if (delta>=20) changed++;
    return changed>=4 && ms-start>=500;
  }
  return {
    async step({gui,ms}) {
      if (!gui || stage==="close") return;
      const {w,h,rect:[x,y,width,height]}=gui;
      const point=(u,v)=>[x+u*width/w,y+v*height/h];
      if (stage==="open") {
        if (!gui.maximize || !moving(gui,ms)) return;
        initial={w,h};
        report.openedMs=ms;
        transition("maximize");
        await click(gui.maximize);
      } else if (stage==="maximize") {
        if (!gui.restore || (initial.w===w && initial.h===h) || !moving(gui,ms)) return;
        report.maximizedMs=ms;
        await capture("maximized");
        transition("list");
        await click(point(w-360,54));
      } else if (stage==="list" || stage==="switch") {
        if (gui.selected<0) return;
        if (stage==="switch") {
          if (gui.selected!==backends.indexOf(backends[index]) || !moving(gui,ms)) return;
          const api=backends[index];
          report.switches.push({api,ms,changed});
          await capture((index+1)+"-"+api);
          index++;
        }
        if (index<backends.length) {
          transition("switch");
          await click(point(w-210,171+34*backends.indexOf(backends[index])));
        } else if (gui.restore) {
          transition("restore");
          await click(gui.restore);
        }
      } else if (stage==="restore") {
        if (w!==initial.w || h!==initial.h || !gui.close || !gui.maximize || !moving(gui,ms)) return;
        report.restoredMs=ms;
        await capture("restored");
        transition("close");
        await click(gui.close);
      }
    },
  };
}
