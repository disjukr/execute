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
pub fn same_effect(s : @ir.Step, t : @ir.Step, offset : UInt64) -> Bool {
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
  true
}

///|
fn matches(
  s : @ir.Step,
  second : @ir.Step,
  t : @ir.Step,
  i : UInt64,
  offset : UInt64,
) -> Bool {
  guard same_effect(s, t, offset) else { return false }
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
      SkipIfZero(_, _) | CommitIf(_, _) => return false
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
pub fn series(
  entries : Array[UInt64],
  image : @ir.Image,
  discover : (Array[UInt64]) -> Array[@cfg.Block],
) -> Series? {
  let n = entries.length()
  guard image.long_mode && n >= 32 else { return None }
  let base = image.base
  let pcs = entries.copy()
  pcs.sort()
  guard pcs[0] >= base && pcs[n - 1] - base < 4096UL else { return None }
  for i = 1; i < n; i = i + 1 {
    if pcs[i] == pcs[i - 1] {
      return None
    }
  }
  fn same_encoding(at : Int32, offset : Int32, len : Int32) -> Bool {
    if at + offset + len > image.code.length() {
      return false
    }
    for i = at; i < at + len; i = i + 1 {
      if image.code[i] != image.code[i + offset] {
        return false
      }
    }
    true
  }
  fn try_period(period : Int32) -> Series? {
    let stride = pcs[period] - pcs[0]
    // Build only the first two copies of the graph. For the remaining
    // entries a single scratch step suffices to check each translation.
    let blocks = discover(pcs[:2 * period].to_owned())
    let rows = blocks.filter(b => b.pc - base < 4096UL)
    guard rows.length() == 2 * period else { return None }
    for i, b in rows {
      if b.pc != pcs[i] {
        return None
      }
    }
    let scratch = Some(@ir.StepBuffer::new())
    let body = []
    for j in 0..<period {
      let block = rows[j]
      let second = rows[period + j]
      guard block.steps.length() == second.steps.length() else { return None }
      let steps = []
      for l, s in block.steps {
        let b = second.steps[l]
        if !matches(s, b, b, 1UL, stride) {
          return None
        }
        // In long mode equal instruction bytes have equal IR modulo
        // CodeAddress relocation. Only reuse that fact when the first
        // two copies also agree, so no varying literal gets skipped.
        let at = (s.pc - base).to_int()
        let len = (s.next - s.pc).to_int()
        let same = same_encoding(at, stride.to_int(), len)
        for k = 2; k < n / period; k = k + 1 {
          let offset = k.to_uint64() * stride
          let pc = s.pc + offset
          guard pc - base < 4096UL else { return None }
          if same && same_encoding(at, offset.to_int(), len) {
            continue
          }
          let t = image.step(pc, retain=false, scratch~) catch {
            _ => return None
          }
          if !matches(s, b, t, k.to_uint64(), offset) {
            return None
          }
        }
        steps.push(generalize(s, b, stride))
      }
      body.push(@cfg.Block::{ ..block, steps, successors: [], })
    }
    for b in blocks {
      if b.pc - base >= 4096UL {
        body.push(b)
      }
    }
    Some({ blocks: body, period, stride, last: pcs[n - 1], })
  }
  for period in @ir.periods(pcs) {
    if try_period(period) is Some(plan) {
      return Some(plan)
    }
  }
  None
}
