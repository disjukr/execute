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
