// SPDX-License-Identifier: MIT

///|
/// Wasm masks i64 shift counts modulo 64. Each low bit of the
/// count chooses either identity or a shift by one power of two.
/// The operation is a bit projection, including the replicated sign
/// bit. Joining both projections retains precisely the known bits
/// for independent source and count masks. Correlation can only
/// narrow the actual set. Never rely on an observed shift count.
fn Bits::variable_shift(data : Bits, op : @ir.Binary, count : Bits) -> Bits {
  let mut v = data
  for i in 0..<6 {
    let shift = 1UL << i
    if (count.may & shift) != 0UL {
      let must = @ir.eval(op, v.must, shift)
      let may = @ir.eval(op, v.may, shift)
      v = if (count.must & shift) == 0UL {
        { must: v.must & must, may: v.may | may, }
      } else {
        { must, may, }
      }
    }
  }
  v
}

///|
fn Values::range_bits(v : Values, node : @ir.Node) -> Bits {
  match node {
    Bin(Shl | Shr | Sar as op, a, b) => {
      let count = v.bits(b)
      if ((count.may ^ count.must) & 63UL) == 0UL {
        v.infer(node)
      } else {
        v.bits(a).variable_shift(op, count)
      }
    }
    Bin(Mul, a, b) => {
      // Preserve alignment even for wrapping products. Use the
      // magnitude bound only when multiplication cannot overflow.
      let x = v.bits(a).may
      let y = v.bits(b).may
      let bits = v.infer(node)
      if x <= 0xffffffffUL && y <= 0xffffffffUL {
        let high = x * y
        let mask = if high == 0UL {
          0UL
        } else {
          0xffffffffffffffffUL >> high.clz()
        }
        { must: bits.must, may: bits.may & mask, }
      } else {
        bits
      }
    }
    _ => v.infer(node)
  }
}

///|
/// The target must be the literal arm of the actual PC assignment.
/// Prove a bound only on a GPR version still available on that arm.
/// A masked operand constrains just those bits, never the high half.
priv struct WordBound {
  target : UInt64
  slot : Int32
  allowed : UInt64
}

///|
fn RegionStep::word_bound(item : RegionStep) -> WordBound? {
  let step = item.step
  guard step.branches &&
    !item.raw_inputs &&
    step.event is None &&
    !step.nodes.any(v => v is (CommitIf(_, _) | SkipIfZero(_, _))) else {
    return None
  }
  fn node(id : Int32) -> @ir.Node? {
    if id >= @ir.SLOTS {
      Some(step.nodes[id - @ir.SLOTS])
    } else {
      None
    }
  }
  let mut pc = -1
  for (slot, value) in step.writes {
    if slot == @ir.PC {
      pc = value
    }
  }
  guard node(pc) is Some(Select(predicate, yes, no)) &&
    node(yes) is Some(CodeAddress(a)) &&
    node(no) is Some(CodeAddress(b)) &&
    (a - b).to_int() != 0 else {
    return None
  }
  let (condition, on_true, on_false) = if node(predicate)
    is Some(Bin(Xor, x, y)) &&
    node(y) is Some(Literal(1UL)) {
    (x, b, a)
  } else {
    (predicate, a, b)
  }
  guard node(condition) is Some(Bin(Lt, left, right)) else { return None }
  let (id, target, limit) = if node(right) is Some(Literal(n)) && n > 0UL {
    (left, on_true, n - 1UL)
  } else if node(left) is Some(Literal(n)) {
    (right, on_false, n)
  } else {
    return None
  }
  let high = if limit == 0UL {
    0UL
  } else {
    0xffffffffffffffffUL >> limit.clz()
  }
  let (source, mask) = if node(id) is Some(Bin(And, v, m)) &&
    node(m) is Some(Literal(bits)) {
    (v, bits)
  } else {
    (id, 0xffffffffffffffffUL)
  }
  for (slot, value) in step.writes {
    if slot < @ir.PC && value == id {
      return Some({ slot, target, allowed: high, })
    }
  }
  if source < @ir.PC && item.before.slots[source] == item.after.slots[source] {
    Some({ slot: source, target, allowed: high | mask.lnot(), })
  } else {
    None
  }
}

///|
/// The inline body's CALL and checked RET are edges in this graph.
/// Carry facts on SSA definitions. Branch-specific masks are used
/// only at the immediate successor, never on another use of the
/// same definition. An independent entry, including a loop header,
/// contributes no assumptions. A back edge not yet visited widens
/// to top, avoiding fixed-point iteration for changing counters.
fn RegionGraph::word_inputs(
  g : RegionGraph,
  blocks : Array[@cfg.Block],
  visit : (Int32, Int32, Values) -> Unit,
) -> Unit {
  guard g.count <= 8192 && g.code.length() <= 48 else { return }
  let facts = FixedArray::make(g.count, any_bits)
  let bounds : FixedArray[WordBound?] = FixedArray::make(g.code.length(), None)
  for index in g.order {
    guard index < g.code.length() else { continue }
    let row = g.code[index]
    let arm = match g.pred[index] {
      [src] if src < g.code.length() && !blocks[index].root => bounds[src]
      _ => None
    }
    let first = row[0].before.slots
    for slot in 0..<@ir.PC {
      let id = first[slot]
      if g.phis.get(id) is Some(phi) &&
        phi.block == index &&
        !phi.args.is_empty() {
        let mut must = 0xffffffffffffffffUL
        let mut may = 0UL
        for a in phi.args {
          must = must & facts[a].must
          may = may | facts[a].may
        }
        facts[id] = { must, may, }
      }
    }
    for i, item in row {
      let step = item.step
      guard step.event is None &&
        step.x87 is None &&
        !step.barrier &&
        step.nodes.length() <= 256 &&
        !step.nodes.any(node => node is (SkipIfZero(_, _) | CommitIf(_, _))) else {
        continue
      }
      let inputs = FixedArray::make(@ir.SLOTS, any_bits)
      for slot in 0..<@ir.PC {
        inputs[slot] = facts[item.before.slots[slot]]
      }
      if arm is Some(bound) &&
        bound.target == blocks[index].pc &&
        item.before.slots[bound.slot] == first[bound.slot] {
        let old = inputs[bound.slot]
        if (old.must & bound.allowed.lnot()) == 0UL {
          inputs[bound.slot] = { ..old, may: old.may & bound.allowed, }
        }
      }
      let v : Values = { nodes: step.nodes, inputs, seen: Map([]), facts: [], }
      for n in step.nodes {
        v.facts.push(v.range_bits(n))
      }
      for (slot, value) in step.writes {
        if slot < @ir.PC {
          facts[item.after.slots[slot]] = v.bits(value)
        }
      }
      visit(index, i, v)
    }
    bounds[index] = row[row.length() - 1].word_bound()
  }
}

///|
/// Prefer the original operand for a proven redundant mask. Only a
/// literal disappears; no checked load or other effect may disappear
/// with it. Numeric constants are materialized on effect-free steps.
pub(all) enum NarrowOperand {
  Known(UInt64)
  Forward(Int32)
}

///|
fn Values::projection(
  v : Values,
  node : @ir.Node,
  fact : Bits,
  pure : Bool,
) -> NarrowOperand? {
  let low = 0xffffffffUL
  if pure && ((fact.must ^ fact.may) & low) == 0UL {
    return Some(Known(fact.must & low))
  }
  // x86 preserves the input when the masked count is zero. An
  // i32 shift already does that for the value. The count and data
  // occur in the kept arm as well, so this never erases an access.
  // The parallel flag assignments and high-half merge still stand.
  if node is Select(count, shifted, input) &&
    v.bits(count).may <= 31UL &&
    shifted >= @ir.SLOTS {
    let result = if v.nodes[shifted - @ir.SLOTS] is Bin(And, x, k) &&
      k >= @ir.SLOTS &&
      v.nodes[k - @ir.SLOTS] is Literal(mask) &&
      mask.to_int() == -1 {
      x
    } else {
      shifted
    }
    if result >= @ir.SLOTS &&
      v.nodes[result - @ir.SLOTS] is Bin(Shl | Shr | Sar, value, amount) &&
      value == input &&
      amount == count {
      return Some(Forward(shifted))
    }
  }
  guard node is Bin(op, x, y) else { return None }
  fn literal(id : Int32) -> Bool {
    id >= @ir.SLOTS && v.nodes[id - @ir.SLOTS] is Literal(_)
  }
  let (a, b) = if literal(y) {
    (x, y)
  } else if literal(x) && op is (And | Or | Xor | Add | Mul) {
    (y, x)
  } else {
    return None
  }
  let bits = v.bits(a)
  let k = v.bits(b).may
  // The ordinary word emitter already skips these right-literal
  // identities. Do not count them as extra results of this pass.
  if b == y &&
    (
      (k == 0UL && op is (Add | Sub | Xor | Or | Shr | Sar | Shl)) ||
      (op == And && k.to_int() == -1)
    ) {
    return None
  }
  let same = match op {
    And => (bits.may & k.lnot() & low) == 0UL
    Or => (bits.must.lnot() & k & low) == 0UL
    Xor | Add | Sub => (k & low) == 0UL
    Mul => (k & low) == 1UL
    Shl | Shr | Sar => (k & 63UL) == 0UL
    _ => false
  }
  if same {
    Some(Forward(a))
  } else {
    None
  }
}
