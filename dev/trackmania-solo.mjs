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
    pause:count(223,155,345,16,green)>4100 && count(230,335,135,12,white)>1000 &&
      count(430,335,130,12,white)>900 && count(223,179,345,39,gray)>10500,
    quitSelected:count(475,334,36,15,green)>12,
    confirm:count(202,220,378,32,gray)>9900 && count(233,258,142,12,white)>950 &&
      count(423,258,130,12,white)>900,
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

// Measure copies to the driving window's canvas. Game ticks can be paced
// and the 100 ms menu probe can miss frames. Neither measures delivery.
async function measureDrive(call,duration,sleep) {
  const start=await call("Runtime.evaluate",{expression:`(() => {
    const canvas=document.querySelector(".execute-window canvas");
    const ctx=canvas.getContext("2d");
    const draw=ctx.drawImage;
    const frames=[];
    const first=performance.now();
    ctx.drawImage=function(image,...args) {
      const result=draw.call(this,image,...args);
      if (image instanceof ImageBitmap && this.globalCompositeOperation==="copy" && canvas.isConnected)
        frames.push(performance.now()-first);
      return result;
    };
    window.stopDriveMeter=()=>{
      const elapsedMs=performance.now()-first;
      delete ctx.drawImage;
      delete window.stopDriveMeter;
      return {elapsedMs,frames,width:canvas.width,height:canvas.height};
    };
  })()`});
  if (start.exceptionDetails) throw Error(start.exceptionDetails.exception?.description);
  await sleep(duration);
  const end=await call("Runtime.evaluate",{expression:"window.stopDriveMeter()",returnByValue:true});
  if (end.exceptionDetails) throw Error(end.exceptionDetails.exception?.description);
  const {elapsedMs,frames,width,height}=end.result.value;
  const gaps=frames.slice(1).map((t,i)=>t-frames[i]).sort((a,b)=>a-b);
  const percentile=q=>gaps[Math.ceil(q*gaps.length)-1] ?? null;
  return {width,height,elapsedMs,frames:frames.length,fps:1000*frames.length/elapsedMs,
    medianMs:percentile(0.5),p90Ms:percentile(0.9),worstMs:gaps.at(-1) ?? null};
}

// Use only ordinary mouse and keyboard events. Retry only while the same
// control is visible. A slow frame can consume a click before a menu is live.
export function createSoloDriver(call,capture,report,sleep,driveMs=0) {
  const stages=report.stages={};
  let lastClick=0,stable=0,screen,held=false,previousRoad,pauseClick;
  const key=(key,code,windowsVirtualKeyCode,down)=>call("Input.dispatchKeyEvent",{
    type:down?"rawKeyDown":"keyUp",key,code,windowsVirtualKeyCode,nativeVirtualKeyCode:windowsVirtualKeyCode,
  });
  async function tap(name,code,value) {
    await key(name,code,value,true);
    await sleep(400);
    await key(name,code,value,false);
  }
  async function pointAt([left,top,width,height],u,v) {
    const point={x:left+u*width,y:top+v*height};
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",...point});
    return point;
  }
  async function click(rect,u,v) {
    const point=await pointAt(rect,u,v);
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
    if (!s) return;
    if (stages.drive) {
      // Use the in-game controls to release the race, the device, and the
      // window class. A crash during shutdown must fail this test too.
      const next=s.confirm && stages.home ? "quit" :
        s.menu && stages.returned ? "home" :
        s.grid && s.solo && stages.pause ? "returned" :
        s.pause ? "pause" :
        !stages.pause && s.timer>180 && s.title>45 ? "leave" : undefined;
      if (screen!==next) { screen=next; stable=ms; }
      if (!next || ms-stable<550 || ms-lastClick<3500) return;
      await record(next,ms);
      if (next==="pause") {
        // A motion and click received in one poll can select the previous
        // button. Wait for Quit to highlight. The game holds the old frame
        // during track teardown, so don't queue clicks over the next menu.
        if (!s.quitSelected) {
          await pointAt(s.rect,0.625,0.677);
          lastClick=ms;
          return;
        }
        if (pauseClick && ms-pauseClick<60000) return;
        await click(s.rect,0.625,0.677);
        pauseClick=ms;
      }
      else if (next==="quit") await click(s.rect,0.383,0.525);
      else await tap("Escape","Escape",27);
      lastClick=ms;
      return;
    }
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
        try {
          if (driveMs) {
            report.drive=await measureDrive(call,driveMs,sleep);
            await capture("driven");
          }
        } finally { await release(); }
        lastClick=ms;
      }
      return;
    }
    const name=s.rivals && stages.ready ? "opponents" :
      s.load && s.ready && stages.white && !stages.opponents ? "ready" :
      s.grid && stages.solo && !stages.ready ? "white" :
      s.solo && stages.menu && !stages.white ? "solo" :
      s.menu && stages.profile && !stages.solo ? "menu" :
      s.profile && stages.offline && !stages.menu ? "profile" :
      s.offline && !stages.profile ? "offline" : undefined;
    if (screen!==name) { screen=name; stable=ms; }
    if (!screen || ms-stable<400 || ms-lastClick<3000) return;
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
  }
  return {step,release};
}
