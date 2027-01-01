// SPDX-License-Identifier: MIT
// Group dirty pages by their origin-local cache. A periodic write may
// already own the last batch when the broker starts draining the group.
export function createPulmuProfileWriter(encode) {
  const dirty=new Set(), active=new Set();
  let timer;
  function mark(page) {
    dirty.add(page);
    timer ??= setTimeout(submit,250);
  }
  function submit() {
    clearTimeout(timer);
    timer=undefined;
    const groups=new Map();
    for (const page of dirty) {
      const [cache,key,record]=encode(page);
      if (!groups.has(cache)) groups.set(cache,[]);
      groups.get(cache).push([key,record]);
    }
    dirty.clear();
    for (const [cache,rows] of groups) {
      // A write failure, including a synchronous exception, only loses hints.
      const writing=(async()=>cache.learn(rows))();
      active.add(writing);
      const settled=()=>active.delete(writing);
      writing.then(settled,settled);
    }
  }
  function flush() {
    if (dirty.size) submit();
    if (active.size) return Promise.allSettled(active);
  }
  return {mark,flush};
}
