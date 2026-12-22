// SPDX-License-Identifier: MIT
// Some front ends copy a complete uniform block into a function-local
// struct one member at a time, then pass its address to a shader helper.
// Find fields which are only ever written, including through the helper's
// pointer parameters. Treat any unknown use as an escape of the whole value.
function writeOnly(s,local,users) {
  const read=new Set(),writes=new Map();
  function inspect(id,field) {
    for (const use of users.get(id)??[]) {
      const {op,args}=use;
      if (op===57 && id===local.id) {
        const callee=s.functions.get(args[0]);
        for (let i=1;i<args.length;i++) if (args[i]===id) {
          const formal=callee?.params[i-1];
          if (!formal || formal.type!==local.type || !inspect(formal.id)) return false;
        }
        continue;
      }
      if ((op===65 || op===66) && args[0]===id) {
        const member=field??s.constants.get(args[1]);
        if (!Number.isInteger(member) || !inspect(use.id,member)) return false;
      } else if (field===undefined) return false;
      else if (op===62 && args[0]===id && args.length===2) writes.set(use,field);
      else read.add(field);
    }
    return true;
  }
  if (!inspect(local.id)) return [];
  return [...writes].filter(([,field])=>!read.has(field)).map(([store])=>store);
}

function usesOf(s) {
  // Include phi inputs and terminators. An operand that is actually a
  // literal rather than an ID can only inhibit the optimization.
  const users=new Map();
  function record(i) {
    for (const arg of i.args) {
      let uses=users.get(arg);
      if (!uses) users.set(arg,uses=[]);
      if (uses.at(-1)!==i) uses.push(i);
    }
  }
  for (const f of s.functions.values()) for (const block of f.blocks.values()) {
    for (const i of block.phis) record(i);
    for (const i of block.ops) record(i);
    record(block.end);
  }
  return users;
}

export function compositeLoads(s,fn) {
  const loads=new Map(),skip=new Set();
  if (s.volatile) return {loads,skip};
  const candidates=[];
  for (const block of fn.blocks.values()) for (const i of block.ops)
    if (i.op===61 && i.args.length===1 && s.type(i.type).kind==="struct" &&
        s.type(s.defs.get(i.args[0])).storage===2) candidates.push({block,load:i});
  if (!candidates.length) return {loads,skip};

  const users=s.compositeUsers??=usesOf(s);
  const dead=new Set();
  for (const i of fn.blocks.get(fn.first).ops) {
    if (i.op!==59 || i.args[0]!==7 || s.type(s.type(i.type).element).kind!=="struct") continue;
    for (const store of writeOnly(s,i,users)) dead.add(store);
  }
  function discard(extract) {
    for (const use of users.get(extract.id)??[]) {
      if (dead.has(use)) continue;
      if (use.op!==81 || use.args[0]!==extract.id || !discard(use)) return false;
    }
    dead.add(extract);
    return true;
  }
  for (const {block,load} of candidates) {
    const uses=users.get(load.id)??[];
    if (!uses.length || uses.some(i=>i.op!==81 || i.args[0]!==load.id || !block.ops.includes(i))) continue;
    loads.set(load,uses.filter(i=>!discard(i)));
    for (const i of uses) skip.add(i);
  }
  for (const i of dead) skip.add(i);
  return {loads,skip};
}
