// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {resultHeadings} from "./chrome-search.mjs";

function page() {
  const width=1035,height=738;
  const pixels=new Uint8ClampedArray(width*height*4).fill(255);
  function line(left,top,length,rows,stride=1,color=[26,13,171]) {
    for (let y=top;y<top+rows;y++) for (let x=left;x<left+length;x+=stride)
      pixels.set(color,4*(width*y+x));
  }
  return {line,read:()=>resultHeadings(pixels,width,height)};
}

test("navigation, autocomplete and sidebars do not count as search results",()=>{
  const {line,read}=page();
  line(60,160,300,18,4); // navigation
  line(520,200,100,32); // filled button
  line(80,244,300,2); // underline
  line(56,282,24,22,4); // icon
  line(60,320,400,14,4,[50,50,50]); // body text
  line(740,470,240,18,4); // sidebar
  assert.deepEqual(read(),[]);
});

test("separate link headings survive wrapping and visited link colors",()=>{
  const {line,read}=page();
  line(62,300,320,20,4);
  line(62,327,180,20,4);
  assert.deepEqual(read(),[303]);
  line(62,470,300,20,6,[108,0,162]);
  assert.deepEqual(read(),[303,473]);
});
