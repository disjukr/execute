import assert from 'node:assert/strict';
import {createClickFocus} from '../browser/click-focus.js';

const first={tid:1,hwnd:10,vk:65,flags:0,textCharacter:97};
const up={...first,flags:2};
const other={...first,hwnd:11};
let active,timeout;
const keys=[];
const click=createClickFocus(event=>{
  if (active!==event.hwnd) return false;
  keys.push(event);
  return true;
},{
  setTimeout(fn) { assert.equal(timeout,undefined); timeout=fn; return 0; },
  clearTimeout(id) { assert.equal(id,0); timeout=undefined; },
});
click.clicked(1,10);
click.key(first);
click.key(up);
assert.deepEqual(keys,[]);
active=10;
click.activated(1,10,true);
click.activated(1,10,true);
assert.deepEqual(keys,[first,up]);
assert.equal(timeout,undefined);

keys.length=0;
click.clicked(1,10);
click.key(first);
click.activated(1,10,true);
assert.deepEqual(keys,[first]); // Already focused, dispatch exactly once.

for (const discard of [
  ()=>click.activated(1,10,false), // refused or programmatic focus
  ()=>click.activated(2,10,true),
  ()=>click.activated(1,11,true),
  ()=>click.cancel(10), // hidden or destroyed
  ()=>click.cancel(), // browser focus left the surface
  ()=>click.clicked(1,11),
  ()=>click.key(other),
  ()=>timeout(),
  ()=>{for(let i=0;i<64;i++) click.key(first);},
]) {
  keys.length=0;
  active=undefined;
  click.clicked(1,10);
  click.key(first);
  discard();
  active=10;
  click.activated(1,10,true);
  assert.deepEqual(keys,[]);
  assert.equal(timeout,undefined);
}
keys.length=0;
active=undefined;
click.clicked(1,10);
click.key(first);
click.cancel(11);
click.activated(1,10,true); // server still denies input to this HWND
active=10;
click.activated(1,10,true);
assert.deepEqual(keys,[]);
console.log("Guest key transitions stay on the clicked surface during mouse activation");
