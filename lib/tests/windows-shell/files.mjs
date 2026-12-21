import assert from "node:assert/strict";

export async function checkFileShell({call, evaluate, until, visit, capture = async () => {}}) {
  const get = sel => "document.querySelector(" + JSON.stringify(sel) + ")";
  const read = (sel,prop) => evaluate(get(sel) + "?." + prop);
  const ready = selector => until(async () => {
    const result = await evaluate(get("#result") + "?.value || ''");
    if (result) throw Error("Guest ended before " + selector + " (" + result + ")");
    return await read(selector, "getClientRects().length");
  });
  const click = async (selector, count=1, modifiers=0, button="left") => {
    await ready(selector);
    const point = await evaluate(`(() => {
      const el = ${get(selector)};
      el.scrollIntoView({block:"nearest", inline:"nearest"});
      const rect = el.getBoundingClientRect();
      return {x:rect.left+Math.min(rect.width/2, 42), y:rect.top+rect.height/2};
    })()`);
    await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
    for (let i=1; i<=count; i++) for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent", {type, ...point, button, modifiers, clickCount:i, buttons:type==="mousePressed" ? button==="right" ? 2 : 1 : 0});
  };
  async function key(key, windowsVirtualKeyCode, modifiers=0) {
    for (const type of ["rawKeyDown","keyUp"]) await call("Input.dispatchKeyEvent",
      {type, key, code:key.length===1 ? "Key"+key.toUpperCase() : key, windowsVirtualKeyCode, modifiers});
  }
  const type = async (text, replace=true) => {
    if (replace) await key("a",65,2);
    await call("Input.insertText", {text});
  };
  const open = 'dialog[data-guest-picker="open"][open]';
  const save = 'dialog[data-guest-picker="save"][open]';
  const folder = '.es-tab[data-kind="folder"]';
  const explorer = 'dialog[data-explorer][open]';
  const page = ".es-tab:not([hidden]) ";
  const item = name => page + '[data-entry=' + JSON.stringify(name) + ']';
  const tree = name => page + '.es-tree-folder[title=' + JSON.stringify(name) + ']';
  const entries = () => evaluate("Array.from(document.querySelectorAll(" + JSON.stringify(page+"[data-entry]") + "), el => el.dataset.entry)");
  const selected = () => evaluate("Array.from(document.querySelectorAll(" + JSON.stringify(page+'[data-entry][aria-selected="true"]') + "), el => el.dataset.entry)");
  const path = () => read(page + "[data-folder]", "textContent");
  const dialogReady = async selector => {
    await ready(selector + ' [data-entries][aria-busy="false"]');
    await until(() => evaluate("document.activeElement?.matches('[data-filename]')"));
  };
  const root = "C:\\Sample";
  await visit("windows-shell.html?dialogs");
  await dialogReady(open);
  assert.deepEqual(await entries(), ["Documents","Pictures","Notes.txt","README.txt"]);
  assert.ok(await read(".execute-window","inert"));
  assert.equal(await path(),root);
  const geometry = await evaluate(`(() => {
    const frame = document.querySelector(".es-tab").getBoundingClientRect();
    return [".es-tab",".es-navigation",".es-band",".es-list","[data-filename]","[data-filter]","[data-choose]","[data-cancel]"].map(sel => {
      const r = document.querySelector(sel).getBoundingClientRect();
      return [r.left-frame.left,r.top-frame.top,r.width,r.height];
    });
  })()`);
  assert.deepEqual(geometry, [[0,0,944,501],[0,0,944,55],[0,55,944,31],[160,86,784,332],
    [207,429,520,24],[739,429,188,23],[739,458,88,26],[839,458,88,26]]);
  await capture("execute-open");
  await click(item("Documents"),2);
  await ready(item("한글.txt"));
  assert.equal(await path(), root + "\\Documents");
  await click("[data-up]");
  await ready(item("Notes.txt"));
  await evaluate(`(() => {
    const s = document.querySelector("[data-filter]");
    s.value = "2";
    s.dispatchEvent(new Event("change", {bubbles:true}));
  })()`);
  await click(item("Example.csv"));
  assert.equal(await read("[data-filename]","value"),"Example.csv");
  await click("[data-choose]");
  await dialogReady(save);
  assert.equal(await read("[data-filename]","value"),"Notes.txt");
  await capture("execute-save");
  await click(".es-folders-toggle");
  assert.equal(await read(".es-browse","hidden"),true);
  await until(() => evaluate("document.querySelector('.es-shell').clientHeight < 300"));
  await click(".es-folders-toggle");
  await until(() => evaluate("document.querySelector('.es-shell').clientHeight > 300"));
  await click("[data-choose]");
  await ready("[data-keep]");
  await capture("execute-replace");
  await click("[data-keep]");
  await click("[data-choose]");
  await click("[data-replace]");
  await dialogReady(folder);
  assert.deepEqual(await entries(), ["Documents","Pictures"]);
  await capture("execute-folder");
  await click(item("Documents"));
  await click("[data-choose]");
  await dialogReady(".es-tab[data-kind=open]");
  await click(item("Pictures"),2);
  await until(async () => (await entries())[0]?.startsWith("1-한국어"));
  const names = await entries();
  await click(item(names[0]));
  await key("a",65,2);
  assert.deepEqual(await selected(),names);
  await capture("execute-multiple");
  await click("[data-choose]");
  await ready(item("Notes.txt"));
  await dialogReady(".es-tab[data-kind=open]");
  await key("Escape",27);
  const code = await until(() => evaluate("document.querySelector('#result')?.value"));
  assert.equal(code,"42","IFileDialog result paths, filter index and cancellation");
  assert.equal(await evaluate("!!document.querySelector('[data-guest-picker]')"),false);
  console.log("Guest COM Open, Save As, overwrite confirmation, folder picking, cancellation and client geometry passed");
  await visit("windows-shell.html?explorer");
  await click("[data-file-explorer]");
  await ready(item("Notes.txt"));
  assert.deepEqual(await entries(), ["Documents","Pictures","Example.csv","Notes.txt","README.txt"]);
  assert.equal(await path(),root);
  await capture("execute-explorer");
  await click(item("Notes.txt"));
  await click(item("README.txt"),1,2);
  assert.deepEqual(await selected(),["Notes.txt","README.txt"]);
  await click(item("Example.csv"),1,8);
  assert.deepEqual(await selected(),["Example.csv","Notes.txt","README.txt"]);
  await key("Home",36);
  await key("Enter",13);
  await ready(item("한글.txt"));
  assert.equal(await path(),root+"\\Documents");
  await key("ArrowLeft",37,1);
  await ready(item("Notes.txt"));
  await key("ArrowRight",39,1);
  await ready(item("한글.txt"));
  await key("ArrowUp",38,1);
  await ready(item("Notes.txt"));
  await click(item("Notes.txt"),2);
  assert.equal(await read("#result","dataset.opened"),root+"\\Notes.txt");
  await key("f",70,2);
  await type("readme");
  assert.deepEqual(await entries(),["README.txt"]);
  await key("Escape",27);
  await click(item("Notes.txt"));
  await key("c",67,2);
  await click(item("Documents"),2);
  await ready(item("한글.txt"));
  await key("v",86,2);
  await ready(item("Notes.txt"));
  await click(item("Notes.txt"));
  await key("F2",113);
  await ready(".es-rename");
  await type("복사본.txt");
  await key("Enter",13);
  await ready(item("복사본.txt"));
  await click(item("복사본.txt"),1,0,"right");
  await ready(".es-popup");
  assert.ok(await evaluate("document.activeElement.matches('.es-popup button')"));
  await capture("execute-menu");
  await key("Escape",27);
  assert.equal(await evaluate("!!document.querySelector('.es-popup')"),false);
  await click(item("복사본.txt"));
  await key("Delete",46);
  await click("[data-keep]");
  await click(item("복사본.txt"));
  await key("Delete",46);
  await click("[data-replace]");
  await until(async () => !(await entries()).includes("복사본.txt"));
  await click(page + '.es-band button[title="새 폴더"]');
  await ready(".es-rename");
  await type("Work");
  await key("Enter",13);
  await ready(item("Work"));
  await click(item("Work"));
  await key("t",84,2);
  await ready(item("Notes.txt"));
  assert.equal(await evaluate("document.querySelectorAll('[role=tab]').length"),2);
  await capture("execute-tabs");
  await key("w",87,2);
  await ready(item("Work"));
  assert.equal(await path(),root+"\\Documents");
  await key("l",76,2);
  await until(() => evaluate("document.activeElement?.matches('.es-path-input')"));
  await type("C:\\Elsewhere");
  await key("Enter",13);
  await ready(".es-message");
  assert.equal(await path(),root+"\\Documents");
  await click("[data-replace]");
  await click(tree(root));
  await ready(item("Notes.txt"));
  await click('.es-heading [role=columnheader]');
  assert.deepEqual(await entries(),["Pictures","Documents","README.txt","Notes.txt","Example.csv"]);
  await click('[aria-label="최대화"]');
  await until(() => evaluate("document.querySelector('.es-shell').clientWidth === document.querySelector('.execute-workarea').clientWidth"));
  await click('[aria-label="최소화"]');
  assert.equal(await read(explorer,"hidden"),true);
  await click("[data-file-explorer]");
  assert.equal(await read(explorer,"hidden"),false);
  await click(".es-close");
  assert.equal(await evaluate("!!document.querySelector('[data-explorer]')"),false);
  console.log("Explorer navigation, selection, search, typed paths, tabs, file operations and window controls passed");

  for (const view of [64,32]) {
    await visit("windows-shell.html?ext"+view);
    await click("[data-file-explorer]");
    await ready(item("Notes.txt"));
    const command = '.es-popup [data-shell-command="3"]';
    const markers = () => evaluate("document.querySelector('#result').markers");
    const released = async (files,background) => {
      const expected = [view,files,background];
      await until(async () => {
        const error = await read("#result","value");
        if (error) throw Error(error);
        const [,record] = await markers();
        return JSON.stringify(record) === JSON.stringify(expected);
      });
      await until(() => evaluate("!document.querySelector('.execute-window')"));
      assert.equal(await read("#result","value"),"");
    };

    await click(item("Notes.txt"),1,0,"right");
    await ready(command);
    assert.equal(await read(command,"textContent"),"Inspect selection");
    assert.equal(await read('.es-popup [data-shell-command="1"]',"disabled"),true);
    assert.equal(await evaluate("!!document.querySelector('.execute-task')"),false);
    await capture("extension-"+view);
    await key("Escape",27);
    await released(1,0);
    assert.deepEqual((await markers())[0],[]);

    await click(item("Notes.txt"));
    await click(item("README.txt"),1,2);
    await click(item("Notes.txt"),1,8,"right");
    await ready('.es-popup button[aria-haspopup="menu"]');
    await key("End",35);
    await key("ArrowRight",39);
    await ready(command);
    assert.equal(await read(command,"textContent"),"Inspect both");
    await capture("extension-sub-"+view);
    await key("ArrowLeft",37);
    await until(() => evaluate("document.querySelectorAll('.es-popup').length === 1"));
    await key("ArrowRight",39);
    await click(command);
    await released(2,0);
    assert.deepEqual((await markers())[0],[view,2,0]);

    await click("[data-entries]",1,0,"right");
    await ready(command);
    assert.equal(await read(command,"textContent"),"Folder action");
    await click(command);
    await released(0,1);
    assert.deepEqual((await markers())[0],[view,0,1]);
    console.log("PE"+view+" shell extension selection, cancellation, submenu, invocation and release passed");
  }
}
