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
      if (blue>150 && blue-pixels[i]>35 && blue-pixels[i+1]>100) {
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

// Runs inside the launcher on a light, unscaled Windows Chrome window.
// The empty field is drawn before the search button can handle input.
export function videoSearch(pixels,width,height) {
  if (width<880 || height<330) return {};
  let logo=0,icon=0,border=0,letters=0;
  for (let y=94;y<=135;y++) for (let x=64;x<704;x++) {
    const i=4*(y*width+x), r=pixels[i],g=pixels[i+1],b=pixels[i+2];
    if (x<105 && r>225 && g<45 && b<85) logo++;
    if (x>674 && y>102 && y<130 && g<130) icon++;
    if (x>=285 && x<520 && (y<98 || y>131) && b>130 && b>g+44 && r<99) border++;
    if (x>=278 && x<=372 && y>102 && y<128 && g<85) letters++;
  }
  const state={ready:logo>330 && icon>70,focused:border>300,typed:letters>110};
  // The vertical divider appears when the guest's Find box has opened.
  for (let x=760;x<855;x++) {
    let ticks=0;
    for (let y=92;y<117;y++) {
      const i=4*(y*width+x);
      if (pixels[i]===211 && pixels[i+1]===227 && pixels[i+2]===253) ticks++;
    }
    if (ticks>=22) { state.find=true; break; }
  }
  // Chrome highlights the active Find match in orange. Accept a match
  // the size of "Me at the zoo" in the first title row, away from the
  // thumbnail, toolbar, channel name, description and related videos.
  let left=width,right=0,top=height,bottom=0,count=0;
  for (let y=172;y<282;y++) for (let x=540;x<840;x++) {
    const i=4*(width*y+x);
    if (pixels[i]===255 && pixels[i+1]===150 && pixels[i+2]===50) {
      left=Math.min(x,left);
      right=Math.max(x,right);
      top=Math.min(y,top);
      bottom=y;
      count++;
    }
  }
  const w=right-left+1,h=bottom-top+1;
  if (left>=545 && left<=596 && w>=92 && w<=136 && h>=17 && h<=30 && count>w*h*0.5)
    state.match={x:Math.round((left+right)/2),y:Math.round((top+bottom)/2)};
  return state;
}
