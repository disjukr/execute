// SPDX-License-Identifier: GPL-2.0-or-later
// Only used with a local English Nations Forever installation. This function
// is serialized into the page and must not capture Node or module bindings.
export function sampleSolo(canvas,rect) {
  const scratch=window.soloSample??=document.createElement("canvas");
  if (scratch.width!==790 || scratch.height!==503) {
    scratch.width=790;
    scratch.height=503;
  }
  const ctx=scratch.getContext("2d",{willReadFrequently:true});
  ctx.clearRect(0,0,790,503);
  ctx.drawImage(canvas,0,0,790,503);
  const rgb=ctx.getImageData(0,0,790,503).data;
  const count=(x,y,w,h,match)=>{
    let n=0;
    for (let j=y;j<y+h;++j) for (let i=x;i<x+w;++i) {
      const k=(790*j+i)*4;
      if (match(rgb[k],rgb[k+1],rgb[k+2])) n++;
    }
    return n;
  };
  const white=(r,g,b)=>r>=184 && g>=184 && b>=184;
  const black=(r,g,b)=>r<65 && g<65 && b<72;
  const green=(r,g,b)=>g>90 && g-r>55 && g-b>40;
  const orange=(r,g,b)=>r>168 && g>68 && g<212 && b<60;
  const gray=(r,g,b)=>r>40 && r<78 && Math.abs(r-b)<8 && Math.abs(g-b)<8;
  // Compare the approach to the first turn, away from the car and HUD.
  const road=[];
  for (let y=218;y<340;y+=12) for (let x=90;x<720;x+=22) {
    if (x>300 && x<490) continue;
    const i=(y*790+x)*4;
    road.push((rgb[i]+rgb[i+1]*2+rgb[i+2])>>2);
  }
  return {
    road,rect:[rect.x,rect.y,rect.width,rect.height],
    // Buttons alone can also be present in a loading overlay. Look for
    // each menu's own banner, panel and controls in client coordinates.
    offline:count(417,283,140,14,white)>940 && count(231,283,140,14,white)>920 && count(202,193,386,85,gray)>24000,
    profile:count(214,145,362,15,green)>3500 && count(430,341,138,12,white)>960 && count(349,255,90,49,white)>1300,
    menu:count(548,31,196,14,green)>1600 && count(12,64,30,30,green)>113,
    solo:count(276,25,428,14,green)>3700 && count(12,65,34,31,white)>72 && count(15,216,26,36,(r,g,b)=>r>150 && r-g>80)>66,
    grid:count(243,204,84,11,white)>345 && count(344,204,84,11,white)>345 && count(254,305,55,9,white)>240,
    load:count(15,66,155,31,white)>3500 && count(614,317,153,31,white)>3300,
    ready:count(640,395,16,10,orange)>80,
    rivals:count(274,125,235,15,green)>2300 && count(363,296,102,31,gray)>250 && count(80,120,155,287,black)>42000,
    // Exclude the units digit from speed. The car can idle at zero
    // indefinitely while other parts of the scene continue animating.
    timer:count(338,479,115,24,white),
    title:count(738,7,48,31,white),
    speed:count(727,479,37,24,white),
    // The wheels can already spin during countdown. Require at least two
    // distance digits as well before accepting the next road sample.
    distance:count(736,465,24,12,white),
    wheels:count(294,403,22,41,black)+count(475,403,22,41,black),
  };
}

// Use only ordinary mouse and keyboard events. Retry only while the same
// control is visible. A slow frame can consume a click before a menu is live.
export function createSoloDriver(call,capture,report,sleep) {
  const stages=report.stages={};
  let lastClick=0,stable=0,screen,held=false,previousRoad;
  const key=(key,code,windowsVirtualKeyCode,down)=>call("Input.dispatchKeyEvent",{
    type:down?"rawKeyDown":"keyUp",key,code,windowsVirtualKeyCode,nativeVirtualKeyCode:windowsVirtualKeyCode,
  });
  async function tap(name,code,value) {
    await key(name,code,value,true);
    await sleep(400);
    await key(name,code,value,false);
  }
  async function click([left,top,width,height],u,v) {
    const point={x:left+u*width,y:top+v*height};
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",...point});
    await sleep(240);
    await call("Input.dispatchMouseEvent",{type:"mousePressed",...point,button:"left",buttons:1,clickCount:1});
    await sleep(220);
    await call("Input.dispatchMouseEvent",{type:"mouseReleased",...point,button:"left",buttons:0,clickCount:1});
  }
  async function record(name,ms) {
    if (stages[name]!==undefined) return;
    stages[name]=ms;
    await capture(name);
  }
  async function release() {
    if (held) await key("ArrowUp","ArrowUp",38,false);
    held=false;
  }
  async function step({solo:s,ms,changed}) {
    if (!s) return false;
    if (stages.opponents && s.timer>235 && s.title>60 && s.wheels>900) {
      if (!held) {
        await key("ArrowUp","ArrowUp",38,true);
        held=true;
        await record("start",ms);
      } else if (!stages.accelerating && s.speed>22 && changed>75) {
        await record("accelerating",ms);
        previousRoad=s.road;
      }
    }
    if (held) {
      if (stages.accelerating && ms>stages.accelerating && changed>60 && s.timer>200 &&
          s.title>50 && s.wheels>540 && s.distance>3 && s.road.filter((v,i)=>Math.abs(v-previousRoad[i])>38).length>=20) {
        await record("drive",ms);
        await release();
        return true;
      }
      return false;
    }
    const name=s.rivals && stages.ready ? "opponents" :
      s.load && s.ready && stages.white && !stages.opponents ? "ready" :
      s.grid && stages.solo && !stages.ready ? "white" :
      s.solo && stages.menu && !stages.white ? "solo" :
      s.menu && stages.profile && !stages.solo ? "menu" :
      s.profile && stages.offline && !stages.menu ? "profile" :
      s.offline && !stages.profile ? "offline" : undefined;
    if (screen!==name) { screen=name; stable=ms; }
    if (!screen || ms-stable<400 || ms-lastClick<3000) return false;
    lastClick=ms;
    await record(screen,ms);
    switch (screen) {
      case "offline": await click(s.rect,0.617,0.579); break;
      case "profile": await click(s.rect,0.632,0.69); break;
      case "menu": case "solo": await click(s.rect,0.113,0.153); break;
      case "white": await click(s.rect,0.36,0.34); break;
      case "ready": await tap("Enter","Enter",13); break;
      case "opponents":
        await click(s.rect,0.512,0.623);
        await sleep(1200);
        await tap(" ","Space",32);
        break;
    }
    return false;
  }
  return {step,release};
}
