// SPDX-License-Identifier: MIT
// Exact local liveness on an executed Wasm path, before V8 allocation.
// A local.tee defines a local and leaves a value on the operand stack.
// Only a later local.get keeps the local itself live. Keep this probe
// separate from both the sampled binary and the timed replay.
export function traceLocals(lines, code, ordinal) {
  const slots=new Map(), sites=new Map(), events=[];
  let active=false, start=-1, fn=0, entries=0;
  const mark=i=>"i32.const "+i+"\ncall $pulmuLocalEvent\n";
  for (const [i,line] of lines.entries()) {
    if (line.startsWith("(func ")) {
      active=ordinal===undefined ? line.startsWith("(func $f ") : fn===ordinal;
      ++fn;
    }
    if (!active) continue;
    if (line.startsWith("(")) {
      for (const [,kind,name,type] of line.matchAll(/\((param|local) (\$[^ ]+) (\w+)\)/g)) {
        slots.set(name,{type,parameter:kind==="param"});
      }
      continue;
    }
    if (start<0) start=i;
    const op=/^local\.(get|set|tee) (\$[^ )]+)/.exec(line);
    if (!op) continue;
    const [,kind,name]=op, slot=slots.get(name);
    if (!slot) throw Error("Unknown trace local "+name);
    const previous=sites.get(i-1);
    const copy=kind!=="get" && previous && previous.kind!=="set" && previous.slot!==slot;
    sites.set(i,{slot,kind,copy});
    code[i]=mark(i)+code[i];
  }
  if (sites.size) {
    code[0]+='\n(import "pulmuLocals" "record" (func $pulmuLocalEvent (param i32)))';
    code[start]=mark(-1)+code[start];
  }
  const joins=new Map(), paths=new Map();
  const imports={record(i) {
    if (i<0) ++entries;
    else events.push(i);
  }};
  function finish(retired) {
    const key=String(retired);
    if (!paths.has(key)) paths.set(key,{retired:key,windows:0,skipped:0,ops:0,
      peak:0,peakWithParams:0,peakByType:{},copies:0});
    const path=paths.get(key);
    ++path.windows;
    // A recursive call or several activations can reuse every local
    // number. Never mix definitions across activations or snapshots.
    if (sites.size && entries!==1) {
      ++path.skipped;
    } else {
      path.ops+=events.length;
      const live=new Set(), sizes={};
      let params=0;
      for (let i=events.length-1;i>=0;--i) {
        const {slot,kind}=sites.get(events[i]);
        if (kind!=="get") {
          if (!live.delete(slot)) continue;
          if (slot.parameter) --params;
          else --sizes[slot.type];
        } else if (!live.has(slot)) {
          live.add(slot);
          if (slot.parameter) ++params;
          else {
            const size=sizes[slot.type]=(sizes[slot.type]??0)+1;
            path.peakByType[slot.type]=Math.max(size,path.peakByType[slot.type]??0);
          }
          path.peak=Math.max(path.peak,live.size-params);
          path.peakWithParams=Math.max(path.peakWithParams,live.size);
        }
      }
      const writer=new Map();
      for (const i of events) {
        const {slot,kind,copy}=sites.get(i);
        if (kind!=="get") {
          if (copy) ++path.copies;
          writer.set(slot,i);
        } else {
          // A get reached by distinct writers is an observed join,
          // not necessarily a source-language phi or a machine move.
          const from=writer.get(slot)??-1;
          if (!joins.has(i)) joins.set(i,{sources:new Set(),reads:0,viaCopy:0});
          const j=joins.get(i);
          j.sources.add(from);
          ++j.reads;
          if (sites.get(from)?.copy) ++j.viaCopy;
        }
      }
    }
    events.length=entries=0;
  }
  function sample() {
    if (entries || events.length) throw Error("Unfinished local trace");
    const rows=[...paths.values()], result={paths:rows,joinSites:0,joinReads:0,viaCopy:0};
    for (const j of joins.values()) if (j.sources.size>1) {
      ++result.joinSites;
      result.joinReads+=j.reads;
      result.viaCopy+=j.viaCopy;
    }
    paths.clear();
    joins.clear();
    return result;
  }
  return {imports,finish,sample};
}
