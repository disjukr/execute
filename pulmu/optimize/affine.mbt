// SPDX-License-Identifier: MIT

///|
/// A row of a register transformation modulo 2^64. Restricting the
/// output to 32 bits commutes with addition and constant multiplication.
priv struct Row {
  terms : FixedArray[UInt64]
  bias : UInt64
}

///|
fn Row::literal(bias : UInt64) -> Row {
  { terms: FixedArray::make(@ir.PC, 0UL), bias, }
}

///|
fn Row::register(r : Int32) -> Row {
  let row = Row::literal(0UL)
  row.terms[r] = 1UL
  row
}

///|
fn Row::plus(self : Row, other : Row, scale : UInt64) -> Row {
  {
    terms: FixedArray::makei(@ir.PC, i => self.terms[i] + scale * other.terms[i]),
    bias: self.bias + scale * other.bias,
  }
}

///|
fn Row::compose(self : Row, inner : FixedArray[Row]) -> Row {
  let terms = FixedArray::make(@ir.PC, 0UL)
  let mut bias = self.bias
  for i, scale in self.terms {
    if scale != 0UL {
      bias += scale * inner[i].bias
      for j, n in inner[i].terms {
        terms[j] += scale * n
      }
    }
  }
  { terms, bias, }
}

///|
fn Row::same(self : Row, other : Row, mask : UInt64) -> Bool {
  for i, n in self.terms {
    if ((n ^ other.terms[i]) & mask) != 0UL {
      return false
    }
  }
  true
}

///|
priv struct Linear {
  row : Row
  // A truncation inside an expression is safe only if its final value
  // also discards all carries out of bit 31.
  narrow : Bool
  masked : Bool
}

///|
fn linear_node(
  n : @ir.Node,
  forms : Array[Linear?],
  nodes : Array[@ir.Node],
) -> Linear? {
  fn constant(id : Int32) -> UInt64? {
    if id >= @ir.SLOTS && nodes[id - @ir.SLOTS] is Literal(v) {
      Some(v)
    } else {
      None
    }
  }
  match n {
    Literal(k) => Some({ row: Row::literal(k), narrow: false, masked: false, })
    Bin(And, a, b) if constant(b) == Some(0xffffffffUL) &&
      forms[a] is Some(value) =>
      Some({ row: value.row, narrow: true, masked: true, })
    Bin(op, a, b) if forms[a] is Some(x) && forms[b] is Some(y) => {
      let row = match op {
        Add => x.row.plus(y.row, 1UL)
        Sub => x.row.plus(y.row, 0UL - 1UL)
        Mul if constant(b) is Some(k) => Row::literal(0UL).plus(x.row, k)
        Shl if constant(b) is Some(k) =>
          Row::literal(0UL).plus(x.row, 1UL << (k.to_int() & 63))
        _ => return None
      }
      Some({ row, narrow: x.narrow || y.narrow, masked: false, })
    }
    _ => None
  }
}

///|
/// Repeated additions use the same low bits after a 32-bit update.
/// A full-width consumer needs a separate proof against wrap and
/// against a nonzero high half on entry.
pub(all) struct AffineCheck {
  reg : Int32
  minimum : UInt64
  span : UInt64
}

///|
/// A tested operand is either a constant or a register after one
/// iteration. The displacement to the last tested value is signed
/// modulo the comparison width.
pub(all) struct AffineOperand {
  reg : Int32
  initial : UInt64
  distance : UInt64
  down : Bool
}

///|
pub(all) struct AffineLoop {
  step : @ir.Step
  count : Int32
  factor : Int32
  cc : Int32
  bits : Int32
  left : AffineOperand
  right : AffineOperand
  checks : Array[AffineCheck]
  folded : Bool
}

///|
/// The branch consumes the flags of this exact instruction. Checking
/// only for a CMP somewhere in the loop would miss a later flag write.
fn loop_test(
  image : @ir.Image,
  b : @cfg.Block,
) -> (Int32, Int32, Int32, Int32, UInt64)? {
  let n = b.steps.length()
  guard n >= 2 && n <= 24 && @cfg.two_targets(b) else { return None }
  let branch = b.steps[n - 1]
  guard instruction(image, branch) is Some({ op: JumpIf(cc, disp), .. }) &&
    cc is (2 | 3 | 5 | 6 | 7 | 12 | 13 | 14 | 15) &&
    branch.next + disp.to_int64().reinterpret_as_uint64() == b.pc &&
    instruction(image, b.steps[n - 2]) is Some({ op, bits, .. }) &&
    bits is (32 | 64) else {
    return None
  }
  match op {
    Binary(Cmp, Reg(a), Reg(c)) => Some((cc, bits, a, c, 0UL))
    Binary(Cmp, Reg(a), Imm(v)) => Some((cc, bits, a, -1, v))
    Binary(Test, Reg(a), Reg(c)) if cc == 5 && a == c =>
      Some((cc, bits, a, -1, 0UL))
    Binary(Add | Sub, Reg(a), _) | Unary(Inc | Dec, Reg(a)) if cc == 5 =>
      Some((cc, bits, a, -1, 0UL))
    _ => None
  }
}

///|
/// A comparison input must change by a constant on each trip. Compute
/// the distance in the guest width before emitting the no-wrap guard.
fn operand_progress(
  rows : FixedArray[Row],
  reg : Int32,
  imm : UInt64,
  mask : UInt64,
  factor : Int32,
) -> AffineOperand? {
  if reg < 0 {
    return Some({ reg, initial: imm & mask, distance: 0UL, down: false, })
  }
  guard rows[reg].same(Row::register(reg), mask) else { return None }
  let initial = rows[reg].bias & mask
  let down = initial > mask >> 1
  let step = if down { (0UL - initial) & mask } else { initial }
  let visits = (factor - 1).to_uint64()
  guard step <= mask / visits else { return None }
  Some({ reg, initial, distance: visits * step, down, })
}

///|
fn Row::emit(self : Row, values : Values, mask : UInt64) -> Int32 {
  let mut result = values.add(Literal(self.bias & mask))
  for slot, coefficient in self.terms {
    let k = coefficient & mask
    if k == mask {
      result = values.binary(Sub, result, slot)
    } else if k != 0UL {
      let term = values.binary(Mul, slot, values.add(Literal(k)))
      result = values.binary(Add, result, term)
    }
  }
  if mask == 0xffffffffUL {
    values.binary(And, result, values.add(Literal(mask)))
  } else {
    result
  }
}

///|
/// Compose parallel register updates, retaining only the registers
/// that the next full iteration reads before overwriting.
fn power_step(
  body : @ir.Step,
  rows : FixedArray[Row],
  narrow : FixedArray[Bool],
  live : FixedArray[Bool],
  factor : Int32,
) -> @ir.Step {
  let mut power = rows
  for lap = 1; lap < factor; lap = lap + 1 {
    let current = power
    power = FixedArray::makei(@ir.PC, i => {
      if live[i] {
        rows[i].compose(current)
      } else {
        rows[i]
      }
    })
  }
  let values : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let writes = []
  for (slot, _) in body.writes {
    if slot < @ir.PC && live[slot] {
      let mask = if narrow[slot] { 0xffffffffUL } else { 0xffffffffffffffffUL }
      writes.push((slot, power[slot].emit(values, mask)))
    }
  }
  compact(
    { ..body, nodes: values.nodes, writes, branches: false, },
    None,
    [],
    None,
  )
}

///|
/// Only the header may fault. Its check must use the incoming registers
/// on every lap. FS/GS and flags are rejected by the regular input test.
fn stable_read_header(s : @ir.Step, written : FixedArray[Bool]) -> Bool {
  let stable = FixedArray::make(s.nodes.length(), false)
  for i, n in s.nodes {
    let mut fixed = true
    n.each_input(id => {
      let changed = if id < @ir.SLOTS {
        written[id]
      } else {
        !stable[id - @ir.SLOTS]
      }
      if changed {
        fixed = false
      }
    })
    if n is Check(_, _, _, false) {
      return fixed
    }
    stable[i] = fixed
  }
  false
}

///|
/// Value numbering has already made equal address expressions refer
/// to the same ID. Remove only repeated checks. Each ordered load must
/// still observe current memory and its own synchronization generation.
fn share_header_read(step : @ir.Step) -> @ir.Step? {
  let mut first = -1
  let redundant = Map([])
  for i, n in step.nodes {
    match n {
      Check(_, _, _, false) => {
        if first < 0 {
          first = i
        } else if step.nodes[first] == n {
          redundant[@ir.SLOTS + i] = true
        } else {
          return None
        }
      }
      Load(_, offset, width) => {
        if first < 0 {
          return None
        }
        step.nodes[i] = Load(@ir.SLOTS + first, offset, width)
      }
      _ => ()
    }
  }
  if first < 0 {
    return None
  }
  Some(compact(step, None, [], Some(redundant)))
}

///|
/// Fold pure affine updates or fuse a few nonlinear trips behind the
/// same exit proof. The final ordinary trip owns PC and all flags.
pub fn affine_loop(image : @ir.Image, b : @cfg.Block) -> AffineLoop? {
  guard image.long_mode && loop_test(image, b) is Some((cc, bits, a, d, imm)) else {
    return None
  }
  let count = b.steps.length()
  let written = FixedArray::make(@ir.SLOTS, false)
  let live = FixedArray::make(@ir.SLOTS, false)
  let mut reads = false
  for i, s in b.steps {
    guard !s.barrier &&
      s.stores.is_empty() &&
      s.event is None &&
      s.branches == (i + 1 == count) &&
      (i + 1 == count || s.next == b.steps[i + 1].pc) &&
      s.nodes.all(n => {
        if n is (Check(_, 1 | 2 | 4 | 8, _, false) | Load(_, _, _)) {
          reads = true
          true
        } else {
          pure_integer(n) || n is (Count(_, _) | ByteSwap(_))
        }
      }) else {
      return None
    }
    s.each_input(id => if id < @ir.SLOTS && !written[id] { live[id] = true })
    for (slot, _) in s.writes {
      if slot > @ir.OF {
        return None
      }
      written[slot] = true
    }
  }
  if reads && !stable_read_header(b.steps[0], written) {
    return None
  }
  let (fragment, _) = fuse(
    b.steps,
    0,
    count,
    FixedArray::make(@ir.SLOTS, any_bits),
    None,
  )
  let body = fragment.step
  // Variable shifts and rotates can read an old flag on a zero count.
  // Only reject an actual dependency that survives folding. The scalar
  // trip following a prefix must never need a flag we have omitted.
  let mut dependent = false
  body.each_input(id => if id >= @ir.PC && id < @ir.SLOTS { dependent = true })
  if dependent {
    return None
  }
  let rows = FixedArray::makei(@ir.PC, i => Row::register(i))
  let narrow = FixedArray::make(@ir.PC, false)
  let forms : Array[Linear?] = Array::makei(@ir.SLOTS, i => {
    if i < @ir.PC {
      Some({ row: rows[i], narrow: false, masked: false, })
    } else {
      None
    }
  })
  for n in body.nodes {
    forms.push(linear_node(n, forms, body.nodes))
  }
  let mut folded = !reads
  for (slot, id) in body.writes {
    if slot >= @ir.PC {
      continue
    }
    if forms[id] is Some(f) && (!f.narrow || f.masked) {
      rows[slot] = f.row
      narrow[slot] = f.masked
    } else {
      if slot == a || slot == d {
        return None
      }
      folded = false
    }
  }
  // Keep a full scalar trip in the same 64-instruction window.
  let factor = (64 / count - 1).min(if folded { 15 } else { 4 })
  guard factor >= 2 && (folded || body.nodes.length() * factor <= 512) else {
    return None
  }
  let checks = []
  for i in 0..<@ir.PC {
    if !narrow[i] {
      continue
    }
    let mut wide = bits == 64 && (i == a || i == d)
    if folded {
      for j, row in rows {
        if !narrow[j] && row.terms[i] != 0UL {
          wide = true
        }
      }
    }
    if !wide {
      continue
    }
    let row = rows[i]
    guard row.same(Row::register(i), 0xffffffffUL) else { return None }
    let increment = row.bias.to_int().to_int64()
    let span = increment.abs().reinterpret_as_uint64() * factor.to_uint64()
    guard span <= 0xffffffffUL else { return None }
    checks.push({
      reg: i,
      minimum: if increment < 0L {
        span
      } else {
        0UL
      },
      span,
    })
    rows[i] = { ..Row::register(i), bias: increment.reinterpret_as_uint64(), }
  }
  let mask = @ir.mask(bits)
  guard operand_progress(rows, a, 0UL, mask, factor) is Some(left) &&
    operand_progress(rows, d, imm, mask, factor) is Some(right) else {
    return None
  }
  // For JNE the difference is the only operand. It must not pass
  // through zero in a skipped trip even if both endpoints are nonzero.
  let left = if cc == 5 {
    let delta = (left.initial - (if d < 0 { 0UL } else { right.initial })) &
      mask
    let down = delta > mask >> 1
    let size = if down { (0UL - delta) & mask } else { delta }
    guard size <= (mask - 1UL) / (factor - 1).to_uint64() else { return None }
    { ..left, distance: size * (factor - 1).to_uint64(), down, }
  } else {
    left
  }
  let step = if folded {
    power_step(body, rows, narrow, live, factor)
  } else {
    let steps = Array::makei(count * factor, i => b.steps[i % count])
    let (unrolled, _) = fuse(
      steps,
      0,
      steps.length(),
      FixedArray::make(@ir.SLOTS, any_bits),
      None,
    )
    let writes = unrolled.step.writes.filter(w => w.0 < @ir.PC && live[w.0])
    let repeated = { ..unrolled.step, writes, branches: false, }
    if reads {
      guard share_header_read(repeated) is Some(shared) else { return None }
      shared
    } else {
      compact(repeated, None, [], None)
    }
  }
  Some({ step, count, factor, cc, bits, left, right, checks, folded, })
}
