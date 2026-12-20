// SPDX-License-Identifier: GPL-2.0-or-later
// The window title and the search request can change while the home page
// and its autocomplete menu are still visible. Look for separate lines of
// blue or visited purple link text in the light guest browser window.
export function resultHeadings(pixels,width,height) {
  const end=Math.floor(width*0.66);
  const headings=[];
  let last=-1,rows=0;
  for (let y=190;y<height-12;y++) {
    let first=end,right=0,ink=0;
    for (let x=30;x<end;x+=2) {
      const i=4*(width*y+x), blue=pixels[i+2];
      // Closing Find leaves a lighter blue selection on the URL just
      // above the matching title. It must not displace the heading.
      if (blue>150 && pixels[i+1]<80 && blue-pixels[i]>35 && blue-pixels[i+1]>100) {
        if (!ink) first=x;
        right=x;
        ink++;
      }
    }
    // Exclude small icons, filled buttons, underlines and the blue tab.
    if (right-first<84 || ink<7 || ink*3>right-first) continue;
    if (y-last>5) rows=0;
    last=y;
    if (++rows===4 && (!headings.length || y-headings.at(-1)>=80)) headings.push(y);
  }
  return headings;
}

export function browserSearch(pixels,width,height,headings) {
  if (width<880 || height<330) return {};
  const state={};
  // The vertical divider appears when the guest's Find box has opened.
  for (let x=760;x<855;x++) {
    let ticks=0;
    for (let y=92;y<117;y++) {
      const i=4*(y*width+x);
      if (pixels[i]===211 && pixels[i+1]===227 && pixels[i+2]===253) ticks++;
    }
    if (ticks>=22) { state.find=true; break; }
  }
  // Chrome highlights the active Find match in orange. Reject a partial
  // word, small icon or two matches spanning multiple rows.
  function highlight(x0,y0,x1,y1) {
    let left=width,right=0,top=height,bottom=0,count=0;
    for (let y=y0;y<y1;y++) for (let x=x0;x<x1;x++) {
      const i=4*(width*y+x);
      if (pixels[i]===255 && pixels[i+1]===150 && pixels[i+2]===50) {
        left=Math.min(left,x);
        right=Math.max(right,x);
        top=Math.min(top,y);
        bottom=y;
        count++;
      }
    }
    const w=right-left+1,h=bottom-top+1;
    if (count && count>w*h*0.5) return {left,right,top,bottom,w,h};
  }
  if (headings) {
    // The tab title can belong to Wikipedia while DuckDuckGo is still
    // painted. Wait for Wikipedia's account links, heading rule and first
    // paragraph before sending the first wheel event.
    let controls=0,rule=0,body=0;
    for (let y=102;y<320;y++) {
      let line=0;
      for (let x=20;x<width-36;x+=2) {
        const i=4*(width*y+x),r=pixels[i],g=pixels[i+1],b=pixels[i+2];
        if (y<155 && x>675 && r<115 && g<145 && b>184 && b-r>104) controls++;
        if (y>=168 && y<258 && r>=147 && r<=184 && b-r>=9 && b-r<=27 && g>=r+2 && g<=b-2) line++;
        if (y>255 && x<500 && r<88 && g<88 && b<88) body++;
      }
      rule=Math.max(rule,line);
    }
    if (controls>=48 && rule>width/3 && body>=158) state.article=true;
    // DuckDuckGo puts the domain immediately above the link. Find
    // ko.wikipedia.org, then click only a blue title below this match.
    const box=highlight(70,190,310,height-12);
    if (!box || box.left<80 || box.left>154 || box.w<88 || box.w>126 ||
        box.h<12 || box.h>21) return state;
    const y=headings.find(row=>row-box.bottom>=10 && row-box.bottom<=30);
    if (!y || y+18>=height-12) return state;
    let left=width,right=0;
    for (let row=y-4;row<y+15;row++) for (let x=35;x<202;x++) {
      const i=4*(width*row+x),blue=pixels[i+2];
      if (blue>150 && pixels[i+1]<80 && blue-pixels[i]>35 && blue-pixels[i+1]>100) {
        left=Math.min(left,x);
        right=Math.max(right,x);
      }
    }
    if (left<78 && right-left>=92)
      state.match={x:Math.round((left+right)/2),y:y+7};
    return state;
  }
  // The empty YouTube field is drawn before the search button can
  // handle input. Inspect the logo, magnifier and focused input border.
  let logo=0,icon=0,border=0,letters=0;
  for (let y=94;y<=135;y++) for (let x=64;x<704;x++) {
    const i=4*(y*width+x), r=pixels[i],g=pixels[i+1],b=pixels[i+2];
    if (x<105 && r>225 && g<45 && b<85) logo++;
    if (x>674 && y>102 && y<130 && g<130) icon++;
    if (x>=285 && x<520 && (y<98 || y>131) && b>130 && b>g+44 && r<99) border++;
    if (x>=278 && x<=372 && y>102 && y<128 && g<85) letters++;
  }
  state.ready=logo>330 && icon>70;
  state.focused=border>300;
  state.typed=letters>110;
  // Locate "Me at the zoo" in the first title row, away from the
  // thumbnail, toolbar, channel name, description and related videos.
  const box=highlight(540,172,840,282);
  if (box && box.left>=545 && box.left<=596 && box.w>=92 && box.w<=136 && box.h>=17 && box.h<=30)
    state.match={x:Math.round((box.left+box.right)/2),y:Math.round((box.top+box.bottom)/2)};
  return state;
}
