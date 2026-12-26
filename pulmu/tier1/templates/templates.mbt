// SPDX-License-Identifier: MIT

///|
/// The fourth argument to a paged entry is one i64. Components that
/// need more inputs still compile with their own constant operands.
const MAX_PARAMETERS = 2

///|
pub(all) struct Binding {
  origin : UInt64
  values : UInt64
}

///|
pub(all) struct Template {
  blocks : Array[@cfg.Block]
  bindings : Array[Binding]
  parameters : Int32
}

///|
/// Compare every effect including internal entries and side exits. Only
/// the origin of a CodeAddress can differ after both sides are lowered.
pub fn Template::matches(self : Template, body : Array[@cfg.Block]) -> Bool {
  if self.blocks.length() != body.length() {
    return false
  }
  let delta = body[0].pc - self.blocks[0].pc
  for i, a in self.blocks {
    let b = body[i]
    guard a.pc + delta == b.pc && a.steps.length() == b.steps.length() else {
      return false
    }
    for j, s in a.steps {
      let t = b.steps[j]
      guard @optimize.same_effect(s, t, delta) else { return false }
      for k, node in s.nodes {
        match node {
          CodeAddress(pc) =>
            if t.nodes[k] != CodeAddress(pc + delta) {
              return false
            }
          SkipIfZero(_, _) | CommitIf(_, _) => return false
          _ => if t.nodes[k] != node { return false }
        }
      }
    }
  }
  true
}

///|
priv struct Copies {
  first : Int32
  count : Int32
  members : Array[Int32]
  mut bindings : Array[(Int32, Int32, Int32)]
}

///|
fn template_inputs(
  blocks : Array[@cfg.Block],
  copy : Copies,
  at : Int32,
) -> Array[(Int32, Int32, Int32)]? {
  let delta = blocks[at].pc - blocks[copy.first].pc
  let args = copy.bindings.copy()
  for i in 0..<copy.count {
    let a = blocks[copy.first + i]
    let b = blocks[at + i]
    guard a.pc + delta == b.pc && a.steps.length() == b.steps.length() else {
      return None
    }
    for j, s in a.steps {
      let t = b.steps[j]
      guard @optimize.same_effect(s, t, delta) else { return None }
      for k, node in s.nodes {
        match node {
          CodeAddress(pc) =>
            if t.nodes[k] != CodeAddress(pc + delta) {
              return None
            }
          Literal(n) => {
            guard t.nodes[k] is Literal(m) else { return None }
            if n != m && (m > 0xffffffffUL || n > 0xffffffffUL) {
              return None
            }
            if n != m && !args.contains((i, j, k)) {
              if args.length() == MAX_PARAMETERS {
                return None
              }
              args.push((i, j, k))
            }
          }
          SkipIfZero(_, _) | CommitIf(_, _) | Parameter(_) => return None
          _ => if node != t.nodes[k] { return None }
        }
      }
    }
  }
  Some(args)
}

///|
/// Split the sorted page at boundaries crossed by no static edge.
/// Moving a component by one delta then preserves all its local jumps.
/// Observed indirect destinations belong to the calling context and
/// must never be copied to a different instance.
pub fn templates(
  input : Array[@cfg.Block],
  image : @ir.Image,
  force~ : Bool = false,
) -> Array[Template]? {
  let n = input.length()
  guard force || n >= 32 else { return None }
  let blocks = input.copy()
  blocks.sort_by((a, b) => a.pc.compare(b.pc))
  let index = Map([])
  let ends = FixedArray::makei(n, i => i)
  let targets = []
  for i, b in blocks {
    index[b.pc] = i
    targets.push(@cfg.targets(b.steps[b.steps.length() - 1]))
  }
  for i, edges in targets {
    for pc in edges {
      if index.get(pc) is Some(j) {
        let low = i.min(j)
        ends[low] = ends[low].max(i.max(j))
      }
    }
  }
  let copies : Array[Copies] = []
  let bins : Map[Int32, Array[Copies]] = Map([])
  let mut first = 0
  let mut saved = 0
  while first < n {
    let mut last = ends[first]
    let mut key = 0
    for i = first; i <= last; i = i + 1 {
      last = last.max(ends[i])
      for step in blocks[i].steps {
        key = key * 31 + step.nodes.length()
      }
    }
    let count = last - first + 1
    let found = match bins.get(key) {
      Some(a) => a
      None => {
        let a = []
        bins[key] = a
        a
      }
    }
    let mut reused = false
    for c in found {
      if c.count == count && template_inputs(blocks, c, first) is Some(args) {
        c.bindings = args
        c.members.push(first)
        reused = true
        saved += count
        break
      }
    }
    if !reused {
      let c : Copies = { first, count, members: [first], bindings: [], }
      copies.push(c)
      found.push(c)
    }
    first = last + 1
  }
  guard force || saved * 3 >= n else { return None }
  let result = []
  for copy in copies {
    let bindings = []
    let body = []
    // A single copy on this page can still match a subsequent page.
    // Select candidate literals from the encoding. The exact value of
    // the corresponding IR node is always passed to the generated code.
    if copy.members.length() == 1 {
      for i in 0..<copy.count {
        for j, s in blocks[copy.first + i].steps {
          if copy.bindings.length() == MAX_PARAMETERS {
            break
          }
          let ins = @x86.decode(
            image.code,
            (s.pc - image.base).to_int(),
            long_mode=true,
          ) catch {
            _ => continue
          }
          let imm = match ins.op {
            Move(_, Imm(u)) | Binary(_, _, Imm(u)) | Push(Imm(u)) => u
            Lea(_, a) => a.displacement.to_int64().reinterpret_as_uint64()
            _ => continue
          }
          if imm == 0UL || imm > 0xffffffffUL {
            continue
          }
          for k, node in s.nodes {
            if node == Literal(imm) {
              copy.bindings.push((i, j, k))
              break
            }
          }
        }
      }
    }
    for start in copy.members {
      let mut values = 0UL
      for slot, p in copy.bindings {
        guard blocks[start + p.0].steps[p.1].nodes[p.2] is Literal(x) else {
          abort("expected immediate")
        }
        values = values | (x << (slot * 32))
      }
      bindings.push(Binding::{ origin: blocks[start].pc, values, })
    }
    for i in 0..<copy.count {
      let b = blocks[copy.first + i]
      let steps = b.steps.copy()
      for slot, p in copy.bindings {
        if p.0 == i {
          let s = steps[p.1]
          let nodes = s.nodes.copy()
          nodes[p.2] = Parameter(slot)
          steps[p.1] = { ..s, nodes, rmw: None, }
        }
      }
      body.push(@cfg.Block::{ ..b, steps, successors: targets[copy.first + i], })
    }
    result.push(Template::{
      blocks: body,
      bindings,
      parameters: copy.bindings.length(),
    })
  }
  Some(result)
}
