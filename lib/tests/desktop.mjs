// Run against the demo and PE fixtures produced by the runtime test build.
import assert from "node:assert/strict";
import { checkShellButtons } from "./windows-shell/check.mjs";
import { checkFileShell } from "./windows-shell/files.mjs";
import { builtHeapCases } from "./kernelbase-heap-allocation/cases.mjs";
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { pulmuImageKey } from "../browser/pe.js";
import { basename, join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { fixtureServer, withDesktopBrowser } from "./desktop-browser.mjs";

const dir = process.env.EXECUTE_TEST_BUILD_DIR
  ? resolve(process.env.EXECUTE_TEST_BUILD_DIR)
  : resolve(import.meta.dirname, "../../build/windows-tests");
const pinnedProperties = new Map();
if (process.env.EXECUTE_PINNED_WIN32U_PE && process.env.EXECUTE_PINNED_NTDLL_PE) {
  pinnedProperties.set("/tests/guestrt-win32u.dll", process.env.EXECUTE_PINNED_WIN32U_PE);
  pinnedProperties.set("/tests/guestrt-ntdll.dll", process.env.EXECUTE_PINNED_NTDLL_PE);
}
const server = fixtureServer(dir, pinnedProperties);
// Use a separate origin for PE32 and opt-out runs to rule out a cached
// compiler worker or an existing launch profile from the AMD64 tests.
const jitOnlyServer = fixtureServer(dir);
function watchCompiler(origin) {
  const requests = new Set();
  origin.on("request", ({url}) => {
    const name = url.match(/\/(pulmu-worker\.js|pulmu\.wasm)(?:\?|$)/)?.[1];
    if (name) requests.add(name);
  });
  return requests;
}
const defaultRequests = watchCompiler(server), jitOnlyRequests = watchCompiler(jitOnlyServer);
await withDesktopBrowser([server, jitOnlyServer], async ({ call, evaluate, until, profile }) => {
  for (const arch of ["x64", "x86"]) {
    const origin = arch === "x64" ? server : jitOnlyServer;
    await call("Page.navigate", {url: `http://127.0.0.1:${origin.address().port}/tests/windows-shell.html?${arch}`});
    assert.equal(await until(() => evaluate(`location.search === "?${arch}" && document.querySelector("#result")?.value`)),
      "42", arch + " guest push button");
  }
  assert.deepEqual(defaultRequests, new Set(["pulmu-worker.js", "pulmu.wasm"]));
  assert.equal(jitOnlyRequests.size, 0, "PE32 should not start the AMD64 compiler");
  console.log("Untraced AMD64 launches load Pulmu by default and PE32 skips the compiler");
  console.log("Themed and classic buttons, clipping, UI cues, focus and click notifications passed");
  await checkShellButtons({call, evaluate, until});
  await checkFileShell({call, evaluate, until, async visit(page) {
    const url = `http://127.0.0.1:${server.address().port}/tests/${page}`;
    await call("Page.navigate", {url});
    await until(() => evaluate(`location.href === ${JSON.stringify(url)} && document.readyState === "complete"`));
  }});
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html`});
  assert.equal(await until(() => evaluate("!location.search && document.querySelector('#result')?.textContent")), "42");
  await call("Emulation.setFocusEmulationEnabled", {enabled:false});
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?wasapi`});
  await until(() => evaluate("location.search==='?wasapi' && document.querySelector('#result')?.textContent==='Click to start audio'"));
  await mouse("mousePressed",10,10);
  await mouse("mouseReleased",10,10);
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent")), "42");
  console.log("WASAPI shared endpoint, stereo PCM delivery and WinMM MIDI callbacks passed");
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?shell-move`});
  assert.equal(await until(() => evaluate("location.search==='?shell-move' && document.querySelector('#result')?.textContent")), "42");
  console.log("Shell file move, progress callbacks and filename validation passed");
  if (process.env.EXECUTE_TEST_PID_REUSE==="1") {
    // Filling Wine's ID pool starts over 500 workers sequentially.
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?file-lifetime`});
    assert.equal(await until(() => evaluate(
      "location.search==='?file-lifetime' && document.querySelector('#result')?.textContent"),1800), "42");
    console.log("A recycled Wine process ID has fresh file handles and directory notifications");
  }
  for (const scope of ["process", "thread"]) {
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?pointer-devices=${scope}`});
    const pointerPoint=await until(() => evaluate(`(() => {
      const guest = [...document.querySelectorAll('.execute-window')].find(node =>
        node.querySelector('.execute-caption')?.textContent.includes('Pointer source'));
      // The opening scale transform changes the pixel under a fixed mouse
      // between press and release. Test both events on a stationary window.
      if (guest?.getAnimations().some(a=>a.id==='window-open' && a.playState==='running')) return;
      const rect = guest?.querySelector('canvas')?.getBoundingClientRect();
      return rect?.width > 0 && rect.height > 0 &&
        {x:rect.left+rect.width/2,y:rect.top+rect.height/2};
    })()`));
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",...pointerPoint});
    // The guest class style controls whether the second press becomes
    // WM_LBUTTONDBLCLK. Both presses must still promote to WM_POINTERDOWN.
    for (const clickCount of [1,2])
      for (const type of ["mousePressed","mouseReleased"])
        await call("Input.dispatchMouseEvent",{type,...pointerPoint,button:"left",clickCount});
    for (const type of ["rawKeyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key:"ArrowRight",code:"ArrowRight",windowsVirtualKeyCode:39});
    assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), "42");
  }
  // The print probe runs the same foreground XInput checks as the first page.
  await call("Emulation.setFocusEmulationEnabled", {enabled:true});
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?print`});
  assert.equal(await until(() => evaluate(
    "location.search === '?print' && (document.querySelector('#result')?.dataset.print || document.querySelector('#result')?.textContent)",
  )), "verified");
  await call("Emulation.setFocusEmulationEnabled", {enabled:false});
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?throw`});
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), String(0xe06d7363));
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?purecall`});
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), "44");
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?fail-fast`});
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), String(0xc0000602));
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?stowed-fail-fast`});
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), String(0xc0000602));
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?message-box`});
  await until(() => evaluate("document.querySelector('dialog[open] strong')?.textContent === 'Guest question'"));
  assert.equal(await evaluate("document.activeElement.textContent"),"No");
  await evaluate(`{
    const start=AudioBufferSourceNode.prototype.start;
    AudioBufferSourceNode.prototype.start=function (...args) {
      if (this.buffer?.sampleRate===16000 && this.buffer?.length===1600 &&
          this.buffer.getChannelData(0).some(sample=>sample!==0)) window.messageBellPlayed=true;
      return start.apply(this,args);
    };
  }`);
  await evaluate("[...document.querySelectorAll('dialog[open] button')].find(x=>x.textContent==='No').click()");
  await until(() => evaluate("document.querySelector('dialog[open] p')?.textContent === 'Cancel with Escape.'"));
  assert.equal(await until(() => evaluate("window.messageBellPlayed")),true);
  await call("Input.dispatchKeyEvent",{type:"keyDown",key:"Escape",code:"Escape",windowsVirtualKeyCode:27});
  await call("Input.dispatchKeyEvent",{type:"keyUp",key:"Escape",code:"Escape",windowsVirtualKeyCode:27});
  assert.equal(await until(() => evaluate("document.querySelector('#result')?.textContent || undefined")), "42");

  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shell-pidl-relationship`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shell-pidl-relationship' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.equal(await evaluate("JSON.parse(document.querySelector('#status').dataset.pidlStats).length"), 6);
  console.log("Shell32 ordinal parent and child suffix operations use guest Unicode PIDLs in Chromium without host lookup");
  for (const mode of ["extension-settings", "extension-settings-unavailable"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visited=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    const open='open:Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced';
    assert.deepEqual(visited,mode === "extension-settings" ?
      [...Array.from({length:8},()=>[open,"read:HideFileExt"]).flat(),open] : []);
  }
  console.log("Shell32 ordinal #68 reads only the opt-in guest extension setting in Chromium");
  for (const mode of ["known-folder-item", "known-folder-item-unavailable"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visited=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    const docs="E:\\Docs";
    const file=suffix=>docs+"\\"+suffix;
    assert.deepEqual(visited,mode === "known-folder-item" ?
      [docs,docs,file("日本語.txt"),file("Nested\\資料"),file("Gone.txt"),file("Denied.txt")] : []);
  }
  console.log("Shell32 builds real known-folder and Unicode child COM items from the guest registry and filesystem in Chromium");
  for (const mode of ["known-folder-pidl", "known-folder-pidl-unavailable"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visited=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    const open="open:Software\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
    assert.deepEqual(visited,mode === "known-folder-pidl" ?
      ["C:\\windows",open,"read:Public",open,"read:Public","E:\\共有\\Public",
       "C:\\windows",open,"read:Public","E:\\共有\\Public",open,"read:Public"] : []);
  }
  console.log("Guest known-folder ID lists and items preserve real scoped physical ancestry in Chromium");
  for (const mode of ["clone-special","clone-special-unavailable"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visited=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    assert.deepEqual(visited,mode==="clone-special" ?
      ["Roaming","Roaming","Missing","Missing","Denied","NotDirectory"].map(part=>"E:\\Workspaces\\共有\\"+part) : []);
  }
  console.log("Shell32 #89 returns only real existing guest folder identities with scoped allocation in Chromium");
  for (const mode of ["desktop-folder","desktop-folder-unavailable","desktop-browse","desktop-browse32"]) {
    await call("Page.navigate",{
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(()=>evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visited=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    const root="E:\\Workspace\\Desktop", album=root+"\\資料";
    const dir="C:\\Guest\\Projects", file="C:\\Guest\\Test.txt", missing="C:\\Guest\\Missing";
    assert.deepEqual(visited,mode==="desktop-folder" ?
      [dir,dir,dir,file,file,missing,root,root,album,root,album,root,root] : []);
  }
  console.log("Shell32 Desktop root and its scoped physical children retain real COM identities in Chromium");
  for (const mode of [0,1]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?bind-object&mode=${mode}`,
    });
    assert.equal(await until(()=>evaluate(
      `location.search === '?bind-object&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const parent="C:\\Workspace\\Projects", child=parent+"\\資料";
    const file="C:\\Workspace\\Note.txt", denied="C:\\Workspace\\Denied";
    assert.deepEqual(await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)"),
      mode ? [parent,file,denied,parent,child,child,file,denied] : []);
  }
  console.log("Shell32 BindToObject uses genuine canonical Desktop/relative folder and guest COM in Chromium");
  for (const mode of [0,1]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?item-with-parent&mode=${mode}`,
    });
    assert.equal(await until(()=>evaluate(
      `location.search === '?item-with-parent&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const root="C:\\Workspace\\Projects", target=root+"\\資料.txt";
    const gone=root+"\\Gone.txt", denied=root+"\\Denied.txt", nested=root+"\\Nested\\Leaf.txt";
    const other="C:\\Workspace\\Other";
    const visits=await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
    assert.deepEqual(visits,mode ? [
      root,root,target,gone,denied,nested,other,target,target,root,gone,root,denied,root,target,
      root,target,root,target,root,
    ] : []);
  }
  console.log("Shell32 child items keep their own combined PIDL and reject unverified parents in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/kernelbase-pathcch.html`,
  });
  assert.equal(await until(() => evaluate(
    "location.pathname.endsWith('/kernelbase-pathcch.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  )), "42,42,42,42,42,42");
  console.log("Chromium executes Wine KernelBase path and string helpers through direct and API-set imports");
  for (const mode of ["drive-type", "drive-type-unavailable", "security-zone"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const roots=await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    if (mode==="security-zone") {
      assert.deepEqual(roots,["Program Files\\Test.dll","Download.dll","Unknown","Denied","Bogus","Folder"]
        .map(name=>"C:\\"+name).concat("C:\\","C:\\Download.dll","D:\\","G:\\"));
      continue;
    }
    assert.deepEqual(roots,mode==="drive-type" ? [..."ABCDEFGHIJ"].map(letter=>letter+":\\") : []);
  }
  console.log("Chromium drive metadata reports authorized roots without inferring types for unclassified or denied roots");
  for (const mode of [0,1]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?single-array&mode=${mode}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === '?single-array&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )), "Exit code 42");
    const visits=await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
    assert.deepEqual(visits,mode ? ["C:\\Tools\\日本.ExE"] : []);
  }
  console.log("Guest Shell32 retains and enumerates a real single item without reconstructing it in Chromium");
  for (const mode of [0,2]) {
    await call("Page.navigate",{
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?path-ordinal&mode=${mode}`,
    });
    assert.equal(await until(()=>evaluate(
      `location.search === '?path-ordinal&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    )),"Exit code 42");
    const visits=await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
    assert.deepEqual(visits,mode ? ["C:\\Tools\\日本.ExE","C:\\Tools","C:\\Tools","C:\\Tools\\日本.ExE",
      "C:\\Tools\\missing.exe","C:\\Denied\\blocked.txt"] : []);
  }
  console.log("Shell32 #28 reports scoped in/out attributes and guest task allocator ownership in Chromium");
  for (const binding of ["bind-folder-parent","bind-folder-parent-ex"]) {
    for (const mode of [0,1]) {
      await call("Page.navigate", {
        url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?${binding}&mode=${mode}`,
      });
      assert.equal(await until(()=>evaluate(
        `location.search === '?${binding}&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
      )), "Exit code 42");
      const visits=await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
      assert.deepEqual(visits,mode ? ["C:\\Root\\Projects\\日本語.txt","C:\\Root\\Projects",
        "C:\\Root\\Projects\\Next\\Grand.txt","C:\\Root\\Projects\\Next"] : []);
    }
    console.log(binding==="bind-folder-parent-ex" ?
      "Shell32 ParentEx forwards a live IBindCtx without rerouting scoped filesystem providers in Chromium" :
      "Shell32 binds real scoped parent folders and borrows the original child pointer in Chromium");
  }
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?x87`,
  });
  assert.equal(await until(() =>
    evaluate("document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("AMD64 CreateThread starts with an empty x87 stack before the first FLD1");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?file-section`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?file-section' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Read-only file sections survive handle closure and preserve the file cursor in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shared-code`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shared-code' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Shared x64 blocks revalidate unaligned words, tails and cross-page instructions");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/pulmu.html') && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const pulmu = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(pulmu.retired) > 0, "Pulmu must run guest instructions");
  assert.ok(Number(pulmu.ready || pulmu.pending) > 0, "Expected a verified startup translation");
  assert.ok(pulmu.compiled.split(",").includes("pdata"), "Expected the containing AMD64 function");
  assert.equal(pulmu.backward, "yes", "The hot interior entry must cover its earlier return path");
  assert.equal(pulmu.profiled, "yes");
  assert.ok(await evaluate("window.pulmuStats().cache.stored > 0"), "Expected a hot module in IndexedDB");
  console.log("Pulmu executed", pulmu.retired, "AMD64 instructions in a PE with unwind metadata");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?warm`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?warm' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const warm = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(warm.retired) > 0 && Number(warm.charged) >= Number(warm.retired) &&
    warm.compiled.split(",").includes("profile"),
    "Expected an AMD64 translation from the preceding launch profile");
  const cached = await evaluate("window.pulmuStats().cache");
  assert.ok(cached.disk > 0 && cached.disk <= cached.lookups, "Expected a verified persisted module");
  console.log("Reused", cached.disk, "Pulmu modules across launches");
  // Corrupt only this fixture's binaries. Keep its startup hints intact.
  // A fresh worker must compile the mapped code and repair the bad rows.
  const damaged = await call("Runtime.evaluate", {awaitPromise:true, returnByValue:true,
    expression:"(" + (image => new Promise((resolve,reject) => {
      const request = indexedDB.open("execute-pulmu");
      request.onerror = () => reject(request.error);
      request.onsuccess = () => {
        const db = request.result;
        const tx = db.transaction("modules","readwrite");
        let count = 0;
        const scan = tx.objectStore("modules").openCursor(IDBKeyRange.bound([image],[image,[]]));
        scan.onsuccess = () => {
          const cursor = scan.result;
          if (!cursor) return;
          const row = cursor.value;
          row.wasm[0] ^= 1;
          cursor.update(row);
          ++count;
          cursor.continue();
        };
        tx.oncomplete = () => { db.close(); resolve(count); };
        tx.onabort = () => reject(tx.error);
      };
    })).toString() + ")(" + JSON.stringify(pulmuImageKey(readFileSync(join(dir,"tests/pulmu.exe")))) + ")"});
  assert.ok(damaged.result.value > 0);
  await call("Page.navigate", {url:`http://127.0.0.1:${server.address().port}/tests/pulmu.html?repair`});
  assert.equal(await until(() => evaluate(
    "location.search === '?repair' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"
  )), "Exit code 42");
  const repaired = await evaluate("window.pulmuStats().cache");
  assert.ok(repaired.stored > 0 && repaired.disk < repaired.lookups, "Expected a cache miss and repair");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?threads`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?threads' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.ok(Number(await evaluate("document.querySelector('#status').dataset.threads")) >= 2);
  async function checkAttribution() {
    const threads = await evaluate("window.pulmuThreads()");
    assert.ok(threads.some(t => t.entries > 0));
    for (const t of threads) assert.equal(t.attributed,t.retired,t.thread);
  }
  await checkAttribution();
  const {misses, invalidated} = await evaluate("({...document.querySelector('#status').dataset})");
  // Both sum and its interior loop may cover the changed immediate.
  // Budget or TLB misses do not invalidate a translation.
  assert.ok(Number(invalidated) > 0 && Number(invalidated) <= 2 && Number(invalidated) <= Number(misses),
    "An obsolete function should retire on its first mismatch");
  console.log("Multiple Pulmu workers observed a synchronized change outside the hot block");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?cycle`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?cycle' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const cycle = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(cycle.cycle) >= 2 && Number(cycle.cycleRetired) > 0 &&
    Number(cycle.cycleRetired) <= Number(cycle.retired), "Expected a trace spanning a call and return");
  console.log("Pulmu executed", cycle.cycleRetired, "AMD64 instructions across function boundaries");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?cycle&warm`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?cycle&warm' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const replay = await evaluate("({...document.querySelector('#status').dataset})");
  assert.equal(replay.replayed,"yes","Expected a cycle from the previous launch");
  assert.ok(await evaluate("window.pulmuStats().cache.traceHits > 0"), "Expected a persistent cycle Wasm hit");
  assert.ok(Number(replay.cycleRetired) > 0);
  async function runPulmuFixture(query) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html${query}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === "${query}" && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`
    )), "Exit code 42");
    return evaluate("window.pulmuStats()");
  }
  await runPulmuFixture("?pages");
  assert.ok(await evaluate(`window.pulmuFunctions().some(r => r.image === "pulmu-pages.exe" &&
    (r.rva & 4095) === 4088 && Number(r.longest) >= 7)`),
    "A cold arm on the continuation page must not prevent entry into the full comparison");
  await runPulmuFixture("?guards");
  await runPulmuFixture("?guards&warm");
  assert.ok(await evaluate(`window.pulmuFunctions().some(r => r.image === "pulmu-guards.exe" &&
    Number(r.skipped) > Number(r.misses) && Number(r.calls) > 0)`),
    "Repeated page splits should back off, then resume on the same PC for aligned loads");
  const changedTarget = await runPulmuFixture("?retarget");
  assert.ok(changedTarget.cycles >= 2 && changedTarget.cache.traceStores >= 2 && Number(changedTarget.cycleRetired) > 0 &&
    await evaluate("Number(document.querySelector('#status').dataset.invalidated) > 0"),
    "A changed indirect call should retire the stale path and learn a new one");
  const rebound = await runPulmuFixture("?retarget&warm");
  assert.ok(rebound.replayed > 0 && rebound.cache.traceHits >= 2 &&
    await evaluate("Number(document.querySelector('#status').dataset.invalidated) === 1"),
    "Both targets should reuse Wasm with only the actual target switch invalidating a trace");
  const alternating = await runPulmuFixture("?vary");
  const repeated = await runPulmuFixture("?vary&warm");
  assert.ok(Number(repeated.cycleRetired) > 0, "Expected a trace across alternating jump targets");
  if (alternating.cache.traceStores)
    assert.ok(repeated.cache.traceHits > 0, "Expected to replay both targets in order");
  for (const query of ["?thunk","?thunk&warm"]) {
    const stats = await runPulmuFixture(query);
    assert.ok(stats.forwards > 0 && Number(stats.inlinedRetired) > 0, "Expected live import inlining");
    if (query.endsWith("warm"))
      assert.ok(stats.replayed > 0 && stats.cache.traceHits > 0, "Expected a cached import path on relaunch");
  }
  // The cold compiler can finish near the end of this short program.
  // Allow the recorded entry points to make the full cycle hot on relaunch.
  let leafRetired = 0;
  for (const query of ["?leaf","?leaf&warm"])
    leafRetired += Number((await runPulmuFixture(query)).cycleRetired);
  assert.ok(leafRetired > 0, "Expected a trace across application and ntdll code");
  console.log("Pulmu traced the guest's Win64 last-error calls across DLL boundaries");
  const accessors = await runPulmuFixture("?accessors&jit");
  assert.equal(accessors.cache.inline,7);
  assert.equal(accessors.retired,accessors.precompiledRetired);
  assert.deepEqual(accessors.packs.files,[]);
  const used = await evaluate(`window.pulmuFunctions().filter(r => r.cache === "inline" && +r.retired > 0)`);
  assert.equal(used.filter(r => r.image === "ntdll.dll").length,5);
  assert.equal(used.filter(r => r.image === "kernel32.dll").length,2);
  console.log("All seven Win64 TEB accessors ran without a compiler worker or DLL pack");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?crt`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?crt' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const crt = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(crt.precompiled) > 0 && Number(crt.precompiledRetired) > 0 &&
    Number(crt.precompiledRetired) <= Number(crt.retired), "Expected precompiled Win64 CRT execution");
  console.log("Bundled CRT modules retired", crt.precompiledRetired, "guest instructions");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?crt&jit&twice`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?crt&jit&twice' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const directCrt = await evaluate("({...document.querySelector('#status').dataset})");
  assert.equal(directCrt.groups, "2", "Isolated launches can reuse guest PIDs and TIDs");
  assert.equal(directCrt.threads, "2");
  assert.ok(Number(directCrt.precompiledRetired) > 0);
  assert.equal(directCrt.retired, directCrt.precompiledRetired);
  assert.equal(directCrt.profiled, undefined);
  assert.equal(jitOnlyRequests.size, 0, "Explicit opt-out must skip the compiler");
  assert.ok(directCrt.compiled.split(",").every(reason => reason === "builtin"));
  console.log("With background compilation disabled the JIT ran", directCrt.precompiledRetired, "instructions in bundled CRT modules");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?pack&jit`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?pack&jit' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const packed = await evaluate("window.pulmuStats()");
  assert.ok(packed.cache.pack > 0 && Number(packed.packedRetired) > 0);
  assert.ok(packed.packs.files.includes("pulmu-runtime.bin") && packed.packs.compressed > 0 &&
    packed.packs.size > packed.packs.compressed && packed.packs.elapsed >= 0);
  const indexes = packed.packs.files.filter(name=>!name.endsWith("-extra.bin"));
  assert.equal(indexes.length,new Set(indexes).size);
  assert.equal(packed.retired,packed.precompiledRetired);
  assert.equal(jitOnlyRequests.size,0);
  console.log("Lazy DLL modules executed",packed.packedRetired,"instructions without the compiler");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?link&jit`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?link&jit' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const linked = await evaluate("window.pulmuFunctions()");
  await checkAttribution();
  assert.ok(linked.some(row => row.linked && Number(row.longest) >= 13 && row.image === "kernelbase.dll"));
  assert.equal(linked.reduce((sum,row) => sum + BigInt(row.retired),0n),BigInt(await evaluate("window.pulmuStats().retired")));
  assert.equal(jitOnlyRequests.size,0);
  console.log("Packaged SID accessors executed their linked leaf and preserved the guest's last error");
  for (const fixture of ["heap", "alloc", "locks"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?${fixture}`,
    });
    assert.equal(await until(() =>
      evaluate(`location.search === '?${fixture}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`),
    ), "Exit code 42", fixture);
    const count = await evaluate("Number(document.querySelector('#status').dataset.builtinCalls)");
    assert.ok(count > 0, "Expected guarded Win64 " + fixture + " calls");
    console.log("Win64", fixture, "completed with", count, "verified DLL calls");
  }
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?xaml-kernel-path`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?xaml-kernel-path' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("XAML startup imports resolve guest mutexes, processor masks, and file paths in Chromium");
  for (const [mode, attach] of [
    ["tls", "DLL TLS callback\nDllMain after TLS\nEXE TLS callback\n"],
    ["tls-delay", "EXE TLS callback\nDLL TLS callback\nDllMain after TLS\n"],
  ]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?${mode}`,
    });
    const status = await until(() =>
      evaluate("document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
    );
    assert.equal(status, "Exit code 42");
    assert.equal(await evaluate("document.querySelector('#stdout').textContent"),
      attach + "Child thread TLS is fresh\nTLS verified\n");
  }
  console.log("AMD64 TLS callbacks and separate thread data passed with eager and delayed DLLs");
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/graphics-target.html`});
  // The fixture creates its window hidden, and only shows it after
  // DirectInput has acquired the keyboard and configured the event buffer.
  // Focusing the hidden canvas is a no-op and loses the entire key sequence.
  const input=await until(() => evaluate(`(() => {
    const canvas=document.querySelector('main canvas');
    if (canvas?.getClientRects().length) {
      canvas.focus();
      if (document.activeElement===canvas) return "ready";
    }
    return document.querySelector('#graphics-status')?.textContent || undefined;
  })()`));
  assert.equal(input,"ready");
  for (const type of ["keyDown","keyDown","keyUp"])
    await call("Input.dispatchKeyEvent",{type,key:"a",code:"KeyA",windowsVirtualKeyCode:65});
  assert.equal(await until(() => evaluate("document.querySelector('#graphics-status')?.textContent || undefined")), "Exit code 42");
  console.log("Desktop ANSI launch, immediate and buffered DirectInput keyboard, Game Explorer COM, shell paths, CRT streams and common controls passed");
  if (process.env.EXECUTE_TEST_WEBGPU === "1") {
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/graphics-target.html?target=interop`});
    assert.equal(await until(() => evaluate(
      "location.search === '?target=interop' && document.querySelector('#graphics-status')?.textContent || undefined"
    )), "Exit code 42");
    console.log("D3D10/11 share COM objects and WebGPU readback. D3D12 root signatures, command lists and fence events passed");
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?vulkan-requirements`});
    assert.equal(await until(() => evaluate(
      "location.search==='?vulkan-requirements' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"
    )), "Exit code 42");
    console.log("Vulkan memory planning, pipeline cache and SPIR-V compute readback passed");
  }
  for (const name of ["char-next","char-next32","char-upper","wow64-arithmetic","wow64-memory","wow64-process","wow64-waits","winsock-offline","wow64-offline","winsock-host","wow64-network","wow64-threads","wow64-multimedia","wow64-dsound","wow64-openal","wow64-d3d9"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?${name}`,
    });
    assert.equal(await until(() =>
      evaluate(`location.search === '?${name}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`),
    ), "Exit code 42");
  }
  for (const [mode,expected] of [
    ["wow64-imports",/^Exit code 42$/],
    ["wow64-imports-local",/Missing i386 DOS header: D:\\Programs\\Family\\oleaut32\.dll/i],
    ["wow64-imports-host",/Missing i386 DOS header: C:\\Windows\\SysWOW64\\oleaut32\.dll/i],
  ]) {
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?${mode}`});
    assert.match(await until(() => evaluate(
      `location.search === '?${mode}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`
    )),expected);
    if (mode==="wow64-imports") assert.deepEqual(await evaluate("window.explicitLoads.filter(path=>path.startsWith('c:'))"),
      ["c:\\windows\\syswow64\\d3d9.dll","c:\\windows\\syswow64\\wow64-probe.dll"]);
  }
  console.log("PE32 deferred imports, application overrides, explicit loads and SysWOW64 selection passed");
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?wow64-box`});
  await until(() => evaluate("document.querySelector('dialog[open] strong')?.textContent === 'WoW64 question'"));
  assert.deepEqual(await evaluate(`(() => {
    const style=getComputedStyle(document.querySelector('.execute-window[data-layered-pixels]'));
    return [style.backgroundColor,style.borderTopWidth,style.boxShadow,style.borderTopLeftRadius];
  })()`),['rgba(0, 0, 0, 0)','0px','none','0px']);
  assert.equal(await evaluate("document.activeElement.textContent"),"No");
  await evaluate("document.activeElement.click()");
  await until(() => evaluate("document.querySelector('dialog[open] p')?.textContent === 'Unicode ☃'"));
  assert.equal(await evaluate("!!document.querySelector('.execute-window[data-layered-pixels]')"),false);
  await evaluate("document.activeElement.click()");
  assert.equal(await until(() => evaluate(
    "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  )), "Exit code 42");
  await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?wow64-modal`});
  assert.equal(await until(() => evaluate(`(() => {
    const child=document.querySelector('#workarea > .execute-child > canvas[aria-label="Desktop child"]');
    if (child && !child.parentElement.hidden) {
      if (child.parentElement.inert) return 'disabled';
      const {left,top}=child.parentElement.style;
      return child.width===29 && child.height===19 && left==='11px' && top==='12px' ? 'visible' : 'bounds';
    }
    return document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0];
  })()`)), "visible");
  const cancelPoint=await until(() => evaluate(`(() => {
    const c=document.querySelector('.execute-window canvas[data-dialog]');
    if (!c || !c.getBoundingClientRect().width) return;
    const r=c.getBoundingClientRect();
    return {x:r.left+r.width*120/180,y:r.top+r.height*53/70};
  })()`));
  for (const type of ["mouseMoved","mousePressed","mouseReleased"])
    await call("Input.dispatchMouseEvent",{type,...cancelPoint,button:"left",clickCount:1});
  assert.equal(await until(() => evaluate(
    "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  )), "Exit code 42");
  console.log("Wine USER32 character functions, WoW64 waits, multimedia callbacks, DirectSound buffers and modal dialog input passed");
  for (const target of ["wow64-profile", "wow64-fonts", "gdi-fonts", "wow64-composite", "gdi-composite",
    "gdi-composite-window", "wow64-emf", "gdi-emf", "wow64-storage", "ole-storage", "wow64-imagelist",
    "icon-planes", "wow64-png", "gdiplus-png", "wow64-rot", "ole-rot", "wow64-text-services", "wow64-oleacc"]) {
    await call("Page.navigate", {url: `http://127.0.0.1:${server.address().port}/tests/bundled-dlls.html?${target}`});
    if (target==="gdi-composite-window") {
      const pixels=await until(()=>evaluate(`(()=>{
        if (location.search!=="?gdi-composite-window") return;
        const canvas=document.querySelector('canvas[aria-label="Composite TrueType Guest"]');
        if (!canvas) return document.querySelector('#result')?.textContent;
        const ctx=canvas.getContext("2d");
        const samples=[[7,10],[12,22],[9,13],[21,22],[33,10],[38,22],[12,42],[7,30],[60,20]];
        const values=samples.map(([x,y])=>Array.from(ctx.getImageData(x,y,1,1).data));
        if (values[0][3]===255) return values;
      })()`));
      const ink=[183,43,87,255],background=[35,59,83,255];
      assert.deepEqual(pixels,[ink,ink,background,background,ink,ink,ink,background,background]);
      await evaluate("document.querySelector('main [data-control=close]').click()");
    }
    assert.equal(await until(() => evaluate(
      `location.search === '?${target}' && document.querySelector('#result')?.textContent || undefined`
    )), "42", target);
  }
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?kernel32-fls`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?kernel32-fls' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Guest workers start with the requested CPU affinity and switched fibers retain independent stacks, FLS and cleanup callbacks");
  await call("Page.navigate", {
    url: "http://127.0.0.1:" + server.address().port + "/tests/kernel32-pseudo-handles.html",
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/kernel32-pseudo-handles.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "42,42");
  console.log("Kernel32 pseudo-handles resolve the waking worker and same guest process in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?kernelbase-error-mode`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?kernelbase-error-mode' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("KernelBase error mode is shared by guest threads and isolated from the child process");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/kernelbase-heap-query.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/kernelbase-heap-query.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "42,42");
  console.log("KernelBase HeapQueryInformation reads actual guest heaps and agrees with Wine TEB error mapping");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/kernelbase-heap-walk.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/kernelbase-heap-walk.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "42,42");
  console.log("KernelBase HeapWalk preserves real region and allocation data through the Win32 ABI");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/kernelbase-heap-allocation.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/kernelbase-heap-allocation.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), builtHeapCases(join(dir, "tests")).map(() => 42).join(","));
  console.log("Selected KernelBase heap allocation fixtures passed in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/kernelbase-module-lookup.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/kernelbase-module-lookup.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "42,42");
  console.log("KernelBase direct and API-set module lookups share the mapped PE registry in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?window-style`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?window-style' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("USER32 changes the real guest HWND style and delivers both callbacks in Chromium");
  for (const mode of [2,0,1]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-reveal.html?mode=${mode}`,
    });
    const result = await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    ));
    assert.equal(result, "Exit code 42");
    if (mode === 2) {
      assert.equal(await evaluate("document.querySelector('#files h2').textContent"), "C:\\Tools");
      assert.equal(await evaluate("document.querySelector('#files').dataset.reveals"), "3");
      assert.equal(await evaluate("document.querySelector('#files').dataset.previousEdit"), "false,true,false");
      assert.deepEqual(await evaluate("Array.from(document.querySelectorAll('[aria-selected=true]'), e => e.textContent)"),
        ["first.txt"]);
    } else assert.equal(await evaluate("document.querySelector('#files').children.length"), 0);
  }
  console.log("Guest Shell32 opens and selects real files in the browser workspace, and reports unhandled reveals");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?window-identity`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?window-identity' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const captions = await evaluate('window.captionChanges');
  assert.deepEqual(captions, [
    ['Changed é','Changed é'], ['TitleA','TitleA'], ['Direct','Direct'], ['', ''], ['Field','Field'],
  ]);
  console.log("USER32 queries guest HWND input, changes focus without activation, and dispatches real WndProc messages");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?control-siblings`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?control-siblings' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Wine sibling snapshots cross the Chromium guest broker with actual HWND order and size");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?window-enumeration`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?window-enumeration' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("USER32 enumerates real guest child/top-level windows, reentrancy, cancellation, and lifetime in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?dialog-tabs`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?dialog-tabs' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Wine dialog traversal follows real guest tab stops, nested control parents, and reverse wrap");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?dialog-control-text`,
  });
  assert.equal(await until(() => evaluate(
    "location.search === '?dialog-control-text' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  )), "Exit code 42");
  console.log("USER32 dialog controls dispatch live Unicode WndProc text without reusing a cached caption");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?window-state`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?window-state' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Guest USER32 reports actual window styles, ANSI/Unicode procedures and a separate Wine queue stalling and recovering");
  for (const mode of ['compact','wine',...(pinnedProperties.size ? ['pinned'] : [])]) {
    const query='?window-properties-'+mode;
    await call("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/tests/process-family.html${query}`});
    assert.equal(await until(()=>evaluate(
      `location.search === '${query}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`)),
    "Exit code 42",mode);
  }
  console.log("Guest USER32 window properties survive Unicode name/atom replacement and release on window destruction in Chromium");
  for (const mode of ['compact','wine',...(pinnedProperties.size ? ['pinned'] : [])]) {
    const query='?window-monitor-'+mode;
    await call("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/tests/process-family.html${query}`});
    const initial=await until(()=>evaluate(
      `location.search === '${query}' && (document.querySelector('#stdout')?.textContent.includes('guest monitor initial snapshot ready')
        ? 'ready' : document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0])`));
    assert.equal(initial,"ready",mode);
    assert.equal(await evaluate("document.querySelector('#monitor-fixture').clientHeight"),480);
    assert.equal(await evaluate("document.querySelector('#workarea').clientHeight"),432);
    // Let ResizeObserver see a hidden tab before reopening it at a new size.
    // The guest checks that the display generation advanced exactly once.
    const hidden=await call("Runtime.evaluate",{awaitPromise:true,returnByValue:true,
      expression:`new Promise(resolve=>{
        const desktop=document.querySelector('#monitor-fixture');
        desktop.style.display='none';
        requestAnimationFrame(()=>requestAnimationFrame(()=>resolve(desktop.clientHeight)));
      })`});
    assert.equal(hidden.result.value,0);
    await evaluate("Object.assign(document.querySelector('#monitor-fixture').style,{display:'',width:'320px',height:'240px'});true");
    const resized=await until(()=>evaluate(
      `location.search === '${query}' && (document.querySelector('#stdout')?.textContent.includes('guest monitor resized snapshot ready')
        ? 'resized' : document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0])`));
    assert.equal(resized,"resized",mode);
    await evaluate("Object.assign(document.querySelector('#monitor-fixture').style,{width:'640px',height:'480px'});true");
    assert.equal(await until(()=>evaluate(
      `location.search === '${query}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`)),
    "Exit code 42",mode);
  }
  console.log("Monitor and work bounds, WM_DISPLAYCHANGE and GDI generation follow guest desktop resizes");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?keyboard-state`,
  });
  await until(() => evaluate("location.search === '?keyboard-state' && document.querySelector('#stdout')?.textContent.includes('keyboard ready')"));
  await evaluate("document.querySelector('canvas').focus()");
  await call("Input.dispatchKeyEvent", {type:"keyDown",key:"a",code:"KeyA",windowsVirtualKeyCode:65});
  await until(() => evaluate("document.querySelector('#stdout')?.textContent.includes('guest A down')"));
  await evaluate(`(() => {
    const outside=document.createElement("button");
    document.body.append(outside);
    outside.focus();
  })()`);
  assert.equal(await until(() =>
    evaluate("document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  await call("Input.dispatchKeyEvent", {type:"keyUp",key:"a",code:"KeyA",windowsVirtualKeyCode:65});
  console.log("Real browser guest keyboard input reports key-down and releases on focus-out");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?win32u-input`,
  });
  await until(() => evaluate("location.search === '?win32u-input' && document.querySelector('#stdout')?.textContent.includes('win32u input ready')"));
  const inputPoint = await until(() => evaluate(`(() => {
    const rect=document.querySelector('canvas')?.getBoundingClientRect();
    return rect?.width>30 && rect?.height>30 && {x:rect.left+19,y:rect.top+23};
  })()`));
  // Give the guest a chance to observe the press before releasing the
  // button. Surface a fixture exit code instead of waiting on missing text.
  for (const [type,message] of [["mousePressed","wine cursor from browser"],["mouseReleased","wine mouse input time recorded"]]) {
    await call("Input.dispatchMouseEvent", {type,...inputPoint,button:"left",clickCount:1});
    assert.equal(await until(() => evaluate(
      `document.querySelector('#stdout')?.textContent.includes('${message}') ||
       document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`
    )),true,type);
  }
  // Wine records times in whole milliseconds, so separate the input groups.
  await sleep(20);
  await call("Input.dispatchKeyEvent", {type:"keyDown",key:"a",code:"KeyA",windowsVirtualKeyCode:65});
  await until(() => evaluate("document.querySelector('#stdout')?.textContent.includes('wine async edge consumed')"));
  await sleep(20);
  await call("Input.dispatchKeyEvent", {type:"keyUp",key:"a",code:"KeyA",windowsVirtualKeyCode:65});
  assert.equal(await until(() =>
    evaluate("document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.match(await evaluate("document.querySelector('#stdout').textContent"),/wine async key released/);
  console.log("Browser click and key events update Wine Win32u cursor, async-key state and last input time");
  for (const mode of [0,1,6,"bad"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-known-folders.html?mode=${mode}`,
    });
    const result = await until(() => evaluate(
      `location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    ));
    if (mode === "bad") {
      assert.match(result, /Windows package data belongs to a different executable/);
      continue;
    }
    assert.equal(result, "Exit code 42");
    const visited = await evaluate("JSON.parse(document.querySelector('#result').dataset.verified)");
    assert.deepEqual(visited, mode === 6 ? ["D:\\PackageData\\测试\\LocalState"] :
      mode === 1 ? ["D:\\Profiles\\测试\\Cache","E:\\Docs","C:\\windows"] : []);
  }
  console.log("Guest Shell32 resolves configured known folders and verifies directory metadata in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shell-drag-accept`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shell-drag-accept' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Wine Shell32 DragAcceptFiles changes real guest HWND style in Chromium");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shell-change-notify`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shell-change-notify' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Guest Shell32 delivers ordered ShellLevel events through real HWND, thread and NewDelivery leases");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shell-watch-notify-no-provider`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shell-watch-notify-no-provider' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Native-shaped COMDLG directory subscriptions refuse unsupported interrupt delivery without a provider");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?shell-watch-notify`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?shell-watch-notify' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.deepEqual(await evaluate("JSON.parse(document.querySelector('#status').dataset.watchCleanup)"),
    Array.from({length:4},()=>({path:"C:\\Watch",ready:true,stopped:true})));
  console.log("Guest COMDLG and waitable directory watches filter, rearm and cancel real provider changes");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/shell-exec.html`,
  });
  const shellExec = await until(() => evaluate(
    "location.pathname.endsWith('/shell-exec.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  ));
  assert.equal(shellExec, "Exit code 42");
  await until(() => evaluate("document.querySelector('#stdout')?.textContent.split('Guest shell child verified').length === 4"));
  const shellTargets = await evaluate("JSON.parse(document.querySelector('#result').dataset.targets)");
  assert.deepEqual([...new Set(shellTargets)].sort(), [
    "C:\\Guest Apps\\child payload.exe", "C:\\Guest Apps\\missing.exe", "C:\\shell-exec.exe",
  ]);
  console.log("ShellExecute runs only the expected guest EXE, preserves Windows quoting and returns a waitable guest handle");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?window-geometry`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?window-geometry' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("USER32 reads resized frame and client geometry from the real Chromium guest server");
  for (const mode of [0,1,2]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?mode=${mode}`,
    });
    const result = await until(() => evaluate(
      `location.pathname.endsWith('/shell-items.html') && location.search === '?mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    ));
    assert.equal(result, "Exit code 42");
    const checked = await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
    assert.deepEqual(checked, mode ? [
      "C:\\Tools\\日本.ExE", "C:\\Tools\\日本.ExE", "C:\\Tools\\日本.ExE",
      "C:\\Tools", "C:\\", "C:\\Tools\\missing.exe",
    ] : []);
  }
  console.log("Shell32 real filesystem items roundtrip Unicode PIDLs, hierarchy, COM identities and ownership");
  for (const mode of [0,1,3]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/shell-items.html?array&mode=${mode}`,
    });
    const result = await until(() => evaluate(
      `location.pathname.endsWith('/shell-items.html') && location.search === '?array&mode=${mode}' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]`,
    ));
    assert.equal(result, "Exit code 42");
    const checked = await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
    assert.deepEqual(checked, mode === 3 ? [
      "C:\\Tools", "C:\\Tools\\日本.ExE", "C:\\Tools\\Sub\\leaf.txt",
      "C:\\Tools", "C:\\Tools\\日本.ExE", "C:\\Tools\\Sub\\leaf.txt",
      "C:\\Tools\\日本.ExE", "C:\\Tools\\Sub\\leaf.txt",
    ] : mode ? [
      "C:\\Tools\\日本.ExE", "C:\\Tools",
      "C:\\Tools\\日本.ExE", "C:\\Tools",
      "C:\\Tools\\ascii.txt", "C:\\Tools",
      "C:\\Tools\\日本.ExE", "C:\\Tools\\missing.exe",
    ] : []);
  }
  console.log("Shell32 maps actual CF_HDROP and CIDA data objects to scoped guest item arrays with medium ownership");
  await call("Page.navigate", {
    url: "http://127.0.0.1:" + server.address().port + "/tests/shell-items.html?temporary&mode=2",
  });
  assert.equal(await until(() => evaluate(
    "location.search === '?temporary&mode=2' && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  )), "Exit code 42");
  const temporaryPaths = await evaluate("JSON.parse(document.querySelector('#result').dataset.visited)");
  assert.deepEqual(temporaryPaths.slice(-3), [
    "E:\\Data\\flagged.txt", "E:\\Data\\ordinary.txt", "E:\\Denied\\unknown.txt",
  ]);
  assert.ok(temporaryPaths.every(path => !path.includes("..")));
  console.log("Shell32 ordinal #714 uses actual file metadata in the scoped Chromium guest filesystem");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?clipboard-formats`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?clipboard-formats' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  console.log("Guest USER clipboard format IDs round-trip across browser guest processes");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/shell-recent.html`,
  });
  const recent = await until(() => evaluate(
    "location.pathname.endsWith('/shell-recent.html') && document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]",
  ));
  assert.equal(recent, "Both guest desktops finished");
  const [recentVisits, recentEvents] = await evaluate(
    "[JSON.parse(document.querySelector('#result').dataset.visited),JSON.parse(document.querySelector('#result').dataset.events)]",
  );
  const recentFirst={path:"C:\\Tools\\日本.txt"}, recentAscii={path:"C:\\Tools\\ascii.txt"};
  const recentMoved={path:"C:\\TOOLS\\ASCII.TXT"};
  const recentApp={...recentFirst,appId:"Execute.Test.App"}, recentAppMoved={...recentFirst,appId:"EXECUTE.TEST.APP"};
  assert.deepEqual(recentEvents,[
    [[recentFirst],[recentAscii,recentFirst],[recentMoved,recentFirst],
     [recentFirst,recentMoved],[recentApp,recentFirst,recentMoved],[recentAppMoved,recentFirst,recentMoved],
     [recentFirst,recentAppMoved,recentMoved],[]],
    [[{path:"C:\\Tools\\isolated.txt"}],[]],
  ]);
  assert.deepEqual(recentVisits,[
    [recentFirst.path,recentAscii.path,recentMoved.path,"C:\\Tools\\missing.txt","C:\\Tools",
     ...Array(6).fill(recentFirst.path)],
    ["C:\\Tools\\isolated.txt"],
  ]);
  console.log("SHAddToRecentDocs updates a real scoped MRU; no recent paths leak across two browser guest desktops");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?comdlg32-common`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?comdlg32-common' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.equal(await evaluate("document.querySelector('#stdout').textContent"),
    "Common-dialog titles and thread-local errors verified\n");
  console.log("File titles and common-dialog error isolation passed in an opt-in AMD64 guest DLL");
  const query = (s) => "document.querySelector(" + JSON.stringify(s) + ")";
  async function box(selector) {
    return until(() =>
      evaluate("(" + query(selector) + ")?.getBoundingClientRect().toJSON()"),
    );
  }
  async function mouse(type, x, y, button = "left", count = 1) {
    await call("Input.dispatchMouseEvent", {
      type,
      x,
      y,
      button,
      clickCount: count,
      buttons: type === "mousePressed" ? 1 : 0,
    });
  }
  async function click(selector, button = "left", count = 1) {
    const b = await box(selector),
      x = b.x + b.width / 2,
      y = b.y + b.height / 2;
    for (let i = 1; i <= count; i++) {
      await mouse("mousePressed", x, y, button, i);
      await mouse("mouseReleased", x, y, button, i);
    }
  }
  async function drag(selector, dx, dy) {
    const b = await box(selector),
      x = b.x + b.width / 2,
      y = b.y + b.height / 2;
    await mouse("mousePressed", x, y);
    await mouse("mouseMoved", x + dx, y + dy);
    await mouse("mouseReleased", x + dx, y + dy);
  }
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?layered-child`,
  });
  async function layeredChildTarget(alpha,title) {
    return until(async()=>{
      const status=await evaluate("location.search === '?layered-child' && document.querySelector('#status')?.textContent");
      if (status && status!=="Running") throw Error(status);
      return evaluate(`(() => {
        const child=document.querySelector("canvas[aria-label='Layered child']")?.parentElement;
        const rect=document.querySelector("canvas[aria-label='Layered grandchild']")?.getBoundingClientRect();
        if (!child || !rect?.width || Math.abs(Number(getComputedStyle(child).opacity)-${alpha})>0.001) return false;
        const x=rect.left+rect.width/2,y=rect.top+rect.height/2;
        return document.elementFromPoint(x,y)?.getAttribute('aria-label')===${JSON.stringify(title)} && {x,y};
      })()`);
    });
  }
  for (const [alpha,title] of [[128/255,"Layered grandchild"],[0,"Layered parent"],[1,"Layered grandchild"]]) {
    const {x,y}=await layeredChildTarget(alpha,title);
    await mouse("mousePressed",x,y);
    await mouse("mouseReleased",x,y);
  }
  assert.equal(await until(()=>evaluate("document.querySelector('#status')?.textContent.match(/^Exit code .+/)?.[0]")),
    "Exit code 42");
  const captureDwmMotion=`
    {
      const animate=Element.prototype.animate;
      window.dwmMotions=[];
      Element.prototype.animate=function(keyframes,options) {
        if(this.matches(".execute-window") && options?.id)
          dwmMotions.push([this.querySelector("canvas")?.ariaLabel,options.id]);
        return animate.call(this,keyframes,options);
      };
    }
  `;
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?dwm`,
  });
  const frame = title => ".execute-window:has(canvas[aria-label='" + title + "'])";
  const target = frame("Styled window");
  const chromeStyle = selector => evaluate(`(() => {
    const el = document.querySelector(${JSON.stringify(selector)});
    if (!el) return null;
    const frame = getComputedStyle(el), caption = getComputedStyle(el.firstElementChild);
    return [frame.borderTopColor, frame.borderTopLeftRadius, caption.backgroundColor, caption.color];
  })()`);
  await until(async () => {
    const status = await evaluate("document.querySelector('#status')?.textContent");
    if (status && status !== "Running") throw Error(status);
    return (await chromeStyle(target))?.[0] === "rgb(49, 66, 83)";
  });
  assert.deepEqual(await chromeStyle(target), [
    "rgb(49, 66, 83)", "0px", "rgb(18, 52, 86)", "rgb(254, 220, 186)",
  ]);
  const control = frame("Control window");
  const controlStyle = await chromeStyle(control);
  assert.ok(controlStyle && controlStyle[1] === "9px");
  const dwmMode = selector => evaluate(query(selector) + "?.dataset.dwmExtension ?? 'none'");
  await until(() => evaluate(`${query(target)}?.dataset.dwmExtension==='margins' &&
    ${query(target)}.getAnimations().every(a=>a.playState!=='running') &&
    ${query(control)}.getAnimations().every(a=>a.playState!=='running')`));
  assert.equal(await dwmMode(control), "none");
  const extension = selector => evaluate(`(() => {
    const el=${query(selector)}, style=getComputedStyle(el);
    return ['left','right','top','bottom'].map(s=>style.getPropertyValue('--dwm-extension-'+s));
  })()`);
  assert.deepEqual(await extension(target), ["20px","6px","34px","12px"]);
  const targetClient = await box(target + " canvas");
  // Sample a real Chromium screenshot: CSS glass changes the compositor
  // output behind transparent guest pixels, not only the element's metadata.
  async function clientPixel(selector, x, y) {
    const b = await box(selector + " canvas");
    const {data} = await call("Page.captureScreenshot", {
      format:"png", clip:{x:Math.round(b.x+x),y:Math.round(b.y+y),width:1,height:1,scale:1},
    });
    const reply = await call("Runtime.evaluate", {awaitPromise:true,returnByValue:true,
      expression:`(async () => {
        const img=new Image(); img.src='data:image/png;base64,${data}'; await img.decode();
        const canvas=document.createElement('canvas'), ctx=canvas.getContext('2d');
        ctx.drawImage(img,0,0); return Array.from(ctx.getImageData(0,0,1,1).data);
      })()`,
    });
    if(reply.exceptionDetails) throw Error("Cannot decode frame-extension screenshot");
    return reply.result.value;
  }
  const glassInk = [0,255,26,255,85,0,68], opaqueInk = [255,255,255,255,255,255,255];
  const sampleInk = `canvas=>{
    const data=canvas.getContext('2d').getImageData(0,0,13,2).data;
    return [0,1,2,3,12,13,25].map(i=>data[4*i+3]);
  }`;
  async function checkPopupInk(expected) {
    // Check the backing surface itself. An opaque black clear here would
    // show through the transparent corners of any child, including a shadow.
    const canvas=query(frame("Captionless popup")+" > canvas");
    await until(async () => JSON.stringify(await evaluate(`(${sampleInk})(${canvas})`))===JSON.stringify(expected));
  }
  async function checkChildInk(first,second) {
    const expected=[first,second];
    await until(async () => {
      const ink=await evaluate(`[...${query(target)}.querySelectorAll('.execute-child canvas[width="13"][height="2"]')]
        .sort((a,b)=>parseInt(a.parentElement.style.top)-parseInt(b.parentElement.style.top))
        .map(${sampleInk})`);
      return JSON.stringify(ink)===JSON.stringify(expected);
    });
  }
  const ordinary = await clientPixel(control, 120, 80);
  // Chromium may composite the glass behind the client before the first
  // opaque guest frame. Wait for the untouched center to match the control.
  const intactCenter = await until(async () => {
    const pixel = await clientPixel(target, 120, 80);
    return pixel.every((channel, i) => channel === ordinary[i]) && pixel;
  });
  assert.notDeepEqual(await clientPixel(target, 10, 10), intactCenter);
  await checkChildInk(glassInk,opaqueInk);
  await checkPopupInk(glassInk);
  await click(target + " canvas");
  await until(async () => (await dwmMode(target)) === "sheet");
  // The style changes before Chromium composites the new glass frame.
  await until(async () => {
    const pixel = await clientPixel(target, 120, 80);
    return pixel.some((channel, i) => channel !== intactCenter[i]);
  });
  assert.deepEqual(await clientPixel(control, 120, 80), ordinary);
  await checkChildInk(glassInk,glassInk);
  await checkPopupInk(opaqueInk);
  assert.deepEqual(await extension(target), ["","","",""]);
  const sheetClient = await box(target + " canvas");
  assert.equal(sheetClient.width, targetClient.width);
  assert.equal(sheetClient.height, targetClient.height);
  await click(target + " canvas");
  await until(async () => {
    const style = await chromeStyle(target);
    return (await dwmMode(target)) === "none" &&
      style?.[0] === "rgba(0, 0, 0, 0)" && style[1] === "5px";
  });
  assert.deepEqual(await clientPixel(target, 10, 10), intactCenter);
  await checkChildInk(opaqueInk,opaqueInk);
  const [, radius, caption, color] = await chromeStyle(target);
  assert.equal(radius, "5px");
  assert.equal(caption, controlStyle[2]);
  assert.equal(color, controlStyle[3]);
  assert.deepEqual(await chromeStyle(control), controlStyle);
  async function dwmKey(key) {
    for (const type of ["keyDown","keyUp"])
      await call("Input.dispatchKeyEvent",{type,key,code:"Key"+key,windowsVirtualKeyCode:key.charCodeAt(0)});
  }
  const dwmCloaked = selector => evaluate(query(selector) + "?.hasAttribute('data-dwm-cloaked')");
  const displayedTarget = await clientPixel(target, 120, 80);
  await dwmKey("K");
  await until(() => dwmCloaked(target));
  assert.equal(await dwmCloaked(control),false);
  assert.notDeepEqual(await clientPixel(target, 120, 80),displayedTarget);
  assert.deepEqual(await clientPixel(control, 120, 80),ordinary);
  assert.equal(await evaluate(query(target)+".hidden"),false);
  assert.deepEqual(await box(target+" canvas"),targetClient);
  await evaluate(query(target+" canvas")+".focus()");
  assert.equal(await evaluate(query(target)+".contains(document.activeElement)"),false);
  await dwmKey("X"); // A real browser keyboard event must not reach the cloaked guest window.
  await click(control+" canvas");
  await dwmKey("M");
  await until(async () => (await dwmCloaked(target))===false);
  assert.deepEqual(await clientPixel(target, 120, 80),displayedTarget);
  assert.ok(await evaluate("document.querySelector('#stdout').textContent.includes('k 00000001')"));
  assert.equal(await evaluate("document.querySelector('#stdout').textContent.includes('x 00000001')"),false);
  await click(target+" canvas");
  await dwmKey("X");
  await until(() => evaluate("document.querySelector('#stdout').textContent.includes('x 00000001')"));
  console.log("DWM cloak suppresses Chromium presentation and guest input without hiding the HWND");
  const dwmOptedIn = selector => evaluate(query(selector) + "?.hasAttribute('data-dwm-dark')");
  const preference = value => call("Emulation.setEmulatedMedia",{features:[{name:"prefers-color-scheme",value}]});
  await preference("light");
  const lightStyle = await chromeStyle(target);
  // A guest may supply only the caption background. The raw fixture has
  // no desktop focus decoration, so first check the inactive blend.
  await dwmKey("G");
  await until(async () => (await chromeStyle(target))?.[3]==="rgb(116, 116, 116)");
  await evaluate(query(target)+".setAttribute('data-active','')");
  assert.equal((await chromeStyle(target))[3],"rgb(255, 255, 255)");
  await dwmKey("H");
  await until(async () => (await chromeStyle(target))?.[3]==="rgb(0, 0, 0)");
  await evaluate(query(target)+".removeAttribute('data-active')");
  assert.equal((await chromeStyle(target))[3],"rgb(146, 146, 146)");
  await dwmKey("L");
  await until(async () => JSON.stringify(await chromeStyle(target))===JSON.stringify(lightStyle));
  await dwmKey("D");
  await until(() => dwmOptedIn(target));
  assert.deepEqual(await chromeStyle(target), lightStyle);
  await preference("dark");
  // This raw process-group fixture has no desktop-shell focus decoration.
  await until(async () => (await chromeStyle(target))?.[2]==="rgb(39, 42, 48)");
  assert.equal((await chromeStyle(target))[3], "rgb(185, 193, 206)");
  assert.deepEqual(await chromeStyle(control), controlStyle);
  assert.deepEqual(await clientPixel(target, 10, 10), intactCenter);
  await preference("light");
  await until(async () => JSON.stringify(await chromeStyle(target))===JSON.stringify(lightStyle));
  await preference("dark");
  await dwmKey("C");
  await until(async () => {
    const style=await chromeStyle(target);
    return style?.[2]==="rgb(24, 70, 100)" && style[3]==="rgb(250, 230, 210)";
  });
  await dwmKey("L");
  await until(async () => (await dwmOptedIn(target))===false &&
    JSON.stringify(await chromeStyle(target))===JSON.stringify(lightStyle));
  await preference("light");
  async function guestChrome(n) {
    await dwmKey("J");
    const lines=await until(async () => {
      const stdout=await evaluate("document.querySelector('#stdout').textContent");
      const lines=stdout.trim().split("\n").filter(line=>/^[wph] /.test(line));
      return lines.length>=n*3 ? lines : null;
    });
    return lines.slice((n-1)*3,n*3).map(line=>line.slice(2).split(" ").map(word=>parseInt(word,16)));
  }
  const actualChromeBounds=()=>evaluate(`(() => {
    const element=${query(target)}, frame=element.getBoundingClientRect();
    const rects=[...element.querySelectorAll(".execute-caption button[data-control]:not([hidden])")]
      .map(button=>button.getBoundingClientRect());
    return [
      Math.min(...rects.map(r=>r.left))-frame.left, Math.min(...rects.map(r=>r.top))-frame.top,
      Math.max(...rects.map(r=>r.right))-frame.left, Math.max(...rects.map(r=>r.bottom))-frame.top,
    ].map(Math.round);
  })()`);
  const actualBounds=await actualChromeBounds();
  assert.ok(actualBounds[2]>actualBounds[0] && actualBounds[3]>actualBounds[1]);
  const [transparentFrame,popup,hidden]=await guestChrome(1);
  assert.deepEqual(transparentFrame,[...actualBounds,1]);
  assert.deepEqual(popup,[0,0,0,0,1]);
  assert.deepEqual(hidden,[...actualBounds,1]);
  assert.equal(await evaluate(`${query(frame("Hidden overlapped"))}.hidden`),true);
  await dwmKey("B");
  await until(async () => (await chromeStyle(target))?.[0]==="rgb(49, 66, 83)");
  assert.deepEqual((await guestChrome(2))[0],[...actualBounds,1]);
  // A host theme override changes both the structural edge and control area.
  await evaluate(`${query(target)}.style.borderWidth='3px'`);
  assert.deepEqual((await guestChrome(3))[0],[...await actualChromeBounds(),3]);
  const rtl=selector=>evaluate(query(selector)+"?.hasAttribute('data-dwm-nonclient-rtl')");
  const ltrBounds=await actualChromeBounds();
  const frameWidth=Math.round((await box(target)).width);
  const beforeRtl=await box(target+" canvas");
  const closeCorners=()=>evaluate(`(() => {
    const style=getComputedStyle(${query(target+" [data-control=close]")});
    return [style.borderTopLeftRadius,style.borderTopRightRadius];
  })()`);
  const ltrCorners=await closeCorners();
  await dwmKey("R");
  await until(() => rtl(target));
  const mirrored=await actualChromeBounds();
  assert.notEqual(ltrCorners[0],ltrCorners[1]);
  assert.deepEqual(await closeCorners(),ltrCorners.toReversed());
  assert.deepEqual(mirrored,[frameWidth-ltrBounds[2],ltrBounds[1],frameWidth-ltrBounds[0],ltrBounds[3]]);
  assert.deepEqual((await guestChrome(4))[0],[...mirrored,3]);
  assert.equal(await rtl(control),false);
  assert.deepEqual(await box(target+" canvas"),beforeRtl);
  await dwmKey("U");
  await until(async () => (await rtl(target))===false);
  assert.deepEqual((await guestChrome(5))[0],[...ltrBounds,3]);
  async function guestDwmTiming(callNumber) {
    await dwmKey("Q");
    return until(async()=>{
      const text=await evaluate("document.querySelector('#stdout').textContent");
      const lines=text.trim().split("\n").filter(line=>line.startsWith("f "));
      return lines.length>=callNumber ? lines[callNumber-1].slice(2).split(" ").map(word=>parseInt(word,16)) : null;
    });
  }
  async function checkMeasuredTiming(callNumber,batchNumber=callNumber) {
    const [status,hz,denominator,period,hi,lo,sequence]=await guestDwmTiming(callNumber);
    assert.equal(status,0);
    assert.equal(hz,1_000_000);
    assert.equal(denominator,period);
    const {origin,batches}=await evaluate("({origin:performance.timeOrigin,batches:dwmFrameBatches})");
    assert.equal(batches.length,batchNumber);
    // The sampler does not count duplicate/non-increasing frame timestamps.
    const used=batches.map(batch=>batch.reduce((times,time)=>{
      if (!times.length || time>times.at(-1)) times.push(time);
      return times;
    },[]));
    // Each cold read resolves on its fifth frame. Additional samples
    // collected before the next idle interval advance the global sequence.
    const samples=used.at(-1).slice(0,5);
    assert.equal(samples.length,5);
    assert.equal(sequence,used.slice(0,-1).reduce((n,batch)=>n+batch.length,5));
    assert.equal(hi*2**32+lo,Math.floor((origin+samples.at(-1))*1000));
    const deltas=samples.slice(1).map((time,i)=>time-samples[i]).sort((a,b)=>a-b);
    assert.equal(period,Math.round((deltas[1]+deltas[2])*500));
  }
  // A real unrelated frame with the same function name must execute,
  // without contributing to the guest count, cadence or QPC.
  await evaluate("requestAnimationFrame(function tick() { window.dwmUnrelatedFrameRan=true; })");
  await until(() => evaluate("window.dwmUnrelatedFrameRan===true"));
  await checkMeasuredTiming(1);
  await sleep(275);
  await checkMeasuredTiming(2);
  // Simulate the visibility transition itself. A hidden tab can stop
  // delivering animation frames immediately after the event.
  await evaluate(`Object.defineProperty(document,'hidden',{configurable:true,value:true});
    document.dispatchEvent(new Event("visibilitychange"))`);
  assert.deepEqual(await guestDwmTiming(3),[0x80004001]);
  assert.equal(await evaluate("dwmFrameBatches.length"),2);
  await evaluate(`delete document.hidden;
    document.dispatchEvent(new Event("visibilitychange"))`);
  await checkMeasuredTiming(4,3);
  console.log("DWM reports measured browser frame cadence, with no hardware presentation counters");
  const transitionsDisabled = selector => evaluate(query(selector)+"?.hasAttribute('data-dwm-no-transitions')");
  const motionFor = title => evaluate(`dwmMotions.filter(([window])=>window===${JSON.stringify(title)}).map(([,id])=>id)`);
  assert.deepEqual(await motionFor("Control window"),["window-open"]);
  await dwmKey("T");
  await until(() => transitionsDisabled(target));
  assert.equal(await transitionsDisabled(control),false);
  await click(target + " [data-control=maximize]");
  await until(() => evaluate(query(target)+"?.hasAttribute('data-maximized')"));
  assert.deepEqual(await motionFor("Styled window"),["window-open"]);
  await dwmKey("A");
  await until(async () => (await transitionsDisabled(target))===false);
  await click(target + " [data-control=restore]");
  await until(() => evaluate(query(target)+".getAnimations().every(a=>a.playState!=='running')"));
  assert.deepEqual(await motionFor("Styled window"),["window-open","window-resize"]);
  await dwmKey("T");
  await until(() => transitionsDisabled(target));
  await dwmKey("R");
  await until(() => rtl(target));
  await click(target + " [data-control=close]");
  assert.equal(await until(() =>
    evaluate("document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.deepEqual(await motionFor("Styled window"),["window-open","window-resize"]);
  console.log("DWM glass, dark caption, live chrome metrics, RTL layout and per-window motion verified");

  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?dcomp`,
  });
  const compTarget=frame("Composition target")+" canvas";
  const compStatus=()=>evaluate("location.search === '?dcomp' ? document.querySelector('#status')?.textContent : undefined");
  function compPixel(title,x,y) {
    return evaluate(`(() => {
      const canvas=document.querySelector(${JSON.stringify("canvas[aria-label='"+title+"']")});
      return canvas && Array.from(canvas.getContext("2d").getImageData(${x},${y},1,1).data).join(",");
    })()`);
  }
  const blue="0,0,255,255", red="255,0,0,255", green="0,255,0,255", yellow="255,255,0,255";
  const targetPixel=(x,y)=>compPixel("Composition target",x,y);
  await until(async()=>{
    const status=await compStatus();
    if (status && status!=="Running") throw Error(status);
    return (await targetPixel(9,10))===blue &&
           (await compPixel("Composition upper",1,1))===red &&
           (await compPixel("Composition lower",1,1))===yellow &&
           (await compPixel("Composition child target",1,1))===yellow;
  });
  assert.match(await evaluate("document.querySelector('#stdout').textContent"), /shared-visual NT handles verified/);
  assert.match(await evaluate("document.querySelector('#stdout').textContent"), /shared-target COM ownership verified/);
  await click(compTarget);
  async function compKey(key,token) {
    for (const type of ["keyDown","keyUp"]) {
      await call("Input.dispatchKeyEvent",{type,key,code:(/\d/.test(key) ? "Digit" : "Key")+key,windowsVirtualKeyCode:key.charCodeAt(0)});
    }
    if (token) await until(async()=>{
      const status=await compStatus();
      if (status && status!=="Running") throw Error(status);
      return await evaluate(`document.querySelector("#stdout").textContent.includes(${JSON.stringify(token+"\n")})`);
    });
  }
  await compKey("A","staged");
  assert.equal(await compPixel("Composition child target",1,1),null);
  assert.equal(await targetPixel(9,10),blue,"Pending graphs must not affect the canvas");
  await compKey("B","committed");
  await until(async()=>(await targetPixel(9,10))===red);
  assert.equal(await targetPixel(4,10),yellow,"Lower visual remains visible outside the upper visual");
  assert.equal(await targetPixel(9,8),blue,"Child inherits its root Y offset");
  await compKey("1","insert-bottom");
  await until(async()=>(await targetPixel(9,10))===yellow);
  await compKey("2","insert-top");
  await until(async()=>(await targetPixel(9,10))===red);
  await compKey("C","repaint");
  await until(async()=>(await targetPixel(11,10))===green);
  assert.equal(await targetPixel(9,10),yellow,"Commit moves the upper visual");
  await compKey("D","destroyed");
  await until(async()=>(await targetPixel(11,10))===yellow);
  await compKey("E","released");
  await until(async()=>(await targetPixel(11,10))===blue);
  await click(compTarget);
  const cyan="0,255,255,255";
  await compKey("F","share-prepared");
  assert.equal(await targetPixel(10,6),blue);
  await compKey("G","share-consumer-committed");
  assert.equal(await targetPixel(10,6),blue,"Uncommitted producer content is invisible");
  await compKey("H","share-producer-committed");
  await until(async()=>(await targetPixel(10,6))===yellow);
  assert.equal(await targetPixel(9,6),blue,"Producer inherits the wrapper offset");
  assert.equal(await targetPixel(10,5),blue);
  assert.equal(await targetPixel(31,6),yellow);
  assert.equal(await targetPixel(32,6),blue,"A producer clip moves with its shared consumer");
  await compKey("8","share-consumer-rotated");
  await until(async()=>(await targetPixel(25,0))===yellow);
  assert.equal(await targetPixel(8,21),yellow,"The shared producer's clip rotates with its consumer");
  assert.equal(await targetPixel(7,21),blue);
  assert.equal(await targetPixel(8,22),blue);
  assert.equal(await targetPixel(31,6),blue);
  await compKey("9","share-consumer-reset");
  await until(async()=>(await targetPixel(10,6))===yellow);
  await compKey("V","share-source-invalidated");
  await until(async()=>(await targetPixel(10,6))===cyan);
  await compKey("I","share-producer-staged");
  assert.equal(await targetPixel(10,6),cyan,"Pending producer mutations are invisible");
  await compKey("J","share-producer-moved");
  await until(async()=>(await targetPixel(20,6))===cyan);
  assert.equal(await targetPixel(10,6),blue);
  await compKey("K","share-producer-released");
  await until(async()=>(await targetPixel(20,6))===blue);
  await compKey("L","share-consumer-released");
  await compKey("M","blur-staged");
  assert.equal(await targetPixel(7,5),blue,"Pending Gaussian effect is invisible");
  await compKey("N","blur-committed");
  async function isBlurred(x) {
    const pixels=(await targetPixel(x,5))?.split(",").map(Number);
    return pixels?.[0]===0 && pixels[1]>0 && pixels[1]<255 && pixels[2]===255 && pixels[3]===255;
  }
  await until(()=>isBlurred(7));
  await until(()=>isBlurred(0)); // The source providing this pixel is outside the viewport.
  assert.equal(await targetPixel(31,5),cyan,"A single subtree blur does not create a seam between its children");
  assert.equal(await targetPixel(32,5),cyan);
  const softened=await targetPixel(7,5);
  await compKey("O","blur-zero-staged");
  assert.equal(await targetPixel(7,5),softened,"Changing effect parameters only takes effect on commit");
  await compKey("P","blur-zero-committed");
  await until(async()=>(await targetPixel(7,5))===blue);
  assert.equal(await targetPixel(8,5),cyan);
  assert.equal(await targetPixel(0,5),blue);
  await compKey("R","blur-released");
  await until(async()=>(await targetPixel(8,5))===blue);
  await compKey("S","clip-staged");
  assert.equal(await targetPixel(9,3),blue);
  await compKey("T","clip-committed");
  await until(async()=>(await targetPixel(9,3))===cyan);
  assert.equal(await targetPixel(8,3),blue,"The leaf's own clip trims the parent's left edge");
  assert.equal(await targetPixel(14,7),cyan);
  assert.equal(await targetPixel(15,7),blue,"Clip rectangles are right/bottom exclusive");
  assert.equal(await targetPixel(14,8),blue);
  assert.equal(await targetPixel(22,3),cyan,"Clipping a subtree cannot clip its sibling");
  await compKey("U","clip-object-staged");
  assert.equal(await targetPixel(9,3),cyan,"Mutating a retained clip is transactional");
  await compKey("W","clip-object-committed");
  await until(async()=>(await targetPixel(9,3))===blue);
  assert.equal(await targetPixel(22,3),cyan);
  await compKey("X","clip-rectangle-committed");
  await until(async()=>(await targetPixel(15,3))===cyan);
  assert.equal(await targetPixel(19,3),blue);
  assert.equal(await targetPixel(12,10),blue);
  await compKey("Y","clip-removed");
  await until(async()=>(await targetPixel(12,10))===cyan);
  assert.equal(await targetPixel(19,10),blue,"A descendant clip survives clearing its parent clip");
  await compKey("Z","clip-empty");
  await until(async()=>(await targetPixel(12,10))===blue);
  assert.equal(await targetPixel(22,3),cyan);
  await compKey("1","affine-identity");
  await until(async()=>(await targetPixel(7,5))===cyan);
  assert.equal(await targetPixel(6,5),blue);
  assert.equal(await targetPixel(15,5),blue);
  await compKey("2","affine-staged");
  assert.equal(await targetPixel(7,5),cyan,"Matrix object mutations do not alter the committed scene");
  await compKey("3","affine-shifted");
  await until(async()=>(await targetPixel(12,5))===cyan);
  assert.equal(await targetPixel(7,5),blue);
  await compKey("4","affine-rotated");
  await until(async()=>(await targetPixel(19,12))===cyan);
  assert.equal(await targetPixel(24,19),cyan,"Rotating a parent rotates the child, offsets, and local clip");
  assert.equal(await targetPixel(18,12),blue);
  assert.equal(await targetPixel(25,19),blue);
  assert.equal(await targetPixel(24,20),blue);
  await compKey("5","affine-skewed");
  await until(async()=>(await targetPixel(26,5))===cyan);
  assert.equal(await targetPixel(24,5),blue);
  assert.equal(await targetPixel(27,10),blue,"The skewed clip uses a polygon, not its bounding box");
  assert.equal(await targetPixel(31,10),cyan);
  await compKey("6","affine-degenerate");
  await until(async()=>(await targetPixel(26,5))===blue);
  await compKey("7","affine-scaled");
  await until(async()=>(await targetPixel(9,5))===cyan);
  assert.equal(await targetPixel(8,5),blue,"OffsetX is applied before the visual's own scale");
  assert.equal(await targetPixel(24,5),cyan);
  assert.equal(await targetPixel(25,5),blue);
  console.log("DComp static and shared-scene affine transforms render committed pixels");
  await compKey("0","group-committed");
  await until(async()=>(await targetPixel(18,7))===cyan);
  assert.equal(await targetPixel(17,7),blue,"Nested groups apply transforms in list order");
  assert.equal(await targetPixel(18,6),blue,"Both retained translations affect Y");
  assert.equal(await targetPixel(33,7),cyan);
  assert.equal(await targetPixel(34,7),blue);
  await compKey("A","group-mutation-staged");
  assert.equal(await targetPixel(18,7),cyan,"Mutating a shared child transform is staged until Commit");
  await compKey("B","group-mutation-committed");
  await until(async()=>(await targetPixel(18,7))===blue);
  assert.equal(await targetPixel(26,7),blue);
  assert.equal(await targetPixel(27,7),cyan);
  await compKey("C","group-reversed");
  await until(async()=>(await targetPixel(15,6))===cyan);
  assert.equal(await targetPixel(14,6),blue,"Reversing scale and translation produces a different location");
  assert.equal(await targetPixel(30,6),cyan);
  assert.equal(await targetPixel(31,6),blue);
  console.log("DComp retained transform groups apply ordered matrix and translation objects to true guest pixels");
  await compKey("D","opacity-staged");
  await until(async()=>(await targetPixel(14,6))===blue);
  await click(compTarget);
  const rgbNear=async(x,y,r,g,b)=>{
    const [rr,gg,bb,a]=(await targetPixel(x,y)).split(",").map(Number);
    return a===255 && Math.abs(rr-r)<=1 && Math.abs(gg-g)<=1 && Math.abs(bb-b)<=1;
  };
  await compKey("E","opacity-layer-committed");
  await until(()=>rgbNear(14,6,128,0,127));
  assert.equal(await rgbNear(6,6,0,128,255),true,"Layer blends once, and the lower cyan is hidden by overlapping red");
  assert.equal(await rgbNear(33,6,128,0,127),true);
  assert.equal(await targetPixel(3,6),blue);
  await compKey("8","visual-opacity-staged");
  assert.equal(await rgbNear(14,6,128,0,127),true,"Visual3 opacity is staged until Commit");
  await compKey("9","visual-opacity-committed");
  await until(()=>rgbNear(14,6,64,0,191));
  await compKey("V","visual-hidden");
  await until(async()=>(await targetPixel(14,6))===blue);
  await compKey("L","visual-visible");
  await until(()=>rgbNear(14,6,128,0,127));
  await compKey("F","opacity-multiply-staged");
  assert.equal(await rgbNear(14,6,128,0,127),true,"Opacity mode changes require Commit");
  await compKey("G","opacity-multiply-committed");
  await until(()=>rgbNear(14,6,128,64,127));
  assert.equal(await rgbNear(6,6,0,128,255),true);
  assert.equal(await rgbNear(33,6,128,0,127),true);
  await compKey("H","opacity-child-layer");
  await until(()=>rgbNear(14,6,128,0,127));
  await compKey("I","opacity-clamped-opaque");
  await until(async()=>(await targetPixel(14,6))===red);
  assert.equal(await targetPixel(6,6),cyan);
  await compKey("J","opacity-clamped-zero");
  await until(async()=>(await targetPixel(14,6))===blue);
  assert.equal(await targetPixel(6,6),blue);
  await compKey("K","opacity-removed");
  await until(async()=>(await targetPixel(14,6))===red);
  console.log("DComp grouped opacity differs from per-source alpha and respects inherited mode and Commit");
  await compKey("M","sampling-default-nearest");
  await until(async()=>(await targetPixel(20,8))===green);
  assert.equal(await targetPixel(19,8),red,"All-inherited sampling defaults to nearest");
  await compKey("N","sampling-linear-staged");
  assert.equal(await targetPixel(19,8),red,"The sampler only changes on Commit");
  await compKey("O","sampling-linear-committed");
  const redGreenBlend=async x=>{
    const [r,g,b,a]=(await targetPixel(x,8)).split(",").map(Number);
    return r>0 && r<255 && g>0 && g<255 && b===0 && a===255;
  };
  await until(()=>redGreenBlend(19));
  assert.equal(await redGreenBlend(20),true,"Parent linear mode is inherited over multiple levels");
  assert.equal(await targetPixel(17,8),red);
  assert.equal(await targetPixel(22,8),green);
  await compKey("P","sampling-child-nearest");
  await until(async()=>(await targetPixel(19,8))===red);
  assert.equal(await targetPixel(20,8),green);
  await compKey("R","sampling-child-inherit");
  await until(()=>redGreenBlend(19));
  await compKey("S","sampling-nearest-restored");
  await until(async()=>(await targetPixel(19,8))===red);
  assert.equal(await targetPixel(20,8),green);
  console.log("DComp transformed bitmaps honor committed nearest, linear and inherited sampling");
  await compKey("T","rounded-clip-committed");
  await until(async()=>(await targetPixel(26,4))===red);
  for (const [x,y] of [[8,3],[27,3],[8,16],[27,16]])
    assert.equal(await targetPixel(x,y),cyan,"Each corner clips to its own ellipse");
  for (const [x,y] of [[11,5],[26,4],[10,15],[24,15]])
    assert.equal(await targetPixel(x,y),red,"Interior pixels survive the corner clip");
  await compKey("U","rounded-corner-staged");
  assert.equal(await targetPixel(8,3),cyan,"Changing a retained radius does not mutate committed pixels");
  await compKey("W","rounded-corner-squared");
  await until(async()=>(await targetPixel(8,3))===red);
  assert.equal(await targetPixel(27,3),cyan,"Zero radius squares only the changed corner");
  await compKey("X","rounded-clip-rotated");
  await until(async()=>(await targetPixel(28,3))===blue);
  assert.equal(await targetPixel(26,6),red,"Rotation carries the curved clip with its visual");
  assert.equal(await targetPixel(28,22),blue,"Rotating preserves different corner radii");
  await compKey("Y","overlapping-radius-rejected");
  assert.equal(await targetPixel(26,6),red,"Out-of-scope clipped geometry cannot replace a committed scene");
  console.log("DComp per-corner static clip ellipses follow committed visual transforms");
  await compKey("Z","soft-rounded-staged");
  await until(async()=>(await targetPixel(11,5))===red);
  assert.equal(await targetPixel(9,4),cyan,"Uncommitted SOFT keeps the curved edge aliased");
  const cyanRedBlend=async(x,y)=>{
    const [r,g,b,a]=(await targetPixel(x,y)).split(",").map(Number);
    return r>0 && r<255 && g>0 && g<255 && b===g && a===255;
  };
  await compKey("C","soft-rounded-committed");
  await until(()=>cyanRedBlend(9,4));
  assert.equal(await targetPixel(8,3),cyan,"Soft edge leaves the fully outside pixel intact");
  assert.equal(await targetPixel(11,5),red,"Soft edge keeps interior pixels opaque");
  await compKey("D","hard-rounded-child");
  await until(async()=>(await targetPixel(9,4))===cyan);
  await compKey("E","soft-bitmap-fraction");
  await until(()=>cyanRedBlend(8,8));
  assert.equal(await rgbNear(8,8,64,191,191),true,"A quarter-pixel bitmap edge contributes one quarter once");
  assert.equal(await targetPixel(9,8),red);
  await compKey("F","hard-bitmap-default");
  await until(async()=>(await targetPixel(8,8))===cyan);
  assert.equal(await targetPixel(9,8),red,"Hard bitmap uses pixel-center coverage");
  console.log("DComp hard and soft modes preserve distinct geometric border coverage in actual guest pixels");
  await compKey("Q");
  assert.equal(await until(async()=>{
    const status=await compStatus();
    return status && status!=="Running" ? status : undefined;
  }),"Exit code 42");
  console.log("DComp HWND, shared graphs, Gaussian blur and rectangular clips render real committed pixels");

  // Browser HiDPI presentation does not virtualize GDI's actual backing.
  const [viewWidth,viewHeight] = await evaluate("[innerWidth,innerHeight]");
  await call("Emulation.setDeviceMetricsOverride",
    {width:viewWidth,height:viewHeight,deviceScaleFactor:2,mobile:false});
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?gdi-region`,
  });
  assert.equal(await evaluate("devicePixelRatio"),2);
  const regionFrame = frame("Region Paint");
  const regionStatus = () => evaluate("location.search === '?gdi-region' ? document.querySelector('#status')?.textContent : undefined");
  const expectedRegionPixels = ["17,34,51,255", "18,52,86,255", "16,112,32,255",
                                "17,34,51,255", "237,203,169,255",
                                "208,96,16,255", "17,34,51,255", "17,34,51,255", "16,64,224,255",
                                "17,34,51,255", "255,85,0,255", "0,170,238,255", "18,52,86,255",
                                "17,34,51,255", "18,52,86,255", "0,0,0,255",
                                "8,154,60,255", "31,55,247,255",
                                "101,140,139,255", "17,34,51,255", "4,5,6,255",
                                "128,160,64,255", "128,160,64,255", "17,34,51,255",
                                "128,160,64,255", "128,160,64,255", "17,34,51,255",
                                "128,160,64,255", "128,160,64,255", "17,34,51,255", "128,160,64,255",
                                "17,34,51,255", "128,160,64,255", "128,160,64,255", "17,34,51,255",
                                "128,160,64,255", "3,22,101,255", "17,34,51,255", "128,160,64,255",
                                "17,34,51,255", "17,34,51,255",
                                "0,0,0,255", "56,153,113,255", "104,36,172,255", "17,34,51,255",
                                "17,34,51,255", "90,135,202,255", "17,34,51,255", "231,71,61,255",
                                "90,135,202,255", "17,34,51,255",
                                "17,34,51,255", "225,82,45,255", "225,82,45,255", "19,157,123,255",
                                "80,92,218,255", "80,92,218,255", "17,34,51,255", "17,34,51,255",
                                "70,70,112,255", "60,100,112,255", "40,115,112,255",
                                "17,34,51,255", "17,34,51,255", "17,34,51,255",
                                "17,34,51,255", "29,119,230,255", "245,132,49,255", "17,34,51,255",
                                "95,211,61,255", "211,41,172,255", "17,34,51,255",
                                "216,59,73,255", "85,187,37,255", "59,83,219,255", "217,175,51,255",
                                "17,34,51,255", "140,60,20,255", "255,255,255,255", "140,60,20,255"];
  await until(async () => {
    const status = await regionStatus();
    if (status && status !== "Running") throw Error(status);
    return await evaluate(`(() => {
      const ctx=document.querySelector("canvas[aria-label='Region Paint']")?.getContext("2d");
      const positions=[[4,7],[7,7],[7,5],[16,16],[9,7],[30,2],[31,2],[30,3],[31,3],
                       [34,6],[35,6],[36,6],[35,7],[36,7],[37,7],[38,7],[42,7],[43,7],[50,8],[51,8],[52,8],
                       [55,10],[56,10],[57,11],[58,11],[60,12],[61,13],
                       [63,20],[66,20],[66,21],[66,22],[66,23],[68,22],[70,22],[70,24],
                       [36,41],[37,42],[38,43],[42,46],[43,46],[42,47],[8,40],[9,41],[11,42],[13,42],
                       [49,36],[50,36],[54,36],[52,38],[55,39],[55,40],
                       [60,44],[60,45],[61,46],[63,45],[64,46],[65,45],[66,45],[60,47],
                       [20,42],[21,41],[22,40],[19,41],[23,41],[21,39],
                       [71,44],[72,44],[73,44],[74,44],[72,45],[73,45],[74,45],
                       [72,30],[73,30],[72,31],[73,31],[5,40],[5,43],[27,40],[27,43]];
      const expected=${JSON.stringify(JSON.stringify(expectedRegionPixels))};
      return ctx && [0,80].every(dx=>JSON.stringify(positions.map(([x,y])=>
        ctx.getImageData(x+dx,y,1,1).data.join(",")))===expected);
    })()`);
  });
  await click(regionFrame + " [data-control=close]");
  assert.equal(await until(async () => {
    const status = await regionStatus();
    return status && status !== "Running" ? status : undefined;
  }), "Exit code 42");
  await call("Emulation.clearDeviceMetricsOverride");
  console.log("GDI clipped regions, bitmap brushes, ROP3/ROP2, SetPixel, connected strokes, rectangles, compatible bitmaps, logical mapping, reflected blits, matched source clipping, DIB readback and transparent/opaque hatch backgrounds match in browser pixels");
  console.log("Real window DC backing scale stays 1:1 at browser DPR 2");

  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?gdi-font`,
  });
  assert.equal(await until(async()=>{
    const status=await evaluate("location.search === '?gdi-font' ? document.querySelector('#status')?.textContent : undefined");
    return status && status!=="Running" ? status : undefined;
  }), "Exit code 42");
  console.log("GDI logical Unicode font requests and selected DC lifetimes pass in Chromium");

  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?gdi-font-metrics`,
  });
  assert.equal(await until(async()=>{
    const status=await evaluate("location.search === '?gdi-font-metrics' ? document.querySelector('#status')?.textContent : undefined");
    return status && status!=="Running" ? status : undefined;
  }), "Exit code 42");
  assert.deepEqual(await evaluate("window.fontFileRequests.map(path=>path.toLowerCase())"),
    ["brokenmetrics.ttf","absentmetrics.ttf","executemetrics.ttf","executemetrics.ttf",
      "executemetrics.ttf"].map(name=>"c:\\fixture\\"+name));
  console.log("GDI font metrics and retained DirectWrite glyph lookup use exact supplied bytes in Chromium");

  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?gdi-scaled-dib`,
  });
  assert.equal(await until(async()=>{
    const status=await evaluate("location.search === '?gdi-scaled-dib' ? document.querySelector('#status')?.textContent : undefined");
    return status && status!=="Running" ? status : undefined;
  }), "Exit code 42");
  console.log("Scaled DIB bit order and clipped pixel writes pass in the actual browser guest");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?gdi-font-render`,
  });
  const fontWindowStatus=()=>evaluate("location.search==='?gdi-font-render' ? document.querySelector('#status')?.textContent : undefined");
  const outlinePixels=await until(async()=>{
    const status=await fontWindowStatus();
    if (status && status!=="Running") throw Error(status);
    return evaluate(`(() => {
      const ctx=document.querySelector("canvas[aria-label='TrueType Guest']")?.getContext("2d");
      if (!ctx) return;
      const pixels=[[7,21],[8,21],[13,21],[25,14],[38,8],[50,15],[50,34],[56,34],[40,41],[44,43]]
        .map(([x,y])=>Array.from(ctx.getImageData(x,y,1,1).data).join(","));
      return pixels[1]==="0,0,0,255" && pixels[4]==="255,255,255,255" ? pixels : undefined;
    })()`);
  });
  assert.deepEqual(outlinePixels,["220,230,240,255","0,0,0,255","220,230,240,255",
    "0,0,0,255","255,255,255,255","220,230,240,255",
    "255,255,255,255","220,230,240,255","0,0,0,255","255,255,255,255"]);
  const glyphCanvas="canvas[aria-label='TrueType Guest']";
  await click(glyphCanvas);
  await call("Input.dispatchKeyEvent",{type:"keyDown",key:"q",code:"KeyQ",windowsVirtualKeyCode:81});
  assert.equal(await until(async()=>{
    const status=await fontWindowStatus();
    return status && status!=="Running" ? status : undefined;
  }),"Exit code 42");
  console.log("GDI paints TrueType curves, winding holes, and clipped opaque text backgrounds in Chromium window pixels");

  await call("Page.navigate",{
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?custom-cursor`,
  });
  const cursorCanvas="canvas[aria-label='Guest Cursor']";
  for (const [hotspot,expected] of [
    [" 8 16,",[32,32,208,48,32,255,208,48,32,255,208,48,32,255]],
    [" 4 1,",[17,5,0,0,0,255,255,255,255,255,0,0,0,0]],
  ]) {
    await until(async()=>{
      const status=await evaluate("location.search==='?custom-cursor' && document.querySelector('#status')?.textContent");
      if (status && status!=="Running") throw Error(status);
      return evaluate(`${query(cursorCanvas)}?.style.cursor.includes('${hotspot}') &&
        ${query(cursorCanvas)}.getBoundingClientRect().width===120`);
    });
    const reply=await call("Runtime.evaluate",{awaitPromise:true,returnByValue:true,expression:`
      (async()=>{
        const image=new Image(),canvas=document.createElement('canvas');
        image.src=${query(cursorCanvas)}.style.cursor.split('"')[1];
        await image.decode();
        const ctx=canvas.getContext('2d');
        ctx.drawImage(image,0,0);
        return [image.width,image.height,...ctx.getImageData(0,0,3,1).data];
      })()`});
    assert.deepEqual(reply.result.value,expected);
    const rect=await box(cursorCanvas);
    await mouse("mousePressed",rect.x+24,rect.y+23);
    await mouse("mouseReleased",rect.x+24,rect.y+23);
  }
  assert.equal(await until(()=>evaluate(
    "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]")),"Exit code 42");
  console.log("Guest CUR files and monochrome cursor copies preserve mask planes, hotspots and click coordinates");

  for (const mode of ["thread-input","wow64-thread-input","input-idle","wow64-input-idle",
    "draw-edge","wow64-draw-edge","trackbar","wow64-trackbar"]) {
    await call("Page.navigate",{
      url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?${mode}`,
    });
    assert.equal(await until(()=>evaluate(
      `location.search==='?${mode}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`
    )), "Exit code 42",mode);
  }
  console.log("Attached guest threads share keyboard state until the final detach on both architectures");
  console.log("PE32 and PE32+ input idle waits distinguish console, suspended, message-waiting and terminated processes");
  console.log("PE32 and PE32+ draw rectangular and diagonal edges with native colors, insets and DC state");
  console.log("Wine trackbars deliver signed values, keyboard steps and mouse drag events to both guest ABIs");
  for (const mode of ["menu-geometry","wow64-menu-geometry"]) {
    await call("Page.navigate",{
      url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?${mode}`,
    });
    const menuTitle=title=>until(async()=>{
      const status=await evaluate(`location.search==='?${mode}' && document.querySelector('#status')?.textContent`);
      if (status && status!=="Running") throw Error(mode+" "+status);
      return evaluate(`${query(".execute-title")}?.textContent==='${title}'`);
    });
    await menuTitle("Menu geometry");
    const menu=".execute-window > nav";
    assert.deepEqual(await evaluate(`(nav=>[nav.offsetHeight,nav.firstElementChild.offsetHeight,
      nav.lastElementChild.offsetHeight,nav.offsetWidth===nav.parentNode.querySelector('canvas').offsetWidth])
      (${query(menu)})`),[19,19,19,true]);
    await click(menu+" > details > summary");
    await menuTitle("Menu open");
    await click(menu+" > details button");
    assert.equal(await until(()=>evaluate(
      "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]")),"Exit code 42");
  }
  console.log("Guest menu rectangles, system submenus and open item focus follow the desktop on both architectures");

  await call("Page.navigate",{
    url: `http://127.0.0.1:${server.address().port}/tests/process-family.html?choose-color`,
  });
  const colorCanvas=".execute-window > canvas";
  // Use dialog units to match the same controls with different installed fonts.
  const colorPixel=(x,y)=>`(c=>c && c.getContext('2d')?.getImageData(
    Math.round(c.width*${x}/309),Math.round(c.height*${y}/192),1,1).data.join(','))(${query(colorCanvas)})`;
  const preview=colorPixel(175,136);
  const expectColor=rgb=>until(()=>evaluate(`${preview}==='${rgb},255'`));
  async function colorPointer(type,x,y) {
    const b=await box(colorCanvas);
    await mouse(type,b.x+b.width*x/309,b.y+b.height*y/192);
  }
  async function colorClick(x,y) {
    await colorPointer("mousePressed",x,y);
    await colorPointer("mouseReleased",x,y);
  }
  await until(async()=>{
    const status=await evaluate("location.search==='?choose-color' && document.querySelector('#status')?.textContent");
    if (status && status!=="Running") throw Error(status);
    return evaluate(`${preview}==='128,64,147,255' && ${colorPixel(15,125)}==='42,77,193,255'`);
  });
  assert.equal(await evaluate(colorPixel(15,37)),"255,0,0,255");
  await colorClick(15,125);
  await expectColor("42,77,193");
  await colorClick(290,128);
  for (const [key,code,windowsVirtualKeyCode,modifiers] of [["Control","ControlLeft",17,2],["a","KeyA",65,2]])
    await call("Input.dispatchKeyEvent",{type:"rawKeyDown",key,code,windowsVirtualKeyCode,modifiers});
  await call("Input.dispatchKeyEvent",{type:"keyUp",key:"a",code:"KeyA",windowsVirtualKeyCode:65,modifiers:2});
  await call("Input.dispatchKeyEvent",{type:"keyUp",key:"Control",code:"ControlLeft",windowsVirtualKeyCode:17});
  for (let n=0;n<2;n++) {
    await call("Input.dispatchKeyEvent",{type:"keyDown",key:"3",code:"Digit3",windowsVirtualKeyCode:51,text:"3"});
    await call("Input.dispatchKeyEvent",{type:"keyUp",key:"3",code:"Digit3",windowsVirtualKeyCode:51});
  }
  await expectColor("33,77,193");
  await colorClick(229,26);
  await until(()=>evaluate(`${preview}!=='33,77,193,255'`));
  await colorPointer("mousePressed",296,20);
  await colorPointer("mouseReleased",296,120);
  await expectColor("0,0,0");
  await colorClick(15,37);
  await expectColor("255,0,0");
  await evaluate(`${query(colorCanvas)}.dataset.accepted='1'`);
  await colorClick(27,178);
  await until(()=>evaluate(`${query(colorCanvas)} && !${query(colorCanvas)}.dataset.accepted &&
    ${preview}==='255,0,0,255'`));
  await colorClick(104,37);
  await expectColor("0,128,192");
  for (const type of ["rawKeyDown","keyUp"])
    await call("Input.dispatchKeyEvent",{type,key:"Escape",code:"Escape",windowsVirtualKeyCode:27});
  assert.equal(await until(()=>evaluate(
    "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]")),"Exit code 42");
  console.log("Common color dialogs preserve caller colors, honor hooks and route RGB edits and pointer input");

  async function addFiles(...files) {
    const { root } = await call("DOM.getDocument");
    const { nodeId } = await call("DOM.querySelector", {
      nodeId: root.nodeId,
      selector: "input[type=file]",
    });
    await call("DOM.setFileInputFiles", { nodeId, files });
  }
  async function attach(path) {
    const selector = '.execute-shortcut[aria-label="' + basename(path) + '"]';
    await addFiles(path);
    await box(selector);
    return selector;
  }
  for (const query of ["", "?rules", "?absent", "?x86", "?container", "?delete-value"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/registry.html${query}`,
    });
    const result = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    assert.equal(result, "Exit code 42");
  }
  console.log("AMD64 registry access controls, AppContainer names, text detection, PE32 views and INI reads passed");

  for (const mode of ["large", "guard", "worker"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?stack=${mode}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    if (mode === "guard") assert.match(value, /Guest access violation.*access 2/);
    else assert.equal(JSON.parse(value).code, 42);
  }
  console.log("AMD64 browser startup stack guards and nested worker DLL attaches passed");
  for (const mode of ["read", "write"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?shared=${mode}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    if (mode === "read") assert.equal(JSON.parse(value).code, 42);
    else assert.match(value, /Guest access violation at 0x7ffe0382 \(access 2\)/);
  }
  console.log("Windows shared user data is mapped read-only in Chromium");


  for (const [mode, expected] of [
    ["default-shadow", 43],
    ["default-denied", 43],
    ["default-user", 42],
    ["override", 42],
    ["root", 42],
    ["missing", 43],
    ["linked", 43],
    ["linked-blocked", "Could not resolve dependency kernel32.dll"],
    ["invalid", "Missing DOS header"],
    ["error", "Could not resolve dependency kernelbase.dll"],
  ]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?bundled=${mode}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    if (typeof expected === "string") assert.ok(value.includes(expected), value);
    else {
      const { code, lookedUp, linkedLookups, requested } = JSON.parse(value);
      if (mode === "linked") assert.equal(linkedLookups, 1);
      assert.equal(code, expected, mode);
      if (mode.startsWith("default-") || mode === "missing") {
        assert.deepEqual(lookedUp.filter(path => path.endsWith(".dll")), []);
        assert.deepEqual(requested, []);
      } else if (mode !== "linked") {
        assert.ok(lookedUp.includes(mode === "root" ? "c:\\kernelbase.dll" : "c:\\windows\\system32\\kernelbase.dll"));
      }
    }
  }
  console.log("Bundled DLLs bypass host reads and hooks; explicitly selected filesystem overrides still work");
  // Module lookup reads each candidate once; ordinary file opens still use guest handles.
  for (const [query, reads, output] of [
    ["?skip", 0, "before delay\n"],
    ["", 1, "before delay\ndelay target attached\nafter delay\n"],
    ["?crt", 1, "before delay\ndelay target attached\nafter delay\n"],
    ["?hook", 2, "before delay\n"],
    ["?dll", 1, "delay parent attached\nbefore parent delay\ndelay target attached\n"],
  ]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html${query}`,
    });
    const result = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    assert.deepEqual(JSON.parse(result), { code: 0, reads, output });
  }
  console.log("AMD64 browser delay imports: no startup read, single lazy file open, and missing-DLL hook passed");

  // Runtime compatibility DLLs must not consult the package hook.
  for (const search of ["precedence", "fallback", "none", "private", "private-mismatch", "private-shadow"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?search=${search}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    const { code, output, requested, lookedUp } = JSON.parse(value);
    assert.equal(code, 0);
    const delayed = search === "precedence" || search === "private" ? "package" : "delay";
    const dynamic = search === "precedence" ? "package" : "delay";
    assert.equal(output, "delay parent attached\ndata read used cwd\n" +
      delayed + " target attached\n" + dynamic + " target attached\ndelay target attached\n", search);
    const hook = ["precedence", "fallback"].includes(search);
    assert.deepEqual(requested.map(({ name }) => name), hook
      ? ["delay-parent.dll", "delay-target.dll", "dynamic-target.dll"] : []);
    if (search.startsWith("private")) {
      assert.ok(!lookedUp.some(p => p.includes("outside") || p.includes("signed") || p.includes("..\\")));
      const dir = "c:\\apps\\1.2.3.4\\";
      assert.deepEqual(lookedUp.filter(p => p.endsWith(".manifest")), search === "private-shadow"
        ? [] : ["c:\\apps\\1.2.3.4.manifest", dir + "1.2.3.4.manifest"]);
      assert.equal(lookedUp.includes(dir + "delay-parent.dll"), search === "private");
      assert.equal(lookedUp.includes(dir + "delay-target.dll"), search === "private");
    }
    if (hook) {
      assert.ok(requested.every(({ executablePath }) => executablePath === "C:\\apps\\dll-search.exe"));
      assert.equal(requested[0].importerPath, "C:\\apps\\dll-search.exe");
      assert.equal(requested[1].importerPath, "C:\\" +
        (search === "precedence" ? "package" : "apps") + "\\delay-parent.dll");
    }
    assert.deepEqual(lookedUp.filter(path => path.endsWith("\\neighbor.dat")), ["c:\\cwd\\neighbor.dat", "c:\\cwd\\neighbor.dat"]);
    assert.deepEqual(lookedUp.filter(path => path.endsWith("\\dynamic-target.dll")),
      (search === "precedence" ? ["c:\\missing\\dynamic-target.dll", "c:\\package\\dynamic-target.dll"]
        : search === "fallback" ? ["c:\\missing\\dynamic-target.dll", "c:\\unused\\dynamic-target.dll", "c:\\apps\\dynamic-target.dll"]
        : ["c:\\apps\\dynamic-target.dll"]).concat("c:\\explicit\\dynamic-target.dll"));
  }
  console.log("Package precedence, private assemblies, fallbacks, direct paths and working-directory file reads passed");

  for (const mode of ["eager", "delay"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?apiSet=${mode}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    const { code, requested, lookedUp } = JSON.parse(value);
    assert.equal(code, 42);
    assert.deepEqual(requested.map(({ name }) => name).sort(), ["api-set-forward.dll", "combase.dll"]);
    assert.equal(lookedUp.filter(path => path === "c:\\package\\combase.dll").length, 1);
    assert.ok(!lookedUp.some(path => path.includes("ms-win-core-winrt-error") || path.includes("appchromeapi")));
  }
  console.log("Wine API Set contracts resolve before package DLL searches in Chromium");

  for (const [mode, schema] of [
    ["eager", "valid"], ["delay", "valid"], ["child", "valid"], ["eager", "invalid"],
  ]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/delay-import.html?apiSet=${mode}&schema=${schema}`,
    });
    const value = await until(async () => {
      const value = await evaluate('document.querySelector("#result")?.value');
      return value && value !== "Running" ? value : undefined;
    });
    if (schema === "invalid") {
      assert.match(value, /Invalid API set schema/);
      continue;
    }
    const { code, requested, lookedUp } = JSON.parse(value);
    assert.equal(code, 42);
    assert.deepEqual(requested.map(({ name }) => name).sort(), [
      "api-set-forward.dll", "ext-ms-onecore-appchromeapi-l1-1-0.dll",
      "schema-default.dll", "schema-forward.dll", "schema-importer.dll",
    ]);
    assert.ok(!lookedUp.some(path => path.includes("ms-win-core-winrt-error") || path.includes("execute-empty")));
  }
  console.log("Host API-set replacement, importer selection, child process and malformed input passed in Chromium");


  await call("Page.navigate", {
    url:
      process.env.EXECUTE_DEMO_URL ??
      "http://127.0.0.1:" + server.address().port,
  });
  await box(".execute-add");
  await evaluate(captureDwmMotion);
  const dwmShortcut=await attach(join(dir,"tests/dwm-browser.exe"));
  await click(dwmShortcut,"left",2);
  await until(async () => (await chromeStyle(target))?.[0] === "rgb(49, 66, 83)" &&
    await evaluate(`document.querySelectorAll('.execute-window').length===4 &&
      [...document.querySelectorAll('.execute-window')].every(window =>
        window.getAnimations().every(a=>a.playState!=='running'))`));
  // Initial window activation and a transform in flight must not steal the key.
  await evaluate(query(target+" canvas")+".focus()");
  const captionIcon=target+" .execute-caption .execute-app-icon";
  assert.ok((await box(captionIcon)).x<(await box(target+" [data-control=close]")).x);
  await dwmKey("R");
  await until(() => rtl(target));
  assert.ok((await box(captionIcon)).x>(await box(target+" [data-control=close]")).x);
  await dwmKey("U");
  await until(async () => (await rtl(target))===false);
  // TrackPopupMenu keeps the guest active, including while entering a submenu.
  const popupOwner = target+' .execute-child canvas[width="13"][height="2"]';
  await until(() => evaluate(query(popupOwner)+"?.isConnected"));
  await evaluate(query(popupOwner)+".focus()");
  for (const cancel of [true, false]) {
    await dwmKey("F");
    await until(() => evaluate("document.activeElement?.matches('.execute-popup button')"));
    assert.equal(await evaluate(query(target)+".hasAttribute('data-active')"),true);
    await click(".execute-popup button");
    await until(() => evaluate("document.activeElement?.textContent === 'Open'"));
    if (cancel) {
      for (const type of ["keyDown","keyUp"])
        await call("Input.dispatchKeyEvent",{type,key:"Escape",code:"Escape",windowsVirtualKeyCode:27});
    } else await click(".execute-popup button:not(:disabled)");
    await until(() => evaluate(query(popupOwner)+"===document.activeElement"));
  }
  await dwmKey("T");
  await until(() => transitionsDisabled(target));
  const minimizeAndRestore=async(title)=>{
    const selector=frame(title);
    await click(selector+" [data-control=minimize]");
    await until(() => evaluate(query(selector)+"?.hidden"));
    await click(".execute-task");
    await until(() => evaluate(`${query('.execute-previews')}?.getAnimations().length===0`));
    await click(`.execute-thumbnail-select[aria-label="${title}"]`);
    await until(() => evaluate(query(selector)+"?.hidden===false && "+query(selector)+".getAnimations().length===0"));
  };
  await minimizeAndRestore("Styled window");
  assert.deepEqual(await motionFor("Styled window"),["window-open"]);
  await minimizeAndRestore("Control window");
  assert.deepEqual(await motionFor("Control window"),["window-open","minimize","restore"]);
  const cardSelector=title=>`.execute-thumbnail-select[aria-label="${title}"]`;
  const peekPolicy=()=>evaluate(query(target)+"?.hasAttribute('data-dwm-no-peek')");
  const isPeeking=selector=>evaluate(query(selector)+"?.hasAttribute('data-peek')");
  const opacity=selector=>evaluate("getComputedStyle("+query(selector)+").opacity");
  async function hover(selector) {
    const r=await box(selector);
    await mouse("mouseMoved",r.x+r.width/2,r.y+r.height/2);
    await until(()=>evaluate(query(selector+":hover")+"!==null"));
  }
  async function openDwmPreview() {
    await hover(".execute-task");
    await until(()=>evaluate(query(".execute-previews:not([inert])")+"?.getAnimations().length===0"));
  }
  const styledCard=cardSelector("Styled window"), controlCard=cardSelector("Control window");
  await evaluate(query(target+" canvas")+".focus()");
  await dwmKey("K");
  await until(() => dwmCloaked(target));
  await until(() => evaluate("!"+query(target)+".hasAttribute('data-active')"));
  await openDwmPreview();
  await until(() => evaluate(query(controlCard)+"!==null && "+query(styledCard)+"===null"));
  await click(control+" canvas");
  await dwmKey("M");
  await until(async () => (await dwmCloaked(target))===false);
  await openDwmPreview();
  await until(() => evaluate(query(styledCard)+"!==null"));
  await evaluate(query(target+" canvas")+".focus()");
  await openDwmPreview();
  await hover(styledCard);
  await until(()=>isPeeking(target));
  assert.equal(await opacity(control),"0");
  await dwmKey("N");
  await until(async()=>(await peekPolicy()) && !(await isPeeking(target)));
  assert.equal(await opacity(control),"1");
  assert.ok((await box(styledCard+" canvas")).width>0);
  await hover(controlCard);
  await until(()=>isPeeking(control));
  assert.equal(await opacity(target),"0");
  await hover(styledCard);
  assert.equal(await isPeeking(target),false);
  assert.equal(await isPeeking(control),false);
  assert.equal(await opacity(control),"1");
  await click(styledCard);
  await until(()=>evaluate("document.activeElement==="+query(target+" > canvas")));
  await dwmKey("P");
  await until(async()=>(await peekPolicy())===false);
  await openDwmPreview();
  await hover(styledCard);
  await until(()=>isPeeking(target));
  assert.equal(await opacity(control),"0");
  await evaluate(query(control+" canvas")+".focus()");
  await dwmKey("E");
  await until(async()=>(await opacity(control))==="1");
  assert.equal(await isPeeking(target),true);
  assert.equal(await isPeeking(control),false);
  assert.equal(await evaluate("getComputedStyle("+query(control)+").pointerEvents"),"none");
  await dwmKey("I");
  await until(async()=>(await opacity(control))==="0");
  assert.equal(await isPeeking(target),true);
  await dwmKey("E");
  await until(async()=>(await opacity(control))==="1");
  await hover(controlCard);
  await until(()=>isPeeking(control));
  assert.equal(await opacity(target),"0");
  await click(controlCard);
  await until(()=>evaluate("!"+query(".execute-previews")));
  await click(control+" [data-control=minimize]");
  await until(()=>evaluate(query(control)+"?.hidden"));
  await openDwmPreview();
  await hover(styledCard);
  await until(()=>isPeeking(target));
  assert.equal(await evaluate("getComputedStyle("+query(control)+").display"),"none");
  await click(styledCard);
  await until(()=>evaluate("!"+query(".execute-previews")));
  await click(target+" [data-control=close]");
  await until(() => evaluate("!"+query(target)+" && !"+query(".execute-task")));
  assert.deepEqual(await motionFor("Styled window"),["window-open"]);
  await click(dwmShortcut,"right");
  await click(".execute-popup button:last-child");
  await until(() => evaluate("!"+query(dwmShortcut)));
  console.log("Desktop honors mirrored DWM chrome, per-window motion and both taskbar Peek policies");
  const neighbor = join(profile, "neighbor.dat");
  const contents = Buffer.alloc(65540);
  contents[0] = 65;
  contents[65539] = 90;
  writeFileSync(neighbor, contents);
  await addFiles(neighbor);
  for (const bits of [32, 64]) {
    const shortcut = await attach(join(dir, `tests/Reader ${bits}.exe`));
    await click(shortcut, "left", 2);
    await until(() =>
      evaluate(query(".execute-title") + "?.textContent==='Read sibling file'"),
    );
    assert.equal(
      await evaluate(query(".execute-task") + ".ariaLabel"),
      "C:\\Apps\\Reader " + bits + ".exe",
    );
    await click("[data-control=close]");
    await until(() => evaluate("!" + query(".execute-window")));
    await click(shortcut, "right");
    await click(".execute-popup button:last-child");
    await until(() => evaluate("!" + query(shortcut)));
  }
  console.log(
    "PE32 and PE32+ read adjacent files using their full launch paths",
  );
  const shortcut = await attach(join(dir, "tests/tray.exe"));
  const before = await box(shortcut);
  await drag(shortcut, 55, 33);
  assert.equal(Math.round((await box(shortcut)).x - before.x), 55);
  await click(shortcut, "right");
  await click(".execute-popup button:nth-child(2)");
  await call("Input.insertText", { text: "Notification test" });
  // A closed guest's EditContext must release text input to the desktop.
  assert.equal(await evaluate("document.activeElement?.value"), "Notification test");
  await call("Input.dispatchKeyEvent", { type: "keyDown", key: "Enter" });
  const renamed = '.execute-shortcut[aria-label="Notification test"]';
  await click(renamed, "left", 2);
  await until(() => evaluate(query(".execute-tray img") + "?.naturalWidth>0"));
  assert.notEqual(
    await evaluate(query(".execute-tray img") + ".src"),
    await evaluate(query(".execute-shortcut img") + ".src"),
  );
  await until(() => evaluate(query(".execute-window") + ".hidden"));
  await click(".execute-tray button", "right");
  await box(".execute-popup button");
  assert.equal(
    await evaluate(query(".execute-popup button") + "?.textContent"),
    "Exit fixture",
  );
  await click(".execute-popup button");
  await until(() =>
    evaluate(
      "!" + query(".execute-task") + " && !" + query(".execute-tray button"),
    ),
  );
  await click(renamed, "right");
  await click(".execute-popup button:last-child");
  await until(() => evaluate("!" + query(".execute-shortcut")));
  console.log(
    "Desktop shortcuts and tray callback, resource icon and guest popup passed",
  );
  const taskbarFixture = await attach(join(dir, "tests/taskbar.exe"));
  await click(taskbarFixture, "left", 2);
  await until(() =>
    evaluate("document.querySelectorAll('.execute-window').length===5"),
  );
  await until(() => evaluate(`(() => {
    const windows = Array.from(document.querySelectorAll('.execute-window'));
    const frame = title => windows.find(w => w.querySelector('.execute-caption')?.textContent.includes(title));
    const popup = frame('No activate'), active = frame('Explicit task');
    return popup && !popup.hidden && active?.contains(document.activeElement) &&
      active.hasAttribute('data-active') && +popup.style.zIndex > +active.style.zIndex;
  })()`));
  // A drop-down can render the list in a child of the non-activating popup.
  // The owner must retain focus even while the mouse button is down.
  // The guest hides and reopens the popup. Its child can already be in
  // the DOM with a zero-sized box, sending both clicks to the parent.
  const choice = await until(() => evaluate(`(() => {
    const child = document.querySelector(".execute-window[data-no-activate] .execute-child canvas");
    if (!child) return;
    const rect = child.getBoundingClientRect();
    const x = rect.x+10, y = rect.y+10;
    if (document.elementFromPoint(x,y) === child) return {x,y};
  })()`));
  for (const type of ["mousePressed","mouseReleased"]) {
    await mouse(type, choice.x, choice.y);
    assert.ok(await evaluate(query(frame("Explicit task"))+".contains(document.activeElement)"));
  }
  await until(() => evaluate(query(frame("Chosen"))+"?.isConnected"));
  assert.ok(await evaluate(query(frame("Explicit task"))+".contains(document.activeElement)"));
  await evaluate(query(".execute-task") + ".focus()");
  await call("Input.dispatchKeyEvent", { type: "keyDown", key: "ArrowUp" });
  await until(() =>
    evaluate(
      "document.querySelectorAll('.execute-thumbnail-select').length===2",
    ),
  );
  assert.deepEqual(
    await evaluate(
      "Array.from(document.querySelectorAll('.execute-thumbnail-select'), b=>b.ariaLabel)",
    ),
    ["Main", "Explicit task"],
  );
  await until(() =>
    evaluate(query(".execute-previews") + ".getAnimations().length===0"),
  );
  await click(".execute-thumbnail-close");
  await until(() =>
    evaluate(
      "!document.querySelector('.execute-task') && !document.querySelector('.execute-window')",
    ),
  );
  // Paint opens two windows and moves a colored tile on VK_RIGHT.
  await evaluate(`window.windowMotion = {};
    const watchFrames = () => {
      for (const a of document.getAnimations()) {
        if (a.id !== "window-open" && a.id !== "window-close") continue;
        const element = a.effect.target;
        const opacity = Number(getComputedStyle(element).opacity);
        if (opacity > 0 && opacity < 1 && Number(getComputedStyle(element).scale) < 1)
          window.windowMotion[a.id] = true;
      }
      requestAnimationFrame(watchFrames);
    };
    requestAnimationFrame(watchFrames);
    window.motion = [];
    document.addEventListener("animationstart", e => {
      window.motion.push(e.animationName);
    })`);
  const paint = await attach(join(dir, "tests/paint.exe"));
  await click(paint, "left", 2);
  await until(() =>
    evaluate(
      "document.querySelectorAll('.execute-window').length===2 && document.querySelector('.execute-task')?.hasAttribute('data-stacked')",
    ),
  );
  const first = ".execute-window:has(canvas[aria-label='Paint A'])";
  const second = ".execute-window:has(canvas[aria-label='Paint B'])";
  async function checkPlacement(selector, expected) {
    const { x, y, centeredX, centeredY } = await evaluate(`(() => {
      const frame = ${query(selector)}, area = frame.parentElement;
      return { x: frame.offsetLeft, y: frame.offsetTop,
        centeredX: (area.clientWidth - frame.offsetWidth) / 2,
        centeredY: (area.clientHeight - frame.offsetHeight) / 2 };
    })()`);
    const [left, top] = expected ?? [centeredX, centeredY];
    assert.ok(Math.abs(x-left)<=0.5 && Math.abs(y-top)<=0.5,
      `Window at (${x}, ${y}), expected (${left}, ${top})`);
  }
  await checkPlacement(first, [367,-7]);
  // Paint B is a popup in this fixture. CW_USEDEFAULT resolves to (0,0)
  // for popups. The PE32 run below uses an overlapped window instead.
  await checkPlacement(second, [0,0]);
  const pixel = (selector, x, y) =>
    query(selector + " canvas") +
    `.getContext('2d').getImageData(${x},${y},1,1).data[0]`;
  await until(() =>
    evaluate(
      pixel(first, 140, 80) + "===28 && " + pixel(second, 110, 60) + "===28",
    ),
  );
  await evaluate(query(first) + ".focus()");
  assert.ok(await evaluate("document.activeElement===" + query(first)));
  await call("Input.dispatchKeyEvent", {
    type: "rawKeyDown",
    key: "ArrowRight",
    code: "ArrowRight",
    windowsVirtualKeyCode: 39,
  });
  await call("Input.dispatchKeyEvent", {
    type: "keyUp",
    key: "ArrowRight",
    code: "ArrowRight",
    windowsVirtualKeyCode: 39,
  });
  await until(() => evaluate(pixel(first, 140, 80) + "===244"));
  assert.equal(await evaluate(pixel(second, 110, 60)), 28);
  assert.notEqual(
    await evaluate(
      "getComputedStyle(" + query(first + " .execute-caption") + ").color",
    ),
    await evaluate(
      "getComputedStyle(" + query(second + " .execute-caption") + ").color",
    ),
  );
  await evaluate(query(second + " canvas") + ".focus()");
  async function checkClickActivation(selector) {
    const focus = pixel(selector, 0, 0);
    const activated = pixel(selector, 0, 5);
    await until(() => evaluate(focus + "===90"));
    await evaluate(query(".execute-add") + ".focus()");
    await until(() => evaluate(focus + "!==90 && " + activated + "!==90"));
    await click(selector + " canvas");
    await until(() => evaluate(focus + "===90 && " + activated + "===90"));
  }
  await checkClickActivation(second);
  assert.equal(
    await evaluate(
      "getComputedStyle(" + query(second + " canvas") + ").outlineStyle",
    ),
    "none",
  );
  await click(paint, "left", 2);
  await until(() =>
    evaluate("document.querySelectorAll('.execute-window').length===4"),
  );
  assert.equal(
    await evaluate("document.querySelectorAll('.execute-task').length"),
    1,
  );
  await until(() => evaluate(`(() => {
    const plate = document.querySelector(".execute-task[data-stacked] > .execute-task-plates");
    return plate && getComputedStyle(plate).display !== "none" &&
      ["::before", "::after"].every(side => {
        const style = getComputedStyle(plate, side);
        return style.content !== "none" && parseFloat(style.width) > 0;
      });
  })()`));
  console.log("Stacked taskbar group draws both background plates");
  // Launch a distinct app and sample its neighbor while the centered row reflows.
  await until(() =>
    evaluate(query(".execute-task-slot") + ".getAnimations().length===0"),
  );
  const copy = join(profile, "Second paint.exe");
  copyFileSync(join(dir, "tests/paint.exe"), copy);
  await evaluate(`window.newIconBounds = [];
    document.addEventListener("animationstart", e => {
      if (e.animationName !== "execute-icon-in") return;
      const track = () => {
        const r=e.target.getBoundingClientRect();
        window.newIconBounds.push([r.x,r.y,r.width]);
        if(e.target.getAnimations().some(a=>a.playState==="running")) requestAnimationFrame(track);
      };
      track();
    });
    window.taskPositions = {};
    document.addEventListener("animationstart", e => {
      if (!["execute-slot-in", "execute-slot-out"].includes(e.animationName)) return;
      const neighbor = document.querySelector(".execute-task");
      const samples = window.taskPositions[e.animationName] = [];
      const sample = () => {
        samples.push(neighbor.getBoundingClientRect().left);
        if (e.target.getAnimations().some(a => a.playState === "running")) requestAnimationFrame(sample);
      };
      sample();
    })`);
  await click(await attach(copy), "left", 2);
  const copyTask = '.execute-task[aria-label$="Second paint.exe" i]';
  await until(() =>
    evaluate(
      query(copyTask) +
        "?.closest('.execute-task-slot').getAnimations().length===0",
    ),
  );
  await until(() => evaluate(query(copyTask) + ".getAnimations().length===0"));
  const path = await evaluate("window.newIconBounds");
  assert.ok(path.length >= 3 && path.at(-1)[1] < path[0][1]);
  for (const [x, , w] of path) {
    assert.ok(Math.abs(x - path.at(-1)[0]) < 1);
    assert.equal(w, path.at(-1)[2]);
  }
  await click(copyTask, "right");
  await click(".execute-popup button");
  await until(() => evaluate("!" + query(copyTask)));
  for (const [name, direction] of [
    ["execute-slot-in", -1],
    ["execute-slot-out", 1],
  ]) {
    const positions = await evaluate(
      "window.taskPositions[" + JSON.stringify(name) + "]",
    );
    assert.ok(new Set(positions).size >= 3, name);
    assert.ok((positions.at(-1) - positions[0]) * direction > 1, name);
  }
  await evaluate('document.querySelectorAll(".execute-window")[3].focus()');
  const taskBox = await box(".execute-task");
  const hoverTask = () =>
    mouse(
      "mouseMoved",
      taskBox.x + taskBox.width / 2,
      taskBox.y + taskBox.height / 2,
    );
  await until(() =>
    evaluate(query(".execute-task-slot") + ".getAnimations().length===0"),
  );
  await hoverTask();
  await until(() =>
    evaluate(
      "document.querySelectorAll('.execute-thumbnail-select').length===4",
    ),
  );
  const thumbnail = ".execute-thumbnail canvas";
  await until(() =>
    evaluate(
      query(thumbnail) +
        ".getContext('2d').getImageData(4,24,1,1).data[0]===28",
    ),
  );
  const liveCanvas = query(".execute-thumbnail:last-child canvas");
  const livePixel =
    liveCanvas +
    ".getContext('2d').getImageData(Math.floor(" +
    liveCanvas +
    ".width*110/180), Math.floor(" +
    liveCanvas +
    ".height/2),1,1).data[0]";
  await until(() => evaluate(livePixel + "===28"));
  for (const type of ["rawKeyDown", "keyUp"])
    await call("Input.dispatchKeyEvent", {
      type,
      key: "ArrowRight",
      code: "ArrowRight",
      windowsVirtualKeyCode: 39,
    });
  await until(() => evaluate(livePixel + "===244"));
  const card = await box(".execute-thumbnail-select");
  await mouse("mouseMoved", card.x + card.width / 2, card.y + card.height / 2);
  await until(() => evaluate(query(first) + ".hasAttribute('data-peek')"));
  await click(".execute-thumbnail-select");
  await until(() => evaluate("document.activeElement===" + query(first + " > canvas")));
  await click(".execute-task", "right");
  assert.equal(
    await evaluate(query(".execute-popup button") + ".textContent"),
    "Close all windows",
  );
  await click(".execute-popup button");
  await until(() =>
    evaluate(
      "!document.querySelector('.execute-task') && !document.querySelector('.execute-window')",
    ),
  );
  await click(paint, "left", 2);
  await until(() =>
    evaluate("document.querySelectorAll('.execute-window').length===2"),
  );
  await hoverTask();
  await until(() =>
    evaluate("document.querySelectorAll('.execute-thumbnail').length===2"),
  );
  await until(() =>
    evaluate(query(".execute-previews") + ".getAnimations().length===0"),
  );
  await click(".execute-thumbnail-close");
  await until(() =>
    evaluate("document.querySelectorAll('.execute-window').length===1"),
  );
  await sleep(450);
  assert.ok(
    await evaluate(
      query(".execute-previews:not([inert])") +
        "?.querySelectorAll('.execute-thumbnail').length===1",
    ),
  );
  await click(".execute-thumbnail-select");
  await until(() => evaluate("!" + query(".execute-previews")));
  await click(".execute-task", "right");
  assert.equal(
    await evaluate(query(".execute-popup button") + ".textContent"),
    "Close window",
  );
  await click(".execute-popup button");
  await until(() => evaluate("!document.querySelector('.execute-task')"));
  console.log(
    "Window-level keyboard routing, active frame and four windows under one taskbar button passed",
  );
  for (const name of [
    "execute-slot-in",
    "execute-slot-out",
    "execute-icon-in",
    "execute-icon-out",
    "execute-flyout-in",
    "execute-flyout-out",
  ])
    assert.ok(
      await evaluate("window.motion.includes(" + JSON.stringify(name) + ")"),
      name,
    );
  assert.deepEqual(await evaluate("window.windowMotion"), {
    "window-open": true,
    "window-close": true,
  });
  const previousPage = await evaluate("performance.timeOrigin");
  await call("Page.reload");
  await until(() => evaluate("performance.timeOrigin !== " + previousPage));
  await box(".execute-add");
  await click(await attach(join(dir, "tests/paint32.exe")), "left", 2);
  await until(() => evaluate(query(second) + "?.hidden"));
  await checkPlacement(first, [367,-7]);
  // Resize after creation so measuring an invisible frame or the initial area fails.
  await call("Emulation.setDeviceMetricsOverride", {width: 1021, height: 735, deviceScaleFactor: 1, mobile: false});
  async function placementKey(number, target) {
    const focusStrip = pixel(target, 0, 0);
    await click(target + " canvas");
    // Canvas focus can precede WM_SETFOCUS after a pointer event. Paint is the
    // guest's acknowledgement; DOM focus alone is not sufficient.
    await until(() => evaluate(
      `${query(target + " canvas")} === document.activeElement && ${focusStrip} === 90`,
    ));
    const key = "F" + number;
    const send = type => call("Input.dispatchKeyEvent", {
      type, key, code: key, windowsVirtualKeyCode: 111 + number,
    });
    await send("rawKeyDown");
    // The fixture renders its down state before allowing the release to
    // perform ShowWindow, which can legitimately change the focused HWND.
    await until(() => evaluate(`${query(target + " canvas")} && ${focusStrip} === 70`));
    assert.equal(await evaluate(query(second) + "?.hidden"), number === 2);
    await send("keyUp");
  }
  await placementKey(2, first);
  await until(() => evaluate(query(second) + "?.hidden===false"));
  await checkPlacement(second);
  // ShowWindow(SW_SHOW) must transfer browser focus as well as guest focus.
  // A pointer click here would hide keys still going to the previous window.
  async function checkEnterWithoutClick(target) {
    const canvas = query(target + " canvas");
    const strip = pixel(target, 0, 0);
    await until(() => evaluate(canvas + "===document.activeElement && " + strip + "===90"));
    for (const [type, red] of [["rawKeyDown", 28], ["keyUp", 90]]) {
      await call("Input.dispatchKeyEvent", {
        type, key: "Enter", code: "Enter", windowsVirtualKeyCode: 13,
      });
      await until(() => evaluate(strip + "===" + red));
    }
  }
  await checkEnterWithoutClick(second);
  await until(() => evaluate(query(second) + ".getAnimations().length===0"));
  await drag(second + " .execute-title", 45, 22);
  assert.ok(await evaluate(`((frame) => {
    const client = frame.querySelector(":scope > canvas");
    return !frame.editContext && document.activeElement === client &&
      (!window.EditContext || !!client.editContext);
  })(${query(second)})`), "Dragging a caption must leave text input on the guest canvas");
  const moved = await evaluate(`[${query(second)}.offsetLeft,${query(second)}.offsetTop]`);
  await placementKey(3, second);
  await until(() => evaluate(query(second) + "?.hidden===true"));
  await checkEnterWithoutClick(first);
  await call("Emulation.clearDeviceMetricsOverride");
  await placementKey(2, first);
  await until(() => evaluate(query(second) + "?.hidden===false"));
  await checkPlacement(second, moved);
  await checkEnterWithoutClick(second);
  console.log("A newly shown guest receives Enter before the first click and regains focus on re-show");
  await until(() => evaluate(query(second) + ".getAnimations().length===0"));
  console.log("PE32 and PE32+ preserve signed placement and distinguish popup and overlapped defaults");
  await click(second + " canvas");
  const focusStrip = pixel(second, 0, 0);
  await checkClickActivation(second);
  for (const [type, red] of [["rawKeyDown", 28], ["keyUp", 90]]) {
    await call("Input.dispatchKeyEvent", {
      type, key: "ArrowRight", code: "ArrowRight", windowsVirtualKeyCode: 39,
    });
    await until(() => evaluate(focusStrip + "===" + red));
  }
  console.log("GetMessageW and PeekMessageA send click activation before restoring guest keyboard focus");
  await click(second + " [data-control=close]");
  await until(() => evaluate("!" + query(second)));
  await checkEnterWithoutClick(first);
  console.log("Hiding and closing a second window restore keyboard input without a click");
  // Separate processes have no shared input queue or owner HWND. The desktop
  // must restore focus when the foreground process closes its last window.
  await addFiles(neighbor);
  const readerShortcut = await attach(join(dir, "tests/Reader 64.exe"));
  const reader = frame("Read sibling file");
  for (const value of ["no-preference", "reduce"]) {
    await call("Emulation.setEmulatedMedia", {
      features: [{ name: "prefers-reduced-motion", value }],
    });
    await click(readerShortcut, "left", 2);
    await until(() => evaluate(query(reader) + "?.contains(document.activeElement) && " +
      query(reader) + ".getAnimations().length===0"));
    await click(reader + " [data-control=close]");
    await until(() => evaluate("!" + query(reader)));
    await checkEnterWithoutClick(first);
  }
  await call("Emulation.setEmulatedMedia", { features: [] });
  console.log("Closing a foreground app restores guest keyboard input across processes");
  await click(".execute-task", "right");
  await click(".execute-popup button");
  await until(() => evaluate("!" + query(".execute-window") + " && !" + query(".execute-task")));
  const exe = process.argv[2];
  if (exe) {
    await click(await attach(resolve(exe)), "left", 2);
    await box('[data-resize-edge="se"]');
    // Pikachu Volleyball centers its 432 × 304 client using GetSystemMetrics.
    const screen = await evaluate(`(() => {
      const area = document.querySelector(".execute-workarea");
      return [area.clientWidth, area.clientHeight];
    })()`);
    await checkPlacement(".execute-window", [
      Math.trunc((screen[0] - 432) / 2), Math.trunc((screen[1] - 304) / 2),
    ]);
    const menu = "nav > details",
      captionIcon = query(".execute-caption img");
    assert.equal(
      await evaluate(query(".execute-window") + ".dataset.windowStyle"),
      "cf0000",
    );
    await until(() => evaluate(captionIcon + "?.naturalWidth>0"));
    assert.deepEqual(
      await evaluate(
        `((i)=>[i.width,i.height,i.naturalWidth,i.src!==document.querySelector(".execute-shortcut img").src])(${captionIcon})`,
      ),
      [16, 16, 32, true],
    );
    await click(menu + ":nth-child(1)>summary");
    await click(menu + ":nth-child(2)>summary");
    assert.equal(
      await evaluate("document.querySelectorAll('nav > details[open]').length"),
      1,
    );
    await evaluate("document.querySelector('canvas').focus()");
    assert.equal(
      await evaluate("document.querySelectorAll('nav details[open]').length"),
      0,
    );
    await click(menu + ":nth-child(4)>summary");
    await click(menu + ":nth-child(4) button");
    await until(() =>
      evaluate("!!document.querySelector('canvas[data-dialog]')"),
    );
    const help = ".execute-window:has(canvas[data-dialog])";
    const style = await evaluate(query(help) + ".dataset.windowStyle");
    assert.equal(style, "80c800c0");
    assert.equal((await box(help + " .execute-app-icon")).width, 0);
    assert.equal(parseInt(style, 16) & 0x30000, 0);
    assert.equal((await box(help + " [data-control=minimize]")).width, 0);
    assert.equal(
      await evaluate(query(help + " [data-control=maximize]")),
      null,
    );
    const task = await box(".execute-task");
    await mouse(
      "mouseMoved",
      task.x + task.width / 2,
      task.y + task.height / 2,
    );
    await until(() => evaluate("!!" + query(".execute-thumbnail-select")));
    assert.equal(
      await evaluate(
        "document.querySelectorAll('.execute-thumbnail-select').length",
      ),
      1,
    );
    assert.equal(
      await evaluate(query(".execute-thumbnail-select") + ".ariaLabel"),
      await evaluate(query(".execute-title") + ".textContent"),
    );
    assert.equal(
      await evaluate(query(".execute-task") + ".hasAttribute('data-stacked')"),
      false,
    );
    await mouse("mouseMoved", 1, 1);
    await until(() => evaluate("!" + query(".execute-previews")));
    await click(help + " [data-control=close]");
    await until(() =>
      evaluate(
        "!document.querySelector('canvas[data-dialog]') || document.querySelector('canvas[data-dialog]').closest('section').hidden",
      ),
    );
    assert.ok(
      !(await evaluate(query(".execute-caption") + ".textContent")).includes(
        "[native code]",
      ),
    );
    const settings = "nav > details:nth-child(2)";
    const speed = settings + " details:first-child";
    await click(settings + ">summary");
    await click(speed + ">summary");
    assert.notEqual(
      await evaluate(
        `getComputedStyle(${query(speed + ">summary")},"::after").content`,
      ),
      "none",
    );
    const slow = speed + " button:nth-child(1)",
      medium = speed + " button:nth-child(2)";
    assert.equal(
      await evaluate(query(medium) + ".getAttribute('aria-checked')"),
      "true",
    );
    await click(slow);
    await until(() =>
      evaluate(query(slow) + ".getAttribute('aria-checked')==='true'"),
    );
    assert.equal(await evaluate(query(medium) + ".dataset.checked"), "false");
    await click(settings + ">summary");
    await click(speed + ">summary");
    await click(medium);
    await until(() => evaluate(query(medium) + ".dataset.checked==='true'"));
    for (const edge of ["n", "s", "w", "e", "nw", "ne", "sw", "se"]) {
      const selector = `[data-resize-edge="${edge}"]`;
      const before = await box(".execute-window");
      const dx = edge.includes("w") ? -8 : edge.includes("e") ? 8 : 0;
      const dy = edge.includes("n") ? -8 : edge.includes("s") ? 8 : 0;
      await drag(selector, dx, dy);
      await until(async () => {
        const r = await box(".execute-window");
        return (
          r.width === before.width + Math.abs(dx) &&
          r.height === before.height + Math.abs(dy)
        );
      });
      const after = await box(".execute-window");
      assert.equal(after.left, before.left + Math.min(dx, 0));
      assert.ok(Math.abs(after.top - (before.top + Math.min(dy, 0))) < 0.02);
      await drag(selector, -dx, -dy);
      await until(async () => {
        const r = await box(".execute-window");
        return r.width === before.width && r.height === before.height;
      });
    }
    await evaluate(query(".execute-add") + ".focus()");
    assert.equal(
      await evaluate(
        "getComputedStyle(" + query(".execute-caption") + ").backgroundColor",
      ),
      "rgba(0, 0, 0, 0)",
    );
    assert.equal(
      await evaluate("getComputedStyle(" + query("nav") + ").color"),
      await evaluate(
        "getComputedStyle(" + query(".execute-caption") + ").color",
      ),
    );
    assert.notEqual(
      await evaluate(
        "getComputedStyle(" +
          query(".execute-caption") +
          ").borderTopLeftRadius",
      ),
      "0px",
    );
    const start = await box(".execute-window");
    await drag(".execute-title", 39, 25);
    assert.equal(Math.round((await box(".execute-window")).x - start.x), 39);
    const width = await evaluate(query("canvas") + ".width");
    const grip = await box('[data-resize-edge="se"]');
    const x = grip.x + grip.width / 2,
      y = grip.y + grip.height / 2;
    await mouse("mousePressed", x, y);
    await mouse("mouseMoved", x + 16, y + 8);
    await until(() => evaluate(query("canvas") + ".width===" + (width + 16)));
    await mouse("mouseMoved", x + 32, y + 16);
    await mouse("mouseReleased", x + 32, y + 16);
    await until(() => evaluate(query("canvas") + ".width===" + (width + 32)));
    assert.ok(
      await evaluate(query(".execute-caption img") + ".naturalWidth>0"),
    );
    assert.equal(await evaluate(query(".execute-taskbar time")), null);
    const normal = await box(".execute-window");
    await drag('[data-resize-edge="se"]', 230 - normal.width, 0);
    await until(() =>
      evaluate(query(".execute-window") + ".offsetWidth===230"),
    );
    assert.ok(
      await evaluate(
        query(".execute-title") +
          ".scrollWidth>" +
          query(".execute-title") +
          ".clientWidth",
      ),
    );
    await drag('[data-resize-edge="se"]', normal.width - 230, 0);
    await until(() =>
      evaluate(query(".execute-window") + ".offsetWidth===" + normal.width),
    );
    const animating = query(".execute-window") + ".getAnimations().length";
    const settle = () => until(() => evaluate(animating + "===0"));
    await click('[aria-label="Maximize window"]');
    assert.ok(await evaluate(animating));
    await settle();
    assert.equal(
      await evaluate(
        "getComputedStyle(" +
          query('[data-control="close"]') +
          ").borderTopRightRadius",
      ),
      "0px",
    );
    const area = await box(".execute-workarea");
    await until(() =>
      evaluate(query("canvas") + ".width===" + (area.width - 2)),
    );
    assert.equal((await box(".execute-window")).height, area.height);
    await evaluate(query(".execute-desktop") + ".style.width='90%'");
    const narrower = await box(".execute-workarea");
    await until(() =>
      evaluate(query("canvas") + ".width===" + Math.round(narrower.width - 2)),
    );
    await evaluate(
      query(".execute-desktop") + ".style.removeProperty('width')",
    );
    await until(() =>
      evaluate(query("canvas") + ".width===" + (area.width - 2)),
    );
    await click('[aria-label="Restore window size"]');
    assert.ok(await evaluate(animating));
    await settle();
    await until(() => evaluate(query("canvas") + ".width===" + (width + 32)));
    const restored = await box(".execute-window");
    for (const key of ["left", "top", "width", "height"])
      assert.ok(Math.abs(restored[key] - normal[key]) < 0.02, key);
    const title = await box(".execute-title");
    const gripX = title.left + 5,
      gripY = title.top + title.height / 2;
    await mouse("mousePressed", gripX, gripY);
    await mouse("mouseMoved", gripX, area.top + 1);
    assert.equal(
      await evaluate(
        query(".execute-window") + ".hasAttribute('data-maximized')",
      ),
      false,
    );
    const glass = ".execute-snap-preview";
    assert.ok(
      await evaluate(
        query(glass) + "?.nextElementSibling.matches('.execute-window')",
      ),
    );
    assert.equal(
      await evaluate("getComputedStyle(" + query(glass) + ").pointerEvents"),
      "none",
    );
    await mouse("mouseMoved", gripX, area.top + 30);
    assert.equal(await evaluate(query(glass)), null);
    await mouse("mouseMoved", gripX, area.top + 1);
    await mouse("mouseReleased", gripX, area.top + 1);
    assert.equal(await evaluate(query(glass)), null);
    await settle();
    assert.equal((await box(".execute-window")).height, area.height);
    const downX = Math.round(area.left + area.width * 0.4),
      downY = area.top + 15;
    await mouse("mousePressed", downX, downY);
    await mouse("mouseMoved", downX + 10, downY + 60);
    await mouse("mouseMoved", downX + 30, downY + 90);
    await mouse("mouseReleased", downX + 30, downY + 90);
    await settle();
    const pulled = await box(".execute-window");
    assert.equal(pulled.width, normal.width);
    assert.equal(pulled.height, normal.height);
    assert.ok(
      Math.abs(
        pulled.left +
          ((downX - area.left) / area.width) * pulled.width -
          downX -
          30,
      ) < 1,
    );
    assert.ok(Math.abs(pulled.top - area.top - 90) < 1);
    await click('[aria-label="Minimize window"]');
    assert.ok(
      await evaluate(query(".execute-window") + ".getAnimations().length>0"),
    );
    const taskMotion =
      query(".execute-task .execute-app-icon") +
      ".getAnimations()[0].effect.getKeyframes()[1].transform";
    assert.equal(await evaluate(taskMotion), "translateY(4px)");
    await until(() => evaluate(query(".execute-window") + ".hidden"));
    await click(".execute-task");
    assert.equal(await evaluate(taskMotion), "translateY(-4px)");
    assert.equal(
      await evaluate(query(".execute-window") + ".getAnimations()[0]?.id"),
      "restore",
    );
    const travel = await evaluate(`(() => {
      const e = ${query(".execute-window")}, a = e.getAnimations()[0];
      a.pause();
      a.currentTime = a.effect.getTiming().duration / 2;
      const m = new DOMMatrix(getComputedStyle(e).transform);
      a.play();
      return [m.a,m.d];
    })()`);
    assert.ok(travel[0] > 0 && travel[0] < 1);
    assert.equal(travel[0], travel[1]);
    await settle();
    await until(() => evaluate("!" + query(".execute-window") + ".hidden"));
    await evaluate(`(() => {
      const w = ${query(".execute-window")};
      w.querySelector("[data-control=minimize]").click();
      const a = w.getAnimations().find(a => a.id === "minimize");
      a.pause(); a.currentTime = 90;
      window.beforeReverse = w.getBoundingClientRect().width;
      document.querySelector(".execute-task").click();
    })()`);
    const reversed = await evaluate(`(() => {
      const w = ${query(".execute-window")}, a = w.getAnimations().find(a => a.id === "restore");
      a.pause(); a.currentTime = 0;
      const delta = w.getBoundingClientRect().width - window.beforeReverse;
      a.play(); return delta;
    })()`);
    assert.ok(Math.abs(reversed) < 0.1);
    await settle();
    await call("Emulation.setEmulatedMedia", {
      features: [{ name: "prefers-reduced-motion", value: "reduce" }],
    });
    await click('[aria-label="Minimize window"]');
    assert.ok(await evaluate(query(".execute-window") + ".hidden"));
    await click(".execute-task");
    assert.equal(await evaluate(animating), 0);
    assert.equal(await evaluate(query(".execute-window") + ".hidden"), false);
    console.log(
      basename(exe),
      "caption icon, live menu checks, eight resize directions and window controls passed",
    );
  }
  await call("Page.navigate", {
    url:
      "http://127.0.0.1:" +
      server.address().port +
      "/tests/process-family.html",
  });
  const familyStatus = await until(() =>
    evaluate(
      "document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]",
    ),
  );
  assert.equal(familyStatus, "Exit code 42");
  console.log("Nested D: drive child-process resolution, Toolhelp heap snapshots and block walks passed");
  for (const bits of [32, 64]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/file-system.html?${bits}`,
    });
    for (const title of ["Created", "Updated", "Verified"]) {
      await box(".execute-shortcut");
      await click(".execute-shortcut", "left", 2);
      await until(() => evaluate("!!" + query(".execute-title")));
      assert.equal(
        await evaluate(query(".execute-title") + ".textContent"),
        title,
      );
      const saved = JSON.parse(await evaluate(query("#saved") + ".value"));
      assert.equal(
        saved.path.toLowerCase(),
        `d:\\apps\\writer ${bits}\\save.dat`,
      );
      assert.deepEqual(saved.bytes, [title === "Created" ? 1 : 9, 2, 3, 4]);
      await click("[data-control=close]");
      await until(() =>
        evaluate(
          "!" + query(".execute-window") + " && !" + query(".execute-task"),
        ),
      );
    }
  }
  console.log(
    "PE32 and PE32+ create, overwrite, and relaunch against an asynchronous host file system",
  );
  for (const mode of ["object", "late", "string", "both"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/file-system.html?64&auto=${mode}`,
    });
    const update = `#update-shortcut[data-auto="${mode}"]`;
    await box(update);
    assert.equal(await evaluate("!!" + query(".execute-shortcut")), mode === "both");
    if (mode === "late") {
      assert.equal(await evaluate(query("#saved") + ".dataset.exeReads"), undefined);
      await click("#start-auto-run");
    }
    await until(() =>
      evaluate(query(".execute-title") + "?.textContent === 'Created'"),
    );
    // Both modules must have started in this document. A separate worker
    // fetch of the server is invisible to the page's performance timeline.
    assert.deepEqual(await evaluate(`performance.getEntriesByType("resource")
      .map(e => new URL(e.name).pathname.split("/").pop())
      .filter(n => n === "process.wasm" || n === "process-server.wasm").sort()`),
      ["process-server.wasm", "process.wasm"]);
    const reads = query("#saved") + ".dataset.exeReads";
    assert.equal(await evaluate(reads), "1");
    const cwd = await evaluate(query("#saved") + ".value");
    const commandLine = await evaluate(query("#saved") + ".dataset.commandLine");
    if (mode === "string") {
      assert.equal(JSON.parse(cwd).path.toLowerCase(), "d:\\apps\\writer 64\\save.dat");
      assert.equal(commandLine.toLowerCase(), String.raw`"d:\apps\writer 64\writer.exe"`);
    } else {
      assert.equal(JSON.parse(cwd).path.toLowerCase(), "e:\\guest\\work folder\\save.dat");
      assert.equal(commandLine, String.raw`"D:\Apps\Writer 64\writer.exe" "" "two words" "a\"b" "a b\\" 한글`);
    }
    await click("[data-control=close]");
    await until(() => evaluate("!" + query(".execute-window")));
    await click(update);
    await box('.execute-shortcut[aria-label="Configured Writer"]');
    const initialReads = mode === "both" ? 1 : 2;
    await until(() => evaluate(reads + " === '" + initialReads + "'"));
    assert.equal(await evaluate("!!" + query(".execute-window")), false);
    await click(".execute-shortcut", "left", 2);
    const title = mode === "string" ? "Created" : "Updated";
    await until(() =>
      evaluate(query(".execute-title") + "?.textContent === " + JSON.stringify(title)),
    );
    assert.equal(
      JSON.parse(await evaluate(query("#saved") + ".value")).path.toLowerCase(),
      "e:\\guest\\work folder\\save.dat",
    );
    assert.equal(
      await evaluate(query("#saved") + ".dataset.commandLine"),
      String.raw`"D:\Apps\Writer 64\writer.exe" "" "two words" "a\"b" "a b\\" 한글`,
    );
    assert.equal(await evaluate(reads), String(initialReads + 1));
  }
  console.log("AutoRun, shared shortcut reads and fresh manual launches passed");
});
