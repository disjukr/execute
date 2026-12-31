// SPDX-License-Identifier: MIT

///|
/// One acyclic PE32 function. Each return keeps its own original
/// retirement count, physical stack images and final memory versions.
/// A failed speculative evaluation falls through at the entry PC.
pub(all) enum LeafFlow {
  Return(Int32)
  Fork(Int32, LeafFlow, LeafFlow)
  Guarded(Array[(Int32, Bool)], LeafFlow)
}

///|
priv struct LeafExit {
  used : UInt64
  operands : UInt64
  origins : FixedArray[(Int32, Int32)?]
  count : Int32
  writes : Array[(Int32, Int32)]
  stores : Array[LoopStore]
  cells : FixedArray[Int32]
}

///|
pub(all) struct FloatLeaf {
  nodes : Array[@ir.Node]
  spans : Array[ArraySpan]
  reads : Map[Int32, (Int32, Int32)]
  reals : Map[Int32, Int32]
  fields : Map[Int32, UInt64]?
  operand_masks : Array[UInt64]
  flow : LeafFlow
  prefix : LeafPrefix?
  counts : Array[Int32]
  span_masks : Array[UInt64]
  pages : Array[LeafPage?]
  cache_pages : Bool
  resident_pages : Bool
  pinned_spans : UInt64
  range_writer : Int32
  share_stamps : Bool
  hold_stack : Bool
  defer_flags : Bool
  written : (Int32, Int32, Int32)?
  arithmetic_inputs : FixedArray[Bool]?
  limits : Map[Int32, (UInt64, UInt64)]?
  outputs : Array[LeafOutput]
  forwarded : Int32
  reused : Int32
  comparisons : Int32
}

///|
/// A state is forked at a conditional transfer. Scalar SSA names live
/// in the shared graph. The register, stack and memory definitions
/// that reach a use are private to its incoming path.
priv struct LeafState {
  mut used : UInt64
  mut operands : UInt64
  regs : FixedArray[Int32]
  origins : FixedArray[(Int32, Int32)?]
  stack : Stack
  stores : Array[LoopStore]
  mut count : Int32
  mut rounded : Bool
}

///|
fn LeafState::fork(self : LeafState) -> LeafState {
  {
    ..self,
    regs: self.regs.copy(),
    origins: self.origins.copy(),
    stack: {
      ..self.stack,
      slots: self.stack.slots.copy(),
      inputs: self.stack.inputs.copy(),
      values: [],
    },
    stores: self.stores.copy(),
  }
}

///|
priv struct LeafBuilder {
  v : Values
  original : Map[(Int32, Int32, Int32), Int32]
  bases : Map[Int32, (Int32, Int32)]?
  more_paths : Bool
  long_calls : Bool
  output_buffers : Bool
  // In a private self loop a span is the SSA pointer of one
  // checked dword. A later probe may share its translation, but
  // reads and writes keep their original order for alias checks.
  trip : Bool
  blocks : Map[UInt64, @cfg.Block]
  spans : Array[ArraySpan]
  reads : Map[Int32, (Int32, Int32)]
  reals : Map[Int32, Int32]
  fields : Map[Int32, UInt64]?
  ranges : Map[Int32, Binary32]
  checked : Map[Int32, Bool]?
  exits : Array[LeafExit]
  mut visits : Int32
  mut forwarded : Int32
  mut reused : Int32
  mut comparisons : Int32
}

///|
/// A register changed on just one return keeps its incoming value
/// on the other arms. Untouched memory and vacated stack images
/// require a separate predicate, never a sentinel bit pattern.
pub(all) enum LeafTarget {
  Register(Int32)
  Image(Int32)
  Word(Int32, Int32)
}

///|
pub(all) struct LeafOutput {
  target : LeafTarget
  values : Array[Int32]
  // Zero for an unconditional assignment, otherwise one bit per
  // returning arm. Outputs with the same predicate can commit together.
  arms : UInt64
  common : Bool
}

///|
fn leaf_outputs(exits : Array[LeafExit]) -> Array[LeafOutput]? {
  let outputs = []
  guard exits.length() <= 64 else { return None }
  fn add(target : LeafTarget, values : Array[Int32]) -> Unit {
    let mut arms = 0UL
    if values.contains(-1) {
      for i, id in values {
        if id >= 0 {
          arms = arms | (1UL << i)
        }
      }
    }
    let common = values.all(id => id == values[0])
    outputs.push({ target, values, arms, common, })
  }
  let regs = Map([])
  let words = Map([])
  for e in exits {
    for (slot, _) in e.writes {
      regs[slot] = true
    }
    for s in e.stores {
      words[(s.span, s.offset)] = true
    }
  }
  for r, _ in regs {
    let ids = Array::make(exits.length(), r)
    for i, e in exits {
      for (slot, id) in e.writes {
        if slot == r {
          ids[i] = id
        }
      }
    }
    add(Register(r), ids)
  }
  for j in 0..<8 {
    let ids = exits.map(e => e.cells[j])
    if ids.any(x => x >= 0) {
      add(Image(j), ids)
    }
  }
  for key, _ in words {
    let (span, d) = key
    let ids = Array::make(exits.length(), -1)
    for i, e in exits {
      for s in e.stores {
        if span == s.span && d == s.offset {
          ids[i] = s.value
        }
      }
    }
    add(Word(span, d), ids)
  }
  Some(outputs)
}

///|
/// Address arithmetic stays modulo 2^32. A loaded base can name a
/// subsequent span only when it is a complete, original pointer
/// word from a preceding span. A later write can't redefine it.
fn LeafState::origin(
  state : LeafState,
  step : @ir.Step,
  address : Int32,
) -> (Int32, Int32)? {
  guard range_form(step, address) is Some(form) else { return None }
  let mut source = -1
  let mut delta = form.row.bias.to_int()
  for r, term in form.row.terms {
    if term.to_int() == 0 {
      continue
    }
    guard state.origins[r] is Some((base, offset)) else { return None }
    if base < 0 {
      // A proven constant index is a displacement modulo 2^32.
      delta += term.to_int() * offset
    } else {
      guard source < 0 && term.to_int() == 1 else { return None }
      source = base
      delta += offset
    }
  }
  Some((source, delta))
}

///|
fn LeafBuilder::access(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  address : Int32,
  bytes : Int32,
  write : Bool,
) -> (Int32, Int32)? {
  if g.trip {
    guard bytes == 4 && g.trip_address(state, step, address) is Some(addr) else {
      return None
    }
    return Some((g.v.add(Check(addr, 4, false, write)), 0))
  }
  guard address >= 0 &&
    range_form(step, address) is Some(form) &&
    (
      form.masked ||
      (form.row.bias <= 0xffffffffUL && form.row.terms.all(x => x == 0UL))
    ) &&
    state.origin(step, address) is Some((root, d)) &&
    (
      !write ||
      root == @ir.SP ||
      (g.output_buffers && root >= 0 && root < @ir.PC)
    ) &&
    d <= 0x7fffffff - bytes else {
    return None
  }
  let rights = if write { 2 } else { 1 }
  for i, old in g.spans {
    if old.pointer == root {
      // Distinct absolute read-only constants can live on unrelated pages.
      if g.long_calls && root < 0 && old.low >> 12 != d >> 12 {
        continue
      }
      let low = old.low.min(d)
      let high = old.high.max(d + bytes)
      guard high.to_int64() - low.to_int64() <= 4096L else { return None }
      g.spans[i] = { ..old, low, high, rights: old.rights | rights, }
      state.used = state.used | (1UL << i)
      return Some((i, d))
    }
  }
  let index = g.spans.length()
  guard index < (if g.long_calls { 16 } else if g.more_paths { 12 } else { 8 }) else {
    return None
  }
  state.used = state.used | (1UL << index)
  g.spans.push({
    terms: if root < 0 {
      []
    } else {
      [(root, 1UL)]
    },
    low: d,
    high: d + bytes,
    narrow: true,
    stride: 0,
    rights,
    pointer: root,
  })
  Some((index, d))
}

///|
/// Stores are private SSA definitions until a return commits. All
/// surviving original inputs must still agree at that point, even
/// when sharing a version word with the destination stack page.
fn LeafBuilder::load(
  g : LeafBuilder,
  state : LeafState,
  loc : (Int32, Int32),
  bytes : Int32,
) -> Int32? {
  let (span, d) = loc
  for i = state.stores.length() - 1; i >= 0; i = i - 1 {
    let s = state.stores[i]
    if span == s.span && d < s.offset + s.bytes && s.offset < d + bytes {
      guard d == s.offset && bytes == s.bytes else { return None }
      g.forwarded += 1
      return Some(s.value)
    }
  }
  if g.original.get((span, d, bytes)) is Some(id) {
    g.reused += 1
    return Some(id)
  }
  let id = g.v.add(Load(if g.trip { span } else { 0 }, 0, bytes))
  g.original[(span, d, bytes)] = id
  g.reads[id] = loc
  Some(id)
}

///|
/// At a return there is no later read capturing an earlier version.
/// A preceding write is redundant only if it covered exactly the
/// same word and every intervening consumer has been forwarded.
fn LeafState::store(
  state : LeafState,
  loc : (Int32, Int32),
  id : Int32,
) -> Bool {
  let (span, d) = loc
  let store : LoopStore = { span, offset: d, bytes: 4, value: id, }
  for i, s in state.stores {
    if span == s.span && d < s.offset + s.bytes && s.offset < d + 4 {
      guard d == s.offset && s.bytes == 4 else { return false }
      state.stores[i] = store
      return true
    }
  }
  state.stores.push(store)
  true
}

///|
/// Import the ordinary Lifter's integer operations and flags. Only
/// pure nodes and a single dword access are admitted. A caller
/// can push arguments and a checked return address onto the stack.
fn LeafBuilder::integer(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  stack_writes~ : Bool = false,
) -> Bool {
  let writes_word = !step.stores.is_empty()
  guard !writes_word || (stack_writes && step.stores.length() == 1) else {
    return false
  }
  let ids = []
  fn input(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      state.regs[id]
    } else {
      ids[id - @ir.SLOTS]
    }
  }
  let mut ok = true
  let mut ptr = None
  for i, node in step.nodes {
    let id = match node {
      Check(addr, 4, false, write) => {
        guard ptr is None &&
          write == writes_word &&
          g.access(state, step, addr, 4, write) is Some(loc) else {
          return false
        }
        ptr = Some((i + @ir.SLOTS, loc))
        g.v.add(Literal(0UL))
      }
      Load(p, 0, 4) => {
        guard !writes_word &&
          ptr is Some((key, loc)) &&
          p == key &&
          g.load(state, loc, 4) is Some(value) else {
          return false
        }
        value
      }
      n if pure_integer(n) ||
        (g.long_calls && n is (TrapIf(_, 17) | Quotient(_, _, _))) => {
        n.each_input(id => {
          if id == @ir.PC ||
            (id >= @ir.ST && id < @ir.ST + 16) ||
            id == @ir.FTW ||
            (id == @ir.FSW && state.rounded) {
            ok = false
          }
        })
        guard ok else { return false }
        // Accept DIV or IDIV only if all of the lifter's trap checks
        // disappear and the original quotient folds to one constant.
        let renamed = map_inputs(n, input)
        match renamed {
          // After FNSTSW and a byte test the predicate can already
          // be a single bit. Even parity of 0 or 1 is logical NOT.
          EvenParity(a) if g.v.bits(a).may <= 1UL =>
            g.v.binary(Xor, a, g.v.add(Literal(1UL)))
          TrapIf(cond, 17) => {
            guard g.v.constant(cond) == Some(0UL) else { return false }
            g.v.add(Literal(0UL))
          }
          Quotient(_, _, _) => {
            let value = g.v.fold(renamed)
            guard g.v.constant(value) is Some(_) else { return false }
            value
          }
          _ => g.v.fold(renamed)
        }
      }
      _ => return false
    }
    ids.push(id)
  }
  if writes_word {
    let s = step.stores[0]
    guard ptr is Some((key, loc)) &&
      key == s.address &&
      s.bytes == 4 &&
      s.offset == 0 &&
      s.value != @ir.PC &&
      !(s.value >= @ir.ST && s.value < @ir.ST + 16) &&
      s.value != @ir.FTW &&
      !(s.value == @ir.FSW && state.rounded) &&
      state.store(loc, input(s.value)) else {
      return false
    }
  }
  let origins = []
  let writes = []
  for (slot, from) in step.writes {
    guard slot <= @ir.OF &&
      from != @ir.PC &&
      from != @ir.FTW &&
      (from < @ir.ST || from >= @ir.ST + 16) &&
      (from != @ir.FSW || !state.rounded) else {
      return false
    }
    let id = input(from)
    if slot < @ir.PC && !g.trip {
      let base = if g.long_calls && g.v.constant(id) is Some(offset) {
        Some((-1, offset.to_int()))
      } else if g.reads.contains(id) {
        Some((id, 0))
      } else if state.origin(step, from) is Some(affine) {
        Some(affine)
      } else if g.bases is Some(saved) {
        // A PUSH can pass a pointer derived from the caller's SP.
        // Resolve its forwarded value back to the same stack span.
        // Masking a forwarded GPR to a dword leaves the same PE32
        // address. A restored register and an untouched register on
        // the other arm can then share one span at the join.
        let source = if id >= @ir.SLOTS &&
          g.v.nodes[id - @ir.SLOTS] is Bin(And, raw, mask) &&
          g.v.constant(mask) == Some(0xffffffffUL) &&
          (raw < @ir.PC || saved.contains(raw)) {
          raw
        } else {
          id
        }
        Some(saved.get(source).unwrap_or((source, 0)))
      } else {
        None
      }
      if g.bases is Some(saved) && base is Some(source) {
        saved[id] = source
      }
      origins.push((slot, base))
    }
    writes.push((slot, id))
  }
  for (slot, origin) in origins {
    state.origins[slot] = origin
  }
  for (slot, id) in writes {
    state.regs[slot] = id
  }
  true
}

///|
/// All original inputs are checked separately before commit. A
/// binary64 source is narrowed only after an exact round trip. The
/// smaller interval leaves room for products and differences whose
/// original x87 exponent range was wider than that of binary32.
fn LeafBuilder::real(g : LeafBuilder, raw : Int32, fmt : Int32) -> Int32? {
  if fmt == @fp.F32 && g.ranges.contains(raw) {
    return Some(raw)
  }
  guard g.reads.contains(raw) else { return None }
  if g.reals.get(raw) is Some(id) {
    return Some(id)
  }
  let id = if fmt == @fp.F64 {
    let code = @fp.code(@fp.COPY, @fp.F64, @fp.F64, @fp.F32)
    let zero = g.v.add(Literal(0UL))
    let result = g.v.add(FloatEval(code, raw, zero, raw, zero, @ir.FCW))
    g.v.facts[result - @ir.SLOTS] = { must: 0UL, may: 0xffffffffUL, }
    result
  } else {
    raw
  }
  g.reals[raw] = id
  g.ranges[id] = if g.trip { trip_range } else { { unit: -55, top: 24, } }
  Some(id)
}

///|
fn LeafBuilder::memory(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  width : Int32,
  write : Bool,
) -> (Int32, Int32)? {
  let id = data_address(step)
  guard id >= 0 else { return None }
  let mut checked = None
  for node in step.nodes {
    if node is Check(address, n, align, writes) {
      guard checked is None &&
        n == width &&
        !align &&
        write == writes &&
        (if g.trip {
          id == address
        } else {
          state.origin(step, address) is Some(origin) &&
          state.origin(step, id) == Some(origin)
        }) else {
        return None
      }
      checked = Some(address)
    }
  }
  guard checked is Some(access) &&
    g.access(state, step, access, width, write) is Some((span, d)) else {
    return None
  }
  let v = g.v
  if g.trip {
    guard v.nodes[span - @ir.SLOTS] is Check(addr, _, _, _) else { return None }
    state.regs[@ir.FDP] = addr
    return Some((span, d))
  }
  let base = g.spans[span].pointer
  let displacement = v.add(
    Literal(d.to_int64().reinterpret_as_uint64() & 0xffffffffUL),
  )
  let address = if base < 0 {
    displacement
  } else {
    v.binary(
      And,
      v.binary(Add, base, displacement),
      v.add(Literal(0xffffffffUL)),
    )
  }
  state.regs[@ir.FDP] = address
  Some((span, d))
}

///|
fn LeafBuilder::argument(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  arg : @x86.FloatArg,
) -> Int32? {
  match arg {
    Stack(i) => {
      guard i < state.stack.height else { return None }
      let id = state.stack.read(i)
      if id < 0 {
        None
      } else {
        Some(id)
      }
    }
    Constant(k) if k == 0 || k == 6 => {
      let id = g.v.add(Literal(if k == 0 { 0x3f800000UL } else { 0UL }))
      g.ranges[id] = { unit: 0, top: 0, }
      Some(id)
    }
    Real(_, fmt) if fmt is (@fp.F32 | @fp.F64) => {
      let width = if fmt == @fp.F32 { 4 } else { 8 }
      guard g.memory(state, step, width, false) is Some(loc) &&
        g.load(state, loc, width) is Some(raw) else {
        return None
      }
      guard g.real(raw, fmt) is Some(id) else { return None }
      // Track actual x87 memory operands, including dead loads.
      // A raw word used as an integer on another arm does not need
      // a floating-point guard there. Forwarded SSA values retain
      // the check at their original floating-point read.
      if g.fields is Some(fields) && g.reals.contains(raw) {
        if !fields.contains(raw) {
          fields[raw] = 1UL << fields.length().min(63)
        }
        state.operands = state.operands | fields[raw]
      }
      Some(id)
    }
    _ => None
  }
}

///|
/// Keep less and equal separate until a status bit is actually read.
/// All operands are proven finite so C2 clears even for a quiet test.
fn LeafBuilder::compare(g : LeafBuilder, a : Int32, b : Int32) -> Int32 {
  let v = g.v
  fn flag(predicate : Int32, shift : UInt64) -> Int32 {
    let bit = v.add(FloatBinary(Predicate(predicate), 32, a, b))
    v.facts[bit - @ir.SLOTS] = { must: 0UL, may: 1UL, }
    v.binary(Shl, bit, v.add(Literal(shift)))
  }
  g.comparisons += 1
  v.binary(Or, flag(1, 8UL), flag(0, 14UL))
}

///|
/// Use a static bound whenever possible. In a complete call loop, a
/// guarded operation can also be evaluated as a non-trapping Wasm f32
/// before making any memory or status changes. The entry already has
/// sticky PE, masked exceptions and 24-bit round-to-nearest precision.
/// The subsequent x87 action must still overwrite C1 before observation.
fn LeafBuilder::arithmetic(
  g : LeafBuilder,
  kind : Int32,
  x : Int32,
  y : Int32,
  checks : Array[(Int32, Bool)]?,
) -> Int32? {
  guard g.ranges.get(x) is Some(left) && g.ranges.get(y) is Some(right) else {
    return None
  }
  let v = g.v
  if kind != @fp.DIV &&
    left.operation(v, g.ranges, kind, x, y, right) is Some(id) {
    return Some(id)
  }
  guard checks is Some(guards) else { return None }
  let action : @x86.FloatOp = match kind {
    @fp.ADD => FAdd
    @fp.SUB => FSub
    @fp.MUL => FMul
    @fp.DIV => FDiv
    _ => return None
  }
  let result = v.add(FloatBinary(action, 32, x, y))
  v.facts[result - @ir.SLOTS] = { must: 0UL, may: 0xffffffffUL, }
  // Narrow a checked intermediate once so later operations can
  // resume static proofs. Two grid spacings of 2^-63 still have an
  // exact product on the normal grid. Keep this guard on every path
  // producing the value, even when the SSA node is shared.
  let range : Binary32 = if g.checked is Some(checked) {
    checked[result] = true
    { unit: -63, top: 40, }
  } else {
    { unit: -149, top: 128, }
  }
  g.ranges[result] = range
  let mask = v.add(Literal(0x7fffffffUL))
  let zero = v.add(Literal(0UL))
  fn is_zero(id : Int32) -> Int32 {
    v.binary(Eq, v.binary(And, id, mask), zero)
  }
  // A sum or difference of finite binary32 values cannot lose a
  // nonzero result to zero. Products and quotients can. Reject
  // rounding up to the smallest normal as in the short x87 stage.
  let (low, width) = if g.checked is Some(_) {
    range.input_limits()
  } else {
    let first = if kind is (@fp.MUL | @fp.DIV) {
      0x800001UL
    } else {
      0x800000UL
    }
    (first, 0x7f7fffffUL - first)
  }
  let mag = v.binary(And, result, mask)
  let normal = v.binary(
    Lt,
    v.binary(Sub, mag, v.add(Literal(low))),
    v.add(Literal(width + 1UL)),
  )
  let exact_zero = match kind {
    @fp.DIV => v.binary(And, is_zero(result), is_zero(x))
    @fp.MUL =>
      v.binary(And, is_zero(result), v.binary(Or, is_zero(x), is_zero(y)))
    _ => is_zero(result)
  }
  // Inf and NaN from division by zero both fail this test, including 0/0.
  let proof = (v.binary(Or, normal, exact_zero), true)
  if !guards.contains(proof) {
    guards.push(proof)
  }
  Some(result)
}

///|
/// Model the same dense x87 stack as the short expression pass.
/// The stack starts empty. Values of vacated physical cells remain
/// observable, including on the short arms of a conditional return.
fn LeafBuilder::floating(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  op : @x86.FpuOp,
  opcode : Int32,
  checks~ : Array[(Int32, Bool)]? = None,
) -> Bool {
  let s = state.stack
  let v = g.v
  let regs = state.regs
  let mut rounded = false
  let mut comparison = None
  match op {
    Load(arg) => {
      guard g.argument(state, step, arg) is Some(id) &&
        s.height < 8 &&
        s.push_value(id) else {
        return false
      }
    }
    Exchange(i) => {
      guard i < s.height else { return false }
      let a = s.read(0)
      let b = s.read(i)
      guard a >= 0 && b >= 0 else { return false }
      s.slots[s.slot(0)] = b
      s.slots[s.slot(i)] = a
    }
    Sign(abs) => {
      let a = s.read(0)
      guard a >= 0 && g.ranges.get(a) is Some(range) else { return false }
      let result = if abs {
        v.binary(And, a, v.add(Literal(0x7fffffffUL)))
      } else {
        v.binary(Xor, a, v.add(Literal(0x80000000UL)))
      }
      g.ranges[result] = range
      s.slots[s.slot(0)] = result
    }
    Arithmetic(kind, dst, arg, reverse, pop) if kind
      is (@fp.ADD | @fp.SUB | @fp.MUL | @fp.DIV) => {
      guard dst < s.height else { return false }
      let a = s.read(dst)
      guard a >= 0 && g.argument(state, step, arg) is Some(b) else {
        return false
      }
      let (x, y) = if reverse { (b, a) } else { (a, b) }
      guard g.arithmetic(kind, x, y, checks) is Some(result) else {
        return false
      }
      s.slots[s.slot(dst)] = result
      if pop && !s.pop_value() {
        return false
      }
      rounded = true
    }
    Store(Stack(i), pop, false) => {
      guard i < s.height && s.copy_top(i, pop) else { return false }
    }
    Store(Real(_, @fp.F32), pop, false) => {
      let a = s.read(0)
      guard a >= 0 &&
        g.memory(state, step, 4, true) is Some(loc) &&
        state.store(loc, a) else {
        return false
      }
      if pop && !s.pop_value() {
        return false
      }
    }
    Compare(arg, n, _, false) => {
      let a = s.read(0)
      guard a >= 0 && g.argument(state, step, arg) is Some(b) && n <= s.height else {
        return false
      }
      for _ in 0..<n {
        if !s.pop_value() {
          return false
        }
      }
      comparison = Some(g.compare(a, b))
    }
    _ => return false
  }
  // C1 from a rounded result is not yet materialized. Reject a
  // function that reads or returns it before an overwriting action.
  state.rounded = rounded
  let status = if comparison is Some(flags) {
    v.binary(Or, v.binary(And, @ir.FSW, v.add(Literal(0x80ffUL))), flags)
  } else {
    v.binary(And, regs[@ir.FSW], v.add(Literal(0xc5ffUL)))
  }
  let top = (-s.height & 7).to_uint64() << 11
  regs[@ir.FSW] = v.binary(Or, status, v.add(Literal(top)))
  regs[@ir.FOP] = v.add(Literal(opcode.to_uint64()))
  regs[@ir.FIP] = v.add(CodeAddress(step.pc))
  true
}

///|
/// Functions and call loops use the same value table, stack and
/// physical memory versions. Only their verified boundaries differ.
fn begin_leaf(
  by_pc : Map[UInt64, @cfg.Block],
  pointers : Bool,
  more_paths~ : Bool = false,
  long_calls~ : Bool = false,
  track_inputs~ : Bool = false,
  check_ranges~ : Bool = false,
  output_buffers~ : Bool = false,
  trip~ : Bool = false,
) -> (LeafBuilder, LeafState) {
  let g : LeafBuilder = {
    v: {
      nodes: [],
      seen: Map([]),
      facts: [],
      inputs: FixedArray::make(@ir.SLOTS, any_bits),
    },
    original: Map([]),
    more_paths,
    long_calls,
    output_buffers,
    trip,
    bases: if pointers {
      Some(Map([]))
    } else {
      None
    },
    blocks: by_pc,
    spans: [],
    reads: Map([]),
    reals: Map([]),
    fields: if track_inputs {
      Some(Map([]))
    } else {
      None
    },
    ranges: Map([]),
    checked: if check_ranges {
      Some(Map([]))
    } else {
      None
    },
    exits: [],
    visits: 0,
    forwarded: 0,
    reused: 0,
    comparisons: 0,
  }
  let state : LeafState = {
    used: 0UL,
    operands: 0UL,
    regs: FixedArray::makei(@ir.SLOTS, i => i),
    origins: FixedArray::makei(@ir.PC, i => Some((i, 0))),
    stack: {
      values: [],
      slots: FixedArray::make(8, -1),
      inputs: FixedArray::make(8, -1),
      height: 0,
      empty: 0,
      occupied: 0,
      live: 0,
      vacant: 0x5555,
      arithmetic: false,
    },
    stores: [],
    count: 0,
    rounded: false,
  }
  (g, state)
}

///|
fn LeafBuilder::finish_path(g : LeafBuilder, state : LeafState) -> LeafFlow {
  let writes = []
  for slot, value in state.regs {
    if slot != value {
      writes.push((slot, value))
    }
  }
  let index = g.exits.length()
  g.exits.push({
    used: state.used,
    operands: state.operands,
    origins: state.origins,
    count: state.count,
    writes,
    stores: state.stores,
    cells: state.stack.slots,
  })
  Return(index)
}

///|
/// One bit per physical interval. A pointer into a later span can be
/// computed from one or more preceding loads. Include all of those
/// parents on every path that uses it. Stores remain unconditional
/// participants in the snapshot, including on a short arm.
fn LeafBuilder::branch_inputs(g : LeafBuilder) -> Array[UInt64] {
  if g.exits.length() < 2 || g.spans.length() > 63 {
    return []
  }
  let deps : Array[UInt64] = []
  for i, node in g.v.nodes {
    let mut mask = 0UL
    if g.reads.get(i + @ir.SLOTS) is Some((span, _)) {
      mask = 1UL << span
    } else {
      node.each_input(id => {
        if id >= @ir.SLOTS {
          mask = mask | deps[id - @ir.SLOTS]
        }
      })
    }
    deps.push(mask)
  }
  let parents : Array[UInt64] = []
  let mut writers = 0UL
  for i, span in g.spans {
    let bit = 1UL << i
    if (span.rights & 2) != 0 {
      writers = writers | bit
    }
    let mut mask = 0UL
    for term in span.terms {
      let (id, _) = term
      if id >= @ir.SLOTS {
        mask = mask | deps[id - @ir.SLOTS]
      }
    }
    if mask >= bit {
      return []
    }
    parents.push(mask)
  }
  let uses = g.exits.map(e => {
    let mut mask = e.used | writers
    for i = parents.length() - 1; i >= 0; i = i - 1 {
      if (mask & (1UL << i)) != 0 {
        mask = mask | parents[i]
      }
    }
    mask
  })
  if uses.all(v => v == uses[0]) {
    []
  } else {
    uses
  }
}

///|
/// Only arithmetic uses depend on the narrower entry interval.
/// Mark their complete backward slice across all arms, including
/// sign changes and words forwarded through an inlined call. Loads
/// used solely for comparison, copies and state images still need
/// the finite normal-or-zero and exact conversion checks.
fn leaf_operands(nodes : Array[@ir.Node]) -> FixedArray[Bool] {
  let needs = FixedArray::make(nodes.length(), false)
  for i = nodes.length() - 1; i >= 0; i = i - 1 {
    let node = nodes[i]
    if needs[i] || node is FloatBinary(FAdd | FSub | FMul | FDiv, _, _, _) {
      node.each_input(id => if id >= @ir.SLOTS { needs[id - @ir.SLOTS] = true })
    }
  }
  needs
}

///|
/// A PE32 address is invariant in the pinned reader if every completed
/// arm returns its original low dword. The origin of a stack restore
/// can prove this even through nested pushes, calls and returns. No
/// load is hoisted, including pointers read from invariant addresses.
fn LeafBuilder::pinned_spans(
  g : LeafBuilder,
  pages : Array[LeafPage?],
  masks : Array[UInt64],
) -> UInt64 {
  let mut keep = 0UL
  for i, s in g.spans {
    let bit = 1UL << i
    guard s.narrow && pages[i] is None && masks.all(m => (m & bit) != 0UL) else {
      continue
    }
    match s.terms {
      [] => keep = keep | bit
      [(reg, 1UL)] if reg >= 0 &&
        reg < @ir.PC &&
        g.exits.all(e => e.origins[reg] == Some((reg, 0))) => keep = keep | bit
      _ => ()
    }
  }
  keep
}

///|
/// Only an unconditional, invariant writer gives the other spans a
/// stable exclusion interval. Distinct virtual addresses can still
/// alias its physical bytes. The emitter clips the interval at run time.
fn LeafBuilder::range_writer(g : LeafBuilder, pinned : UInt64) -> Int32 {
  let mut writer = -1
  for i, span in g.spans {
    if (span.rights & 2) != 0 {
      guard writer < 0 && (pinned & (1UL << i)) != 0UL else { return -1 }
      writer = i
    }
  }
  writer
}

///|
/// Preserve the status word of the last comparison, including on a
/// short return. When a branch has already observed one of its bits,
/// use that observation only for the outputs of that particular arm.
/// Requires neither speculation on an untaken path nor any new reads.
fn LeafBuilder::resolve_comparisons(g : LeafBuilder, root : LeafFlow) -> Unit {
  let v = g.v
  let zero = v.add(Literal(0UL))
  let one = v.add(Literal(1UL))
  fn visit(flow : LeafFlow, facts : Map[Int32, Int32]) -> Unit {
    match flow {
      Guarded(_, next) => visit(next, facts)
      Fork(id, yes, no) => {
        let taken = facts.copy()
        if v.bits(id).may <= 1UL {
          taken[id] = one
        }
        if id >= @ir.SLOTS &&
          v.nodes[id - @ir.SLOTS] is FloatBinary(Predicate(p), w, a, b) &&
          (p == 0 || p == 1) {
          // Equality and strict less-than are mutually exclusive.
          // On the false edge the other result stays unknown.
          let other = @ir.Node::FloatBinary(Predicate(1 - p), w, a, b)
          if v.seen.get(other) is Some(i) {
            taken[i] = zero
          }
        }
        visit(yes, taken)
        facts[id] = zero
        visit(no, facts)
      }
      Return(index) => {
        fn rewrite(id : Int32, depth : Int32) -> Int32 {
          if facts.get(id) is Some(replacement) {
            return replacement
          }
          guard depth > 0 &&
            id >= @ir.SLOTS &&
            v.nodes[id - @ir.SLOTS] is Bin(op, a, b) else {
            return id
          }
          let x = rewrite(a, depth - 1)
          let y = rewrite(b, depth - 1)
          let result = if a == x && b == y { id } else { v.binary(op, x, y) }
          facts[id] = result
          result
        }
        let writes = g.exits[index].writes
        for i, pair in writes {
          let (slot, id) = pair
          if slot == @ir.FSW || (slot >= @ir.CF && slot <= @ir.OF) {
            writes[i] = (slot, rewrite(id, 32))
          }
        }
      }
    }
  }
  visit(root, Map([]))
}

///|
fn LeafBuilder::finish_leaf(
  g : LeafBuilder,
  flow : LeafFlow,
  prefix : LeafPrefix?,
  lazy_spans~ : Bool = false,
  reuse~ : Int32 = 0,
) -> FloatLeaf? {
  if g.comparisons > 0 && g.exits.length() > 1 {
    g.resolve_comparisons(flow)
  }
  guard leaf_outputs(g.exits) is Some(outputs) else { return None }
  let limits = if reuse == 14 { g.leaf_bounds() } else { None }
  let span_masks = if lazy_spans { g.branch_inputs() } else { [] }
  let pages = if reuse > 0 {
    let proofs = leaf_pages(g.spans, g.reads, span_masks, reuse == 2)
    if prefix is None && proofs.all(p => p is None) {
      []
    } else {
      proofs
    }
  } else {
    []
  }
  let pinned = if reuse >= 7 && prefix is Some(_) {
    g.pinned_spans(pages, span_masks)
  } else {
    0UL
  }
  Some({
    nodes: g.v.nodes,
    spans: g.spans,
    reads: g.reads,
    reals: g.reals,
    fields: g.fields,
    operand_masks: if g.fields is Some(fields) &&
      fields.length() <= 64 &&
      fields.length() == g.reals.length() &&
      g.exits.any(e => e.operands != g.exits[0].operands) {
      g.exits.map(e => e.operands)
    } else {
      []
    },
    flow,
    prefix,
    counts: g.exits.map(e => e.count),
    span_masks,
    cache_pages: reuse >= 3,
    resident_pages: reuse >= 4,
    share_stamps: reuse >= 6,
    hold_stack: reuse == 8,
    defer_flags: reuse == 13,
    written: if reuse >= 11 {
      leaf_writes(g.spans, outputs)
    } else {
      None
    },
    limits,
    arithmetic_inputs: if limits is None && reuse >= 5 {
      Some(leaf_operands(g.v.nodes))
    } else {
      None
    },
    pages,
    pinned_spans: pinned,
    range_writer: if reuse == 16 {
      g.range_writer(pinned)
    } else {
      -1
    },
    outputs,
    forwarded: g.forwarded,
    reused: g.reused,
    comparisons: g.comparisons,
  })
}

///|
/// Expand only a bounded, closed acyclic subgraph. Joining paths
/// share the value table, not the reaching stack or memory version.
/// Every return supplies the complete state of its selected path.
fn LeafBuilder::path(
  g : LeafBuilder,
  pc : UInt64,
  state : LeafState,
  depth : Int32,
) -> LeafFlow? {
  guard depth < 20 && g.blocks.get(pc) is Some(block) && !block.steps.is_empty() else {
    return None
  }
  g.visits += block.steps.length()
  guard g.visits <= 384 else { return None }
  state.count += block.steps.length()
  for step in block.steps {
    guard !step.barrier && step.event is None else { return None }
    if step.x87 is Some((op, opcode)) {
      guard !step.branches && g.floating(state, step, op, opcode) else {
        return None
      }
    } else if !g.integer(state, step) {
      return None
    }
  }
  let last = block.steps[block.steps.length() - 1]
  if @cfg.returns(last) {
    guard state.stack.height == 0 && !state.rounded && g.exits.length() < 12 else {
      return None
    }
    return Some(g.finish_path(state))
  }
  if @cfg.fixed_target(last) is Some(next) {
    return g.path(next, state, depth + 1)
  }
  let id = state.regs[@ir.PC]
  guard @cfg.two_targets(block) &&
    id >= @ir.SLOTS &&
    g.v.nodes[id - @ir.SLOTS] is Select(flag, a, b) &&
    a >= @ir.SLOTS &&
    b >= @ir.SLOTS &&
    g.v.nodes[a - @ir.SLOTS] is CodeAddress(left) &&
    g.v.nodes[b - @ir.SLOTS] is CodeAddress(right) &&
    g.path(left, state.fork(), depth + 1) is Some(yes) &&
    g.path(right, state, depth + 1) is Some(no) else {
    return None
  }
  // A field first needed on one successor must be checked on
  // that edge, even when its address is on an already open page.
  // Reuse the cycle's guarded transitions and per-path input masks.
  if g.fields is Some(_) {
    Some(Fork(flag, Guarded([], yes), Guarded([], no)))
  } else {
    Some(Fork(flag, yes, no))
  }
}

///|
/// The caller has already established a PE32 code window and flat
/// segment bases. Never specialize a partial function by guessing an
/// unseen exit or a particular comparison outcome.
pub fn float_leaf(
  blocks : Array[@cfg.Block],
  entry : UInt64,
  caller~ : Array[@cfg.Block]? = None,
) -> FloatLeaf? {
  let by_pc = Map([])
  for b in blocks {
    if b.pc >> 12 == entry >> 12 {
      if by_pc.contains(b.pc) {
        return None
      }
      by_pc[b.pc] = b
    }
  }
  guard by_pc.get(entry) is Some(first) &&
    first.steps.any(step => step.x87 is Some(_)) else {
    return None
  }
  let (g, state) = begin_leaf(
    by_pc,
    caller is Some(_),
    track_inputs=caller is None,
  )
  let prefix = if caller is Some(loop_blocks) {
    guard g.prefix(state, loop_blocks, entry) is Some(p) else { return None }
    Some(p)
  } else {
    None
  }
  guard g.path(entry, state, 0) is Some(flow) &&
    g.comparisons > 0 &&
    g.exits.length() >= 2 &&
    g.exits.all(e => !e.stores.is_empty()) else {
    return None
  }
  // The public entry starts with a fresh mapping reader. Only an
  // earlier translation in this invocation can supply a second read.
  // Rebuild every data stamp and interval check on the normal path.
  g.finish_leaf(
    flow,
    prefix,
    lazy_spans=prefix is None,
    reuse=if prefix is None { 1 } else { 0 },
  )
}
