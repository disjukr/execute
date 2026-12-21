import assert from "node:assert/strict";
import test from "node:test";
import { fileDialogSession } from "../../browser/process-group.js";

function fixture(provider,live=true) {
  const controller = new AbortController();
  let closed = 0;
  const first = Promise.withResolvers();
  const resume = fileDialogSession(provider,{mode:"open"},controller.signal,live,first.resolve,()=>closed++);
  return {first:first.promise,reply:value=>new Promise(resolve=>resume(value,resolve)),
    close:()=>controller.abort(),closed:()=>closed};
}

test("A rejected candidate keeps the same provider alive and preserves event order", async () => {
  let starts = 0;
  const selection = {kind:"selected",path:"C:\\File.txt"};
  const session = fixture(async (request,signal,notify) => {
    starts++;
    const first = notify({type:"typeChange",filterIndex:1});
    const next = notify({type:"folderChanging",path:"C:\\"});
    assert.equal(await first,"default");
    assert.equal(await next,"refuse");
    assert.equal(await notify({type:"fileOk",selection}),"refuse");
    assert.equal(await notify({type:"fileOk",selection}),"accept");
    return selection;
  });
  assert.equal((await session.first).event.type,"typeChange");
  assert.equal((await session.reply("default")).event.type,"folderChanging");
  assert.equal((await session.reply("refuse")).event.type,"fileOk");
  assert.equal((await session.reply("refuse")).event.type,"fileOk");
  assert.deepEqual(await session.reply("accept"),selection);
  assert.equal(starts,1);
  assert.equal(session.closed(),1);
});

test("Owner teardown releases active and queued callbacks, including while waiting for the first result", async () => {
  const replies = Promise.withResolvers();
  const session = fixture(async (request,signal,notify) => {
    const event = {type:"selectionChange",paths:[]};
    replies.resolve(await Promise.all([notify(event), notify(event)]));
    return {kind:"cancel"};
  });
  assert.equal((await session.first).kind,"event");
  session.close();
  assert.deepEqual(await replies.promise,["close","close"]);
  assert.deepEqual(await session.reply("accept"),{kind:"cancel"});
  assert.equal(session.closed(),1);
  const waiting = fixture(() => new Promise(()=>{}));
  waiting.close();
  assert.deepEqual(await waiting.first,{kind:"cancel"});
});

test("Ordinary callers keep their one-shot provider contract", async () => {
  const session = fixture(async (...args) => ({kind:"selected",path:String(args.length)}),false);
  assert.deepEqual(await session.first,{kind:"selected",path:"2"});
  assert.equal(session.closed(),1);
});
