// SPDX-License-Identifier: GPL-2.0-or-later
import {test} from "node:test";
import assert from "node:assert/strict";
import {resultHeadings,browserSearch} from "./chrome-search.mjs";

function page() {
  const width=1035,height=738;
  const pixels=new Uint8ClampedArray(width*height*4).fill(255);
  function line(left,top,length,rows,stride=1,color=[26,13,171]) {
    for (let y=top;y<top+rows;y++) for (let x=left;x<left+length;x+=stride)
      pixels.set(color,4*(width*y+x));
  }
  return {line,read:()=>resultHeadings(pixels,width,height),video:()=>browserSearch(pixels,width,height),
    wiki:()=>browserSearch(pixels,width,height,resultHeadings(pixels,width,height))};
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
  line(82,261,220,17,6,[51,103,209]); // Selected URL after closing Find.
  line(62,300,320,20,4);
  line(62,327,180,20,4);
  assert.deepEqual(read(),[303]);
  line(62,470,300,20,6,[108,0,162]);
  assert.deepEqual(read(),[303,473]);
});

test("a Wikipedia result needs a matching domain and its own visible title",()=>{
  const {line,wiki}=page(),orange=[255,150,50];
  line(824,92,1,25,1,[211,227,253]);
  line(125,261,100,17,1,orange);
  line(42,466,355,20,4);
  assert.deepEqual(wiki(),{find:true});
  line(42,294,355,20,4);
  assert.deepEqual(wiki().match,{x:120,y:304});
  line(125,431,100,17,1,orange);
  assert.equal(wiki().match,undefined);
  for (const [x,y,w,h] of [[125,261,34,17],[360,261,102,17],[125,205,102,17],[125,261,102,28]]) {
    const other=page();
    other.line(42,294,355,20,4);
    other.line(x,y,w,h,1,orange);
    assert.equal(other.wiki().match,undefined);
  }
});

test("Wikipedia navigation waits for the article header and body to replace the results",()=>{
  const {line,wiki}=page();
  line(50,294,355,20,4);
  line(50,510,260,20,4);
  assert.equal(wiki().article,undefined);
  line(794,111,170,9,2,[51,102,204]);
  line(24,220,968,1,1,[162,169,177]);
  assert.equal(wiki().article,undefined);
  line(38,270,232,13,4,[30,30,30]);
  assert.equal(wiki().article,true);
});

test("YouTube waits for a painted search button, focus and input",()=>{
  const {line,video}=page();
  line(72,104,29,20,1,[255,0,34]);
  assert.deepEqual(video(),{ready:false,focused:false,typed:false});
  line(682,107,11,9,1,[10,10,10]);
  assert.equal(video().ready,true);
  for (const y of [95,134]) line(285,y,235,1,1,[20,90,210]);
  assert.equal(video().focused,true);
  line(282,104,81,12,3,[40,40,40]);
  assert.equal(video().typed,true);
});

test("only an active Find match in the first video title row qualifies",()=>{
  const {line,video}=page(), orange=[255,150,50];
  line(824,92,1,25,1,[211,227,253]);
  assert.equal(video().find,true);
  line(555,105,110,20,1,orange);
  line(555,294,110,20,1,orange);
  line(140,207,110,20,1,orange);
  line(556,203,24,22,1,orange);
  assert.equal(video().match,undefined);
  line(556,203,108,22,1,orange);
  line(562,205,96,17,3,[30,30,30]);
  assert.deepEqual(video().match,{x:610,y:214});
  line(556,243,108,22,1,orange);
  assert.equal(video().match,undefined);
});
