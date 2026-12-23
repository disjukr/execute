// SPDX-License-Identifier: MIT

///|
/// A regular run of blocks on a single immutable page. Each entry is
/// still checked by its full PC before dispatching within one period.
pub(all) struct Series {
  blocks : Array[@cfg.Block]
  period : Int32
  stride : UInt64
  last : UInt64
}

///|
fn matches(
  s : @ir.Step,
  second : @ir.Step,
  t : @ir.Step,
  i : UInt64,
  offset : UInt64,
) -> Bool {
  if t.pc != s.pc + offset ||
    t.next != s.next + offset ||
    t.branches != s.branches ||
    t.barrier != s.barrier ||
    t.event is Some(_) ||
    s.event is Some(_) ||
    t.writes != s.writes ||
    t.stores.length() != s.stores.length() ||
    t.nodes.length() != s.nodes.length() {
    return false
  }
  for j, store in s.stores {
    let b = t.stores[j]
    if store.address != b.address ||
      store.value != b.value ||
      store.bytes != b.bytes ||
      store.offset != b.offset {
      return false
    }
  }
  for j, node in s.nodes {
    match node {
      CodeAddress(pc) =>
        if t.nodes[j] != CodeAddress(pc + offset) {
          return false
        }
      Literal(n) => {
        guard second.nodes[j] is Literal(m) &&
          t.nodes[j] == Literal(n + i * (m - n)) else {
          return false
        }
      }
      SkipIfZero(_, _) => return false
      _ => if node != t.nodes[j] { return false }
    }
  }
  true
}

///|
/// Reconstruct every PC-relative value from the instruction's actual
/// input PC. An immediate that differs between copies must have been
/// proved affine for every member, in unsigned 64-bit arithmetic.
fn generalize(s : @ir.Step, second : @ir.Step, stride : UInt64) -> @ir.Step {
  let nodes : Array[@ir.Node] = []
  let ids = FixedArray::make(s.nodes.length(), 0)
  fn add(n : @ir.Node) -> Int32 {
    let id = @ir.SLOTS + nodes.length()
    nodes.push(n)
    id
  }
  fn rename(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      id
    } else {
      ids[id - @ir.SLOTS]
    }
  }
  for i, node in s.nodes {
    ids[i] = match node {
      CodeAddress(pc) => add(Bin(Add, @ir.PC, add(Literal(pc - s.pc))))
      Literal(n) if second.nodes[i] is Literal(m) && m != n => {
        let d = add(Bin(Sub, @ir.PC, add(CodeAddress(s.pc))))
        let k = add(Bin(Shr, d, add(Literal(stride.ctz().to_uint64()))))
        let product = if m - n == 1UL {
          k
        } else {
          add(Bin(Mul, k, add(Literal(m - n))))
        }
        if n == 0UL {
          product
        } else {
          add(Bin(Add, product, add(Literal(n))))
        }
      }
      _ => add(map_inputs(node, rename))
    }
  }
  {
    ..s,
    nodes,
    writes: s.writes.map(p => (p.0, rename(p.1))),
    stores: s.stores.map(t => {
      ..t,
      address: rename(t.address),
      value: rename(t.value),
    }),
    rmw: None,
  }
}

///|
pub fn series(blocks : Array[@cfg.Block], base : UInt64) -> Series? {
  // Small groups already benefit from direct links back to the caller.
  // Compress large groups where duplicating the body dominates that gain.
  guard blocks.length() >= 32 else { return None }
  let rows = blocks.filter(b => b.pc - base < 4096UL)
  let n = rows.length()
  guard n >= 32 else { return None }
  rows.sort_by((a, b) => a.pc.compare(b.pc))
  fn try_period(period : Int32) -> Series? {
    let stride = rows[period].pc - rows[0].pc
    for i = period; i < n; i = i + 1 {
      let j = i % period
      let k = (i / period).to_uint64()
      let offset = stride * k
      let row = rows[i]
      let source = rows[j]
      if row.steps.length() != source.steps.length() {
        return None
      }
      for l, t in row.steps {
        if !matches(source.steps[l], rows[period + j].steps[l], t, k, offset) {
          return None
        }
      }
    }
    let body = []
    for j in 0..<period {
      let block = rows[j]
      let steps = []
      for i, step in block.steps {
        steps.push(generalize(step, rows[period + j].steps[i], stride))
      }
      body.push(@cfg.Block::{ ..block, steps, successors: [], })
    }
    // Foreign blocks use their original PC and do not repeat.
    for b in blocks {
      if b.pc - base >= 4096UL {
        body.push(b)
      }
    }
    Some({ blocks: body, period, stride, last: rows[n - 1].pc, })
  }
  for period in @ir.periods(rows.map(b => b.pc)) {
    if try_period(period) is Some(plan) {
      return Some(plan)
    }
  }
  None
}
