// SPDX-License-Identifier: MIT

///|
/// All expression temporaries use the same scratch space as a normal
/// step. No value is live across its exit except architectural state.
const FP_ADDRESS : Int32 = @ir.SLOTS

///|
const FP_POINTER : Int32 = FP_ADDRESS + 1

///|
const FP_BITS : Int32 = FP_POINTER + 1

///|
const FP_TEMP : Int32 = FP_BITS + 1

///|
const FP_REASON : Int32 = FP_TEMP + 1

///|
const FP_VALUE : Int32 = FP_REASON + 1

///|
/// Compile-time facts for a guarded x87 expression. The bit pairs are
/// in logical ST(i) order. A known word has a pending image in the
/// significand local, even after a logical rotation. A fixed layout
/// can use binary64 words when all its expressions use that width.
priv struct FloatFacts {
  mode : Int32
  empty : Int32
  occupied : Int32
  words : Int32
  // A raw consumer restores all cells, including popped values for
  // which the occupied-word facts no longer hold.
  may_defer : Bool
}

///|
let unknown_float : FloatFacts = {
  mode: 0,
  empty: 0,
  occupied: 0,
  words: 0,
  may_defer: true,
}

///|
/// Size heuristic only. A self loop can amortize the recovery code
/// over many repetitions of one push and pop. Longer expressions
/// also pay for a range proof or a private trip in their own right.
fn has_x87(block : @cfg.Block, threshold : Int32) -> Bool {
  guard block.steps.length() >= threshold else { return false }
  let mut count = 0
  for step in block.steps {
    if step.x87 is Some(_) {
      count += 1
      if count == threshold {
        return true
      }
    }
  }
  false
}

///|
/// Only a size heuristic for reserving the lease imports. The final
/// expression still needs a full plan and live page proofs at entry.
fn many_float_stores(b : @cfg.Block) -> Bool {
  guard b.steps.length() >= 6 else { return false }
  let mut stores = 0
  let mut count = 0
  for step in b.steps {
    if step.x87 is Some((op, _)) {
      count += 1
      if op is Store(Real(_, @fp.F32), _, _) {
        stores += 1
      }
      if count >= 6 && stores >= 3 {
        return true
      }
    } else {
      count = 0
      stores = 0
    }
  }
  false
}

///|
/// Only a unique earlier predecessor can supply this label's state.
/// Joins, independently reachable labels and loop headers start fresh.
fn float_predecessors(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
) -> FixedArray[Int32] {
  let parents = FixedArray::make(blocks.length(), -1)
  for i, b in blocks {
    for pc in b.successors {
      if labels.get(pc) is Some(dst) {
        parents[dst] = if parents[dst] == -1 && dst > i { i } else { -2 }
      }
    }
  }
  parents
}

///|
fn Code::remember_float(
  c : Code,
  s : @optimize.SingleStage,
  double : Bool,
) -> Unit {
  guard c.float_facts is Some(prior) else { return }
  let mut occupied = prior.occupied | s.occupied
  let mut empty = prior.empty | s.empty
  let mut words = prior.words
  for i, id in s.slots {
    let bit = 1 << (2 * i)
    if (s.vacant & bit) != 0 {
      empty = empty | (3 * bit)
      occupied = occupied & bit.lnot()
      words = words & bit.lnot()
    } else if id >= 0 {
      occupied = occupied | bit
      empty = empty & (3 * bit).lnot()
      if double && !c.wide_cells() {
        words = words & bit.lnot()
      } else {
        words = words | bit
      }
    }
  }
  fn rotate(bits : Int32) -> Int32 {
    ((bits * 65537) >> ((-2 * s.height) & 14)) & 65535
  }
  c.float_facts = Some({
    mode: if s.arithmetic && !double {
      2
    } else {
      prior.mode.max(1)
    },
    empty: rotate(empty),
    occupied: rotate(occupied),
    words: rotate(words),
    may_defer: prior.may_defer ||
    ((!double || c.wide_cells()) && s.slots.any(id => id >= 0)),
  })
}

///|
fn Code::fp_reason(c : Code, why : Int32) -> Unit {
  c.lit(why.to_uint64())
  c.set(c.slot(FP_REASON))
}

///|
/// A committed expression has no intermediate status bits. Report
/// that separately from an exact operation whose status is zero.
/// A failed attempt is a guard event, never a retired instruction.
fn Code::fp_observe(c : Code, step : @ir.Step, failed : Bool) -> Unit {
  c.lit(@ir.OBSERVE_X87.to_uint64())
  c.op(0xa7)
  c.lit(0UL)
  let (_, code) = step.x87.unwrap()
  c.lit((code | (if failed { 0x1000 } else { 0x800 })).to_uint64())
  c.value(@ir.FCW)
  if failed {
    c.value(FP_REASON)
    c.lit(9UL)
    c.get(STOP)
    c.raw(b"\x50\x1b")
  } else {
    c.lit(0UL)
  }
  c.address(step.pc)
  c.address(step.next)
  c.op(0x10)
  c.assists.push(c.bytes.length())
  c.raw(b"\x00\x1a")
}

///|
/// Address expressions come from Step::address, before SSA or template
/// rewriting. The compiler never needs a second x86 decoder here.
fn Code::fp_address(c : Code, step : @ir.Step, id : Int32) -> Unit {
  if id < @ir.SLOTS {
    c.value(id)
    return
  }
  match step.nodes[id - @ir.SLOTS] {
    Literal(n) => c.lit(n)
    CodeAddress(pc) => c.address(pc)
    Bin(op, a, b) => {
      c.fp_address(step, a)
      c.fp_address(step, b)
      c.binary(op)
    }
    _ => abort("invalid x87 address expression")
  }
}

///|
/// Use the existing permission, stripe and alias rules. A failed
/// translation leaves the expression before its only possible store.
fn Code::fp_memory(
  c : Code,
  step : @ir.Step,
  id : Int32,
  format : Int32,
  write : Bool,
  prior~ : (Int32, Int32)? = None,
  overwritten~ : Bool = false,
  window~ : FloatWindow? = None,
) -> Unit {
  let width = match format {
    @fp.I16 => 2
    @fp.F64 | @fp.I64 => 8
    _ => 4
  }
  c.fp_address(step, id)
  c.set(c.slot(FP_ADDRESS))
  c.pinned = false
  if c.outline {
    if overwritten {
      // Only a live, writable, non-code stack page may hide the
      // first store. The next stage forwards its exact word and
      // overwrites all four bytes within the prepaid block budget.
      // The ordinary arm must still report this store's own fault
      // or executable alias at its original checkpoint.
      c.raw(b"\x02\x40\x02\x40")
      c.field_pointer()
      c.op(0x1a)
      c.lit(0UL)
      c.set(ALIAS)
      c.raw(b"\x0c\x01\x0b")
      c.move_call(FP_ADDRESS, 4, Some(FP_BITS), ALIAS, 1, window_miss=true)
      c.op(0x0b)
      return
    }
    let word = if width == 4 && c.stack_word_offset(step, id) is Some(at) {
      let forwarded = if prior is Some((offset, value)) && offset == at {
        Some(value)
      } else {
        None
      }
      Some((at, forwarded))
    } else {
      None
    }
    if window is Some(w) {
      let forwarded = match word {
        Some((_, value)) => value
        None => None
      }
      c.fp_window_move(w, step, write, forwarded)
    } else if write {
      c.move_call(FP_ADDRESS, width, Some(FP_BITS), ALIAS, 0, word~)
    } else {
      c.move_call(FP_ADDRESS, width, None, FP_BITS, 0, word~)
    }
    return
  }
  // Validate a private translation for this operand. Crossings,
  // aliasing writes and lost leases still need both page checks.
  // The slow arm of a complete window has already missed its
  // private check. Keep both pages and the original segment bias.
  let fast = !c.short_access &&
    c.leased &&
    !(window is Some({ staged: true, .. }))
  if fast {
    // Use the same block depth for a failed window and a failed
    // single translation. Neither can skip a tail-page check.
    let offset = if window is Some(w) {
      let (span, offset) = w.offsets[step.pc]
      c.raw(b"\x02\x40\x02\x40")
      c.value(w.first)
      c.raw(b"\x50\x0d\x00")
      c.value(span)
      offset
    } else {
      c.value(FP_ADDRESS)
      c.set(MOVE_ADDRESS)
      c.private_address(width)
      0
    }
    if write {
      c.value(FP_BITS)
      c.mem([0x3c, 0x3d, 0x3e, 0x37][width.ctz()], 0, offset)
      c.lit(0UL)
      c.set(ALIAS)
    } else {
      c.mem([0x31, 0x33, 0x35, 0x29][width.ctz()], 0, offset)
      c.set(c.slot(FP_BITS))
    }
    c.private_slow()
  }
  if c.stream_banks() || !c.shared {
    c.bank = translation_bank(step, id)
  }
  c.map_operand(fast.to_int(), FP_ADDRESS, width, write, FP_POINTER)
  c.set(c.slot(FP_POINTER))
  if write {
    if c.shared {
      c.acquire(FP_POINTER)
    }
    c.store({ address: FP_POINTER, offset: 0, bytes: width, value: FP_BITS, })
    if c.shared && !c.batch {
      c.release()
    }
  } else {
    if c.shared && c.versioned {
      c.sample_load(FP_POINTER, 0, width)
    } else {
      if c.shared {
        c.acquire(FP_POINTER)
      }
      c.checked_load(FP_POINTER, 0, width)
      if c.shared {
        c.release()
      }
    }
    c.set(c.slot(FP_BITS))
  }
  if fast {
    c.op(0x0b)
  }
}

///|
/// Use one page translation and one consistent generation snapshot.
/// Preserve each operand's width and order. The next store, numerical
/// check or guard exit can only observe validated values.
fn Code::fp_read_span(
  c : Code,
  step : @ir.Step,
  id : Int32,
  reads : @optimize.SingleReads,
  values : Array[@optimize.SingleValue],
) -> Int32 {
  c.fp_address(step, id)
  c.set(c.slot(FP_ADDRESS))
  c.pinned = false
  c.single_page = None
  // A group can span two pages without any individual load doing so.
  // Keep the rest of the hot region on its single-page path. Only the
  // crossing arm recomputes the original effective addresses.
  let fast = c.leased && c.outline && !c.batch
  if fast {
    c.raw(b"\x02\x40\x02\x40")
  }
  if reads.segment >= 0 {
    // An unaligned segment base can hide a wrap in the guest offset
    // even when the final linear address stays on the same page.
    c.value(FP_ADDRESS)
    c.value(reads.segment)
    c.op(0x7d)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4096 - reads.extent).to_uint64())
    c.op(0x56)
    if fast {
      c.with_index(0x0d, 0)
    } else {
      c.replay_if(0)
    }
  }
  fn read() -> Unit {
    for (i, offset, bytes) in reads.loads {
      c.scalar_load(FP_POINTER, offset, bytes)
      c.set(c.slot(FP_VALUE + i))
    }
  }
  // The same private mapping can cover every operand and a later
  // scalar store. No service can run between the check and these loads.
  if fast {
    c.value(FP_ADDRESS)
    c.set(MOVE_ADDRESS)
    c.private_address(reads.extent)
    c.set(c.slot(FP_POINTER))
    read()
    c.private_slow()
  }
  c.bank = if c.stream_banks() { translation_bank(step, id) } else { 0 }
  c.map_operand(
    if fast {
      3
    } else {
      0
    },
    FP_ADDRESS,
    reads.extent,
    false,
    FP_POINTER,
    on_crossing=if fast { Some(1) } else { None },
  )
  c.set(c.slot(FP_POINTER))
  c.sample_values(FP_POINTER, false, read)
  if fast {
    c.op(0x0b)
  }
  let (last, delta, _) = reads.loads[reads.loads.length() - 1]
  if delta != 0 {
    c.value(FP_ADDRESS)
    c.lit(delta.to_uint64())
    c.op(0x7c)
    c.set(c.slot(FP_ADDRESS))
  }
  if fast {
    c.raw(b"\x0c\x01\x0b")
    for (i, _, width) in reads.loads {
      guard values[i] is Memory(source, address, _) else {
        abort("expected an x87 memory input")
      }
      c.fp_address(source, address)
      c.set(c.slot(FP_ADDRESS))
      c.move_call(FP_ADDRESS, width, None, FP_VALUE + i, 1)
    }
    c.op(0x0b)
  }
  last
}

///|
/// Every input here is a normal binary32 number or signed zero. Round
/// before testing the range. At the negative endpoint the exact power
/// of two is valid. The positive endpoint is already out of range.
/// A failed guard replays before writing memory or raising PE.
fn Code::fp_integer(c : Code, id : Int32, fmt : Int32, truncate : Bool) -> Unit {
  fn round(op : Int32) -> Unit {
    c.fp_number(id)
    c.op(op)
  }
  if truncate {
    round(0x8f)
  } else {
    // Nearest is by far the most frequent control mode.
    c.value(@ir.FCW)
    c.lit(0xc00UL)
    c.op(0x83)
    c.tee(c.slot(FP_TEMP))
    c.raw(b"\x50\x04\x7d")
    round(0x90)
    c.op(0x05)
    c.value(FP_TEMP)
    c.lit(0x400UL)
    c.raw(b"\x51\x04\x7d")
    round(0x8e)
    c.op(0x05)
    c.value(FP_TEMP)
    c.lit(0x800UL)
    c.raw(b"\x51\x04\x7d")
    round(0x8d)
    c.op(0x05)
    round(0x8f)
    c.raw(b"\x0b\x0b\x0b")
  }
  let bits = match fmt {
    @fp.I16 => 16
    @fp.I32 => 32
    _ => 64
  }
  c.raw(b"\xbc\xad")
  c.tee(c.slot(FP_TEMP))
  c.lit(0x7fffffffUL)
  c.op(0x83)
  c.lit((126 + bits).to_uint64() << 23)
  c.value(FP_TEMP)
  c.raw(b"\x42\x1f\x88\x7c\x5a\x0d\x00")
  c.value(FP_TEMP)
  c.raw(b"\xa7\xbe\xae")
}

///|
/// An integer store terminates the group. Its rounded binary32 bits
/// survive translation in FP_TEMP. Preserve sticky PE, replace C1.
fn Code::fp_integer_status(c : Code, id : Int32) -> Unit {
  c.value(FP_TEMP)
  c.value(FP_VALUE + id)
  c.raw(b"\x52\xad\x42\x05\x86\x84")
  c.value(FP_TEMP)
  c.lit(0x7fffffffUL)
  c.op(0x83)
  c.fp_magnitude(id)
  c.raw(b"\x56\xad\x42\x09\x86\x84")
}

///|
fn Code::fp_number(c : Code, id : Int32) -> Unit {
  if c.product is Some((current, home)) && current >= 0 && current == id {
    c.with_index(0x20, home)
    return
  }
  c.value(FP_VALUE + id)
  c.raw(b"\xa7\xbe") // wrap i64, reinterpret f32
}

///|
fn Code::fp_magnitude(c : Code, id : Int32, double~ : Bool = false) -> Unit {
  c.value(FP_VALUE + id)
  c.lit(if double { 0x7fffffffffffffffUL } else { 0x7fffffffUL })
  c.op(0x83)
}

///|
/// Both signs of zero are valid. For products and quotients, loss to
/// zero or rounding up to the smallest normal must use extended precision.
/// A sum of two binary32 inputs is an integer multiple of 2^-149.
fn Code::fp_normal(
  c : Code,
  id : Int32,
  product : (Int32, Int32?)?,
  limits~ : (UInt64, UInt64)? = None,
  fail~ : Int32 = 0,
) -> Unit {
  c.fp_magnitude(id)
  c.tee(c.slot(FP_TEMP))
  let (low, extent) = match limits {
    Some((min, width)) => (min, width + 1UL)
    None => {
      let min = if product is Some(_) { 0x800001UL } else { 0x800000UL }
      (min, 0x7f800000UL - min)
    }
  }
  c.lit(low)
  c.op(0x7d)
  c.lit(extent)
  c.op(0x5a)
  if product is Some((left, right)) {
    // Only an out-of-range result can require the input zero tests.
    // A division needs a zero numerator, a product either zero input.
    c.raw(b"\x04\x40")
    c.value(FP_TEMP)
    c.raw(b"\x50\x45")
    c.with_index(0x0d, fail + 1)
    c.fp_magnitude(left)
    c.raw(b"\x50\x45")
    if right is Some(j) {
      c.fp_magnitude(j)
      c.raw(b"\x50\x45\x71")
    }
    c.with_index(0x0d, fail + 1)
    c.op(0x0b)
  } else {
    c.value(FP_TEMP)
    c.raw(b"\x50\x45\x71")
    c.with_index(0x0d, fail)
  }
}

///|
/// For normal binary64 values and signed zero, the extended image is
/// exact. Denormals, infinities and NaNs still use the x87 helper.
fn Code::fp_double_input(c : Code, i : Int32, fail~ : Int32 = 0) -> Unit {
  c.fp_magnitude(i, double=true)
  c.tee(c.slot(FP_TEMP))
  c.lit(0x0010000000000000UL)
  c.op(0x7d)
  c.lit(0x7fe0000000000000UL)
  c.op(0x5a)
  c.value(FP_TEMP)
  c.raw(b"\x50\x45\x71")
  c.with_index(0x0d, fail)
}

///|
/// Require an exact encoding of the logical, extended input. Reject
/// a missing integer bit, any discarded fraction or a biased exponent
/// outside the selected normal range before testing the sign.
fn Code::fp_source(c : Code, i : Int32, double : Bool) -> Unit {
  guard c.float_facts is Some(facts) && facts.may_defer else {
    return c.fp_extended_source(c.cell(i), double, 0)
  }
  // A join or backedge can carry either encoding. A proven word
  // on the unique predecessor needs no dynamic representation test.
  let known = (facts.words & (1 << (2 * i))) != 0
  let cell = c.cell(i)
  if !known {
    c.get(FP_PENDING)
    c.lit(1UL << (cell * 8))
    c.raw(b"\x83\x50\x04\x7e")
    c.fp_extended_source(cell, double, 1)
    c.op(0x05)
  }
  c.value(@ir.ST + 2 * cell)
  if double && !c.wide_cells() {
    c.raw(b"\xa7\xbe\xbb\xbd")
  }
  if !known {
    c.op(0x0b)
  }
}

///|
fn Code::fp_extended_source(
  c : Code,
  i : Int32,
  double : Bool,
  depth : Int32,
) -> Unit {
  if c.cells is Some(homes) {
    homes.inputs = homes.inputs | (1 << i)
  }
  c.fp_pack(c.slot(@ir.ST + 2 * i), c.slot(FP_TEMP), double, depth, exact=true)
}

///|
/// Pack adjacent x87 locals into a normal binary32/64 or signed
/// zero. A caller accepting truncation must round the tail itself.
/// The raw exponent remains in temp for the overflow check.
fn Code::fp_pack(
  c : Code,
  sig : Int32,
  temp : Int32,
  double : Bool,
  depth : Int32,
  exact~ : Bool,
) -> Unit {
  c.get(sig + 1)
  c.lit(32767UL)
  c.op(0x83)
  c.tee(temp)
  c.get(sig)
  c.raw(b"\x84\x50\x04\x7e") // both fields zero
  c.lit(0UL)
  c.op(0x05)
  c.get(sig)
  if exact {
    c.lit(if double { 0x80000000000007ffUL } else { 0x800000ffffffffffUL })
    c.op(0x83)
    c.lit(0x8000000000000000UL)
    c.op(0x52)
  } else {
    c.raw(b"\x42\x00\x59")
  }
  c.get(temp)
  c.lit(if double { 15361UL } else { 16257UL })
  c.op(0x7d)
  c.lit(if double { 2046UL } else { 254UL })
  c.raw(b"\x5a\x72")
  c.with_index(0x0d, depth + 1)
  c.get(temp)
  c.lit(if double { 15360UL } else { 16256UL })
  c.op(0x7d)
  c.lit(if double { 52UL } else { 23UL })
  c.op(0x86)
  c.get(sig)
  c.lit(if double { 11UL } else { 40UL })
  c.op(0x88)
  c.lit(if double { 0xfffffffffffffUL } else { 0x7fffffUL })
  c.raw(b"\x83\x84\x0b")
  c.get(sig + 1)
  c.lit(32768UL)
  c.op(0x83)
  c.lit(if double { 48UL } else { 16UL })
  c.raw(b"\x86\x84")
}

///|
fn Code::fp_convert(
  c : Code,
  fmt : Int32,
  bits : Int32,
  double : Bool,
  fail~ : Int32 = 0,
) -> Unit {
  c.value(bits)
  match fmt {
    @fp.F32 => ()
    @fp.F64 if double => ()
    @fp.F64 => {
      // Reject a changed NaN payload, signed zero or fraction before
      // checking the narrowed exponent. No host rounding mode is used.
      c.raw(b"\xbf\xb6\xbc\xad")
      c.tee(c.slot(FP_TEMP))
      c.raw(b"\xa7\xbe\xbb\xbd")
      c.value(bits)
      c.op(0x52)
      c.with_index(0x0d, fail)
      c.value(FP_TEMP)
    }
    _ => {
      c.op(0xa7)
      if fmt == @fp.I16 {
        c.op(0xc1)
      } else if !double {
        // [-2^24, 2^24] has no holes in binary32.
        c.lit(0x1000000UL)
        c.raw(b"\xa7\x6a")
        c.lit(0x2000000UL)
        c.raw(b"\xa7\x4b")
        c.with_index(0x0d, fail)
        c.value(bits)
        c.op(0xa7)
      }
      c.raw(if double { b"\xb7\xbd" } else { b"\xb2\xbc\xad" })
    }
  }
}

///|
fn Code::fp_calculation(
  c : Code,
  op : Int32,
  left : Int32,
  right : Int32,
) -> Unit {
  c.fp_number(left)
  if op == @fp.SQRT {
    c.op(0x91)
  } else {
    c.fp_number(right)
    c.op(
      match op {
        @fp.ADD => 0x92
        @fp.SUB => 0x93
        @fp.MUL => 0x94
        _ => 0x95
      },
    )
  }
}

///|
/// Optimizing bodies and dense PE32 baselines request this proof. Count
/// generated guards when the compiler observer is active. These are
/// static sites, independent of which path executes at runtime.
fn single_checks(
  plan : @optimize.SingleExpression,
  optimize : Bool,
  counts : FixedArray[Int32]?,
) -> FixedArray[@optimize.SingleCheck]? {
  guard optimize && !plan.wide_arithmetic else { return None }
  let checks = plan.normal_checks()
  if counts is Some(stats) {
    for i, v in plan.values {
      let check : @optimize.SingleCheck = match checks {
        Some(rows) => rows[i]
        None => OriginalCheck
      }
      let index = match check {
        InputRange(_, _) => 0
        FloatProduct => {
          stats[1] += 1
          4
        }
        ProvenNormal => 1
        NonzeroDivisor(_) | NonnegativeRoot(_) => 2
        OriginalCheck if v is Calculate(_, _, _) => 3
        _ => continue
      }
      stats[index] += 1
    }
  }
  checks
}

///|
fn Code::fp_result(
  c : Code,
  i : Int32,
  v : @optimize.SingleValue,
  loaded : Bool,
  double : Bool,
  prior : (Int32, Int32)?,
  window : FloatWindow?,
  checks : FixedArray[@optimize.SingleCheck]?,
  wide_state : Int32?,
  final_round~ : Bool = false,
) -> Unit {
  let typed = checks is Some(row) && row[i] is FloatProduct
  let slot = if typed {
    match c.product {
      Some((_, home)) => home
      None => c.typed_slot(0x7d)
    }
  } else {
    c.slot(FP_VALUE + i)
  }
  match v {
    Source(cell) => c.fp_source(cell, double)
    Number(n) => {
      c.lit(n)
      if double {
        c.raw(b"\xa7\xbe\xbb\xbd")
      }
    }
    Sign(arg, abs) => {
      c.value(FP_VALUE + arg)
      let sign = if double { 0x8000000000000000UL } else { 0x80000000UL }
      c.lit(if abs { sign - 1UL } else { sign })
      c.op(if abs { 0x83 } else { 0x85 })
    }
    Memory(step, addr, fmt) => {
      if !loaded {
        c.fp_memory(step, addr, fmt, false, prior~, window~)
      }
      c.fp_convert(fmt, if loaded { FP_VALUE + i } else { FP_BITS }, double)
    }
    Calculate(op, left, right) => {
      if double {
        guard wide_state is Some(state) else {
          abort("missing binary64 rounding state")
        }
        return c.fp_wide_result(i, op, left, right, state, final_round~)
      }
      c.fp_calculation(op, left, right)
      if typed {
        c.product = Some((i, slot))
        c.with_index(0x21, slot)
        return
      }
      c.raw(b"\xbc\xad")
    }
  }
  c.set(slot)
  if checks is Some(proved) {
    match proved[i] {
      OriginalCheck => ()
      InputRange(low, width) => {
        c.fp_normal(i, None, limits=Some((low, width)))
        return
      }
      NonzeroDivisor(arg) => {
        c.fp_magnitude(arg)
        c.raw(b"\x50\x0d\x00")
        return
      }
      NonnegativeRoot(arg) => {
        // f32.lt admits -0. The source is already finite.
        c.fp_number(arg)
        c.raw(b"\x43\x00\x00\x00\x00\x5d\x0d\x00")
        return
      }
      ProvenNormal | FloatProduct => return
    }
  }
  match v {
    Memory(_, _, @fp.F64) if double => c.fp_double_input(i)
    Memory(_, _, @fp.F32 | @fp.F64) => {
      c.fp_normal(i, None)
      if double {
        // Reject non-normal m32 operands before widening. A subnormal
        // could otherwise lose its denormal-operand exception.
        c.fp_number(i)
        c.raw(b"\xbb\xbd")
        c.set(slot)
      }
    }
    Calculate(@fp.MUL, left, right) => c.fp_normal(i, Some((left, Some(right))))
    Calculate(@fp.DIV, left, _) => c.fp_normal(i, Some((left, None)))
    Calculate(_, _, _) => c.fp_normal(i, None)
    _ => ()
  }
}

///|
/// Rotate the physical tag bits into the incoming logical order once.
/// A 3 denotes an empty cell, so both bits must be set for each push
/// and at least one must be clear for each live input.
fn Code::fp_guard(
  c : Code,
  plan : @optimize.SingleStage,
  wide_math : Bool,
  fail : Int32,
) -> Unit {
  let prior = c.float_facts.unwrap_or(unknown_float)
  if wide_math {
    // PC=10 or 11, RC=nearest, all exceptions masked. The single
    // precision guard also requires sticky PE and cannot be reused.
    c.value(@ir.FCW)
    c.lit(0xe3fUL)
    c.op(0x83)
    c.lit(0x23fUL)
    c.op(0x52)
    c.with_index(0x0d, fail)
  } else if prior.mode < 1 + plan.arithmetic.to_int() {
    if @ir.x87_observation() {
      c.fp_reason(1)
    }
    c.value(@ir.FCW)
    c.lit(if plan.arithmetic { 0xf3fUL } else { 0x3fUL })
    c.op(0x83)
    c.lit(0x3fUL)
    c.op(0x52)
    if plan.arithmetic {
      if @ir.x87_observation() {
        c.with_index(0x0d, fail)
        c.raw(b"\x41\x00")
        c.fp_reason(2)
      }
      c.value(@ir.FSW)
      c.raw(b"\x42\x20\x83\x50\x72")
    }
    c.with_index(0x0d, fail)
  }
  let empty = plan.empty & prior.empty.lnot()
  // Only temporaries above the incoming TOP are known live without
  // reading their physical tags. Check every other source normally.
  let occupied = if c.cells is Some({ defer_tags: true, height, .. }) {
    plan.occupied & prior.occupied.lnot() & (0xffff << (height * 2))
  } else {
    plan.occupied & prior.occupied.lnot()
  }
  if c.float_facts is Some(_) && empty == 0 && occupied == 0 {
    return
  }
  if @ir.x87_observation() {
    c.fp_reason(3)
  }
  c.value(@ir.FTW)
  c.lit(65537UL)
  c.op(0x7e)
  c.value(@ir.FSW)
  c.raw(b"\x42\x0a\x88\x42\x0e\x83\x88")
  if occupied != 0 {
    c.tee(c.slot(FP_TEMP))
  }
  c.lit(empty.to_uint64())
  c.op(0x83)
  c.lit(empty.to_uint64())
  c.op(0x52)
  if occupied != 0 {
    c.value(FP_TEMP)
    c.value(FP_TEMP)
    c.raw(b"\x42\x01\x88\x83")
    c.lit(occupied.to_uint64())
    c.raw(b"\x83\x50\x45\x72")
  }
  c.with_index(0x0d, fail)
}

///|
/// Restore a normal number or either signed zero from its exact bits.
/// The input resides outside the destination and scratch slots.
fn Code::fp_expand(c : Code, slot : Int32, bits : Int32, double : Bool) -> Unit {
  c.fp_expand_bits(slot, bits, c.slot(FP_TEMP), double)
}

///|
/// Expand a normal binary32/64 or signed zero. Leave the absolute
/// encoding in the scratch local for the physical tag update.
fn Code::fp_expand_bits(
  c : Code,
  slot : Int32,
  bits : Int32,
  scratch : Int32,
  double : Bool,
) -> Unit {
  // The low word is the entire masked magnitude for binary32. Use it
  // as select's condition directly, preserving the sign separately.
  let nonzero = if double { b"\x50\x45\x1b" } else { b"\xa7\x1b" }
  c.get(bits)
  c.lit(if double { 0x7fffffffffffffffUL } else { 0x7fffffffUL })
  c.op(0x83)
  c.set(scratch)
  c.get(bits)
  c.lit(if double { 0x10000000000000UL } else { 0x800000UL })
  c.op(0x84)
  c.lit(if double { 11UL } else { 40UL })
  c.op(0x86)
  c.lit(0UL)
  c.get(scratch)
  c.raw(nonzero)
  c.set(slot)
  c.get(scratch)
  c.lit(if double { 52UL } else { 23UL })
  c.op(0x88)
  c.lit(if double { 15360UL } else { 16256UL })
  c.op(0x7c)
  c.lit(0UL)
  c.get(scratch)
  c.raw(nonzero)
  c.get(bits)
  c.lit(if double { 48UL } else { 16UL })
  c.op(0x88)
  c.lit(0x8000UL)
  c.raw(b"\x83\x84")
  c.set(slot + 1)
}

///|
/// Full-width consumers and every exit see the real 80-bit cells.
/// The logical mask rotates with ST, including registers that were
/// popped. No guest bit pattern doubles as a private sentinel.
fn Code::fp_materialize(c : Code) -> Unit {
  c.get(FP_PENDING)
  c.raw(b"\x50\x45\x04\x40")
  for i in 0..<8 {
    let slot = VALUE + @ir.ST + 2 * i
    c.get(FP_PENDING)
    c.lit(1UL << (i * 8))
    c.raw(b"\x83\x50\x45\x04\x40")
    c.get(slot)
    c.set(c.slot(FP_BITS))
    c.fp_expand(slot, c.slot(FP_BITS), false)
    c.op(0x0b)
  }
  c.lit(0UL)
  c.set(FP_PENDING)
  c.op(0x0b)
}

///|
/// The low significand local holds either a normal x87 significand or
/// a guarded binary32 or binary64 word. The tag and status reflect x87.
fn Code::fp_image(
  c : Code,
  i : Int32,
  id : Int32,
  live : Bool,
  double : Bool,
) -> Unit {
  let slot = VALUE + @ir.ST + c.cell(i) * 2
  if c.float_facts is Some(_) && (!double || c.wide_cells()) {
    c.value(FP_VALUE + id)
    c.set(slot)
    if live {
      c.fp_magnitude(id, double~)
      c.set(c.slot(FP_TEMP))
    }
  } else {
    c.fp_expand(slot, c.slot(FP_VALUE + id), double)
  }
  if live {
    c.fp_tag(i, c.slot(FP_TEMP))
  }
}

///|
fn Code::fp_tag(c : Code, i : Int32, magnitude : Int32) -> Unit {
  // All surviving writes are either normal (tag 0) or zero (tag 1).
  c.value(@ir.FSW)
  c.raw(b"\x42\x0a\x88")
  if i != 0 {
    c.lit((2 * i).to_uint64())
    c.op(0x7c)
  }
  c.raw(b"\x42\x0e\x83")
  c.set(c.slot(FP_BITS))
  c.value(@ir.FTW)
  c.lit(3UL)
  c.value(FP_BITS)
  c.raw(b"\x86\x42\x7f\x85\x83")
  c.get(magnitude)
  c.raw(b"\x50\xad")
  c.value(FP_BITS)
  c.raw(b"\x86\x84")
  c.set(VALUE + @ir.FTW)
}

///|
fn Code::fp_compare(
  c : Code,
  left : Int32,
  right : Int32,
  integer : Bool,
  double : Bool,
) -> Unit {
  fn condition(single_op : Int32, double_op : Int32) -> Unit {
    if double {
      c.value(FP_VALUE + left)
      c.op(0xbf)
      c.value(FP_VALUE + right)
      c.op(0xbf)
      c.op(double_op)
    } else {
      c.fp_number(left)
      c.fp_number(right)
      c.op(single_op)
    }
    c.op(0xad)
  }
  if integer {
    condition(0x5d, 0x63)
    c.set(VALUE + @ir.CF)
    condition(0x5b, 0x61)
    c.set(VALUE + @ir.ZF)
    for f in [@ir.PF, @ir.OF, @ir.SF, @ir.AF] {
      c.lit(0UL)
      c.set(VALUE + f)
    }
  } else {
    c.value(@ir.FSW)
    c.lit(0xb8ffUL)
    c.op(0x83)
    condition(0x5d, 0x63)
    c.raw(b"\x42\x08\x86\x84")
    condition(0x5b, 0x61)
    c.raw(b"\x42\x0e\x86\x84")
    c.set(VALUE + @ir.FSW)
  }
}

///|
/// Leave only the final rounding direction visible. All operands are
/// exact binary32 values. A product fits in 48 bits. Subtract the larger
/// addend first so a tiny nonzero term cannot disappear from the sum.
/// For division the residual is relative to the dividend. Multiplying
/// the residual by its sign reference tests a magnitude increase. The
/// exponent range of both products is safely inside binary64.
fn Code::fp_increment(
  c : Code,
  result : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
  precision~ : Bool = false,
) -> Unit {
  fn wide(id : Int32) -> Unit {
    c.fp_number(id)
    c.op(0xbb)
  }
  wide(result)
  match op {
    @fp.ADD | @fp.SUB => {
      if c.product is Some((id, _)) && (id == left || id == right) {
        // Both operands are finite. Comparing their absolute values is
        // equivalent to unsigned bit magnitudes, including both zeros.
        c.fp_number(left)
        c.op(0x8b)
        c.fp_number(right)
        c.raw(b"\x8b\x60")
      } else {
        c.fp_magnitude(left)
        c.fp_magnitude(right)
        c.op(0x5a)
      }
      c.raw(b"\x04\x7c")
      wide(result)
      wide(left)
      c.op(0xa1)
      wide(right)
      c.op(if op == @fp.ADD { 0xa1 } else { 0xa0 })
      c.op(0x05)
      wide(result)
      wide(right)
      c.op(if op == @fp.ADD { 0xa1 } else { 0xa0 })
      wide(left)
      c.raw(b"\xa1\x0b")
    }
    @fp.MUL => {
      wide(left)
      wide(right)
      c.raw(b"\xa2\xa1")
      wide(result)
    }
    _ => {
      wide(if op == @fp.DIV { right } else { result })
      c.op(0xa2)
      wide(left)
      c.op(0xa1)
      wide(if op == @fp.DIV { left } else { result })
    }
  }
  if precision {
    // Tier 0 can arrive with PE clear. The finite residual product
    // is positive on a magnitude increment and nonzero on either
    // inexact direction. Ignore the sign of an exact zero.
    c.raw(b"\xa2\xbd")
    c.tee(c.slot(FP_TEMP))
    c.raw(b"\x42\x00\x55\xad\x42\x09\x86")
    c.value(FP_TEMP)
    c.raw(b"\x42\x01\x86\x50\x45\xad\x42\x05\x86\x84")
  } else {
    c.raw(b"\xa2\x44\x00\x00\x00\x00\x00\x00\x00\x00\x64\xad\x42\x09\x86")
  }
}

///|
/// These constants are positive and strictly between two adjacent
/// representations at each precision. Select the upper one for RC=up
/// and also for RC=nearest when the nearest value rounded up.
fn Code::fp_constant_up(c : Code, nearest_up : Bool) -> Unit {
  c.value(@ir.FCW)
  if nearest_up {
    c.lit(0x400UL)
    c.raw(b"\x83\x50")
  } else {
    c.lit(0xc00UL)
    c.op(0x83)
    c.lit(0x800UL)
    c.op(0x51)
  }
  c.op(0xad)
}

///|
/// Evaluate the nearest store at compile time. None of the five
/// constants is a halfway case at either destination precision. The
/// one-bit RC adjustment of the extended significand cannot change
/// the lower destination word. FP_TEMP carries the increment to C1.
fn Code::fp_constant_bits(c : Code, k : Int32, fmt : Int32) -> Unit {
  let (sig, exp) = @ir.x87_constant(k)
  let desc = @fp.code(@fp.COPY, @fp.EXT, @fp.EXT, fmt)
  let (bits, meta) = @fp.apply(desc, sig, exp, sig, exp, 0x37fUL)
  let increment = (meta >> 25) & 1UL
  c.lit(bits - increment)
  c.fp_constant_up(increment != 0UL)
  c.tee(c.slot(FP_TEMP))
  c.op(0x7c)
}

///|
/// Physical tag rotation still uses the entry TOP. Form the logical
/// status at an arbitrary point before committing the final pop.
fn Code::fp_status_at(c : Code, height : Int32) -> Unit {
  c.value(@ir.FSW)
  c.lit(0xc7ffUL)
  c.op(0x83)
  c.value(@ir.FSW)
  c.lit((height & 7).to_uint64() << 11)
  c.op(0x7d)
  c.lit(0x3800UL)
  c.raw(b"\x83\x84")
}

///|
fn Code::fp_commit(
  c : Code,
  stage : @optimize.SingleStage,
  address : Int32?,
  double : Bool,
) -> Unit {
  let status = stage.status_exit
  if !(status is Test(_, _, _)) && !(double && status is Write(_, @fp.F32, _)) {
    c.value(@ir.FSW)
    c.lit(0xfdffUL)
    c.op(0x83)
    if !double && status is Rounded(result, op, left, right) {
      c.fp_increment(result, op, left, right)
      c.op(0x84)
    } else if stage.exit is Write(_, @fp.I16 | @fp.I32 | @fp.I64, id) {
      c.fp_integer_status(id)
    } else if stage.exit is WriteConstant(_, _, _) {
      c.lit(0x20UL)
      c.op(0x84)
      c.value(FP_TEMP)
      c.raw(b"\x42\x09\x86\x84")
    }
    c.set(VALUE + @ir.FSW)
  }
  if stage.exit is WriteConstant(_, _, k) {
    // The pop restores TOP and the original empty tag. FXSAVE still
    // exposes the loaded constant in the cell just below TOP.
    let (sig, exp) = @ir.x87_constant(k)
    let nearest_up = k != 1
    c.lit(if nearest_up { sig - 1UL } else { sig })
    c.fp_constant_up(nearest_up)
    c.op(0x7c)
    let slot = VALUE + @ir.ST + c.cell(7) * 2
    c.set(slot)
    c.lit(exp)
    c.set(slot + 1)
  }
  let transient = c.cells is Some({ defer_tags: true, .. })
  let mut pending = 0UL
  let mut filled = if stage.exit is WriteConstant(_, _, _) {
    1UL << (8 * c.cell(7))
  } else {
    0UL
  }
  for i, id in stage.slots {
    if id >= 0 {
      let live = (stage.vacant & (1 << (2 * i))) == 0
      c.fp_image(i, id, live && !transient, double)
      let bit = 1UL << (8 * c.cell(i))
      if double && !c.wide_cells() {
        filled = filled | bit
      } else {
        pending = pending | bit
      }
    }
  }
  let rotation = (stage.height & 7) * 8
  if c.cells is Some(homes) {
    if pending != 0UL || filled != 0UL || rotation != 0 {
      c.commit_cells(homes, stage.height, pending, filled)
    }
  } else if c.float_facts is Some(_) &&
    (pending != 0UL || filled != 0UL || rotation != 0) {
    // One bit per byte permits the same modulo-eight permutation as
    // the logical stack with a single i64.rotl for either direction.
    c.get(FP_PENDING)
    if filled != 0UL {
      c.lit(filled.lnot())
      c.op(0x83)
    }
    if pending != 0UL {
      c.lit(pending)
      c.op(0x84)
    }
    if rotation != 0 {
      c.lit(rotation.to_uint64())
      c.op(0x89)
    }
    c.set(FP_PENDING)
  }
  // A register written by FST may have had any tag on entry. Only a
  // cell proven empty on entry can skip the final empty tag write.
  let popped = stage.vacant & stage.empty.lnot()
  if !transient && popped != 0 {
    c.value(@ir.FTW)
    c.lit((3 * popped).to_uint64() * 65537UL)
    c.lit(16UL)
    c.value(@ir.FSW)
    c.raw(b"\x42\x0a\x88\x42\x0e\x83\x7d\x88")
    c.lit(65535UL)
    c.raw(b"\x83\x84")
    c.set(VALUE + @ir.FTW)
  }
  if (stage.height & 7) != 0 {
    // Update the physical tags before changing TOP. Include all empty
    // cells in the logical rotation just as an individual push would.
    if c.cells is None {
      let rotate = Array::makei(16, i => {
        (@ir.ST + i, @ir.ST + ((i - 2 * stage.height) & 15))
      })
      c.assign(rotate)
    }
    c.fp_status_at(stage.height)
    c.set(VALUE + @ir.FSW)
  }
  if address is Some(a) {
    c.value(a)
    c.set(VALUE + @ir.FDP)
  }
  c.address(stage.last.pc)
  c.set(VALUE + @ir.FIP)
  c.lit(stage.opcode.to_uint64())
  c.set(VALUE + @ir.FOP)
  c.address(stage.last.next)
  c.set(VALUE + @ir.PC)
  c.retire(stage.count)
}

///|
/// A store-free stage can read two structures in alternating order.
/// Prove both private PE32 spans before consuming either. Zero at
/// the first pointer selects the ordinary versioned scalar loads for
/// this entire stage, still interleaved with their numeric guards.
fn Code::fp_read_pairs(
  c : Code,
  values : Array[@optimize.SingleValue],
  first : Int32,
  limit : Int32,
  pointer : Int32,
  copies : RegionValues?,
) -> Map[Int32, (Int32, Int32, Int32)]? {
  guard c.stack_fields is Some(_) &&
    c.outline &&
    c.low_index() &&
    limit - first >= 4 else {
    return None
  }
  let ranges : Array[(Int32, Int32, Int32, UInt64)] = []
  let loads : Map[Int32, (Int32, Int32, Int32)] = Map([])
  let mut count = 0
  for i = first; i < limit; i = i + 1 {
    guard values[i] is Memory(s, a, fmt) else { continue }
    guard fmt == @fp.F32 && private_field(s.nodes, a) is Some((base, d)) else {
      return None
    }
    let mut group = -1
    for j, (reg, low, end, pc) in ranges {
      if reg == base {
        group = j
        ranges[j] = (
          reg,
          low.min(d),
          end.max(d + 4),
          if d < low {
            s.pc
          } else {
            pc
          },
        )
        break
      }
    }
    if group < 0 {
      guard ranges.length() < 2 else { return None }
      group = ranges.length()
      ranges.push((base, d, d + 4, s.pc))
    }
    loads[i] = (group, d, -1)
    count += 1
  }
  guard ranges.length() == 2 && count >= 4 else { return None }
  let mut reused = 0
  c.raw(b"\x02\x40\x02\x40")
  for i, (reg, low, high, pc) in ranges {
    let slot = c.slot(pointer + i)
    if copies is Some(state) && c.reuse_range(state, i, loads, values) {
      reused = reused | (1 << i)
    } else {
      if !c.reuse_address(copies, pc) {
        c.value(reg)
        if low != 0 {
          c.lit(low.to_int64().reinterpret_as_uint64())
          c.op(0x7c)
        }
        c.raw(b"\xa7\xad")
      }
      c.set(MOVE_ADDRESS)
      c.indexed_span(high - low, slot)
    }
    c.set(slot)
  }
  c.raw(b"\x0c\x01\x0b")
  c.lit(0UL)
  c.set(c.slot(pointer))
  c.op(0x0b)
  let leaders = [-1, -1]
  for i = first; i < limit; i = i + 1 {
    if loads.get(i) is Some((g, d, _)) {
      let mut saved = -1
      if copies is Some(state) &&
        values[i] is Memory(s, _, _) &&
        state.uses.get(s.pc) is Some(access) {
        if (reused & (1 << g)) != 0 {
          saved = access.slot
        } else if access.capture && access.proof is Unchanged {
          let extent = ranges[g].2 - ranges[g].1
          leaders[g] = c.save_range(
            state,
            pointer,
            g,
            extent,
            access.slot,
            leaders[g],
          )
        }
      }
      loads[i] = (pointer + g, d - ranges[g].1, saved)
    }
  }
  Some(loads)
}

///|
/// Each store ends one stage. Continue with locals alone on success.
/// The failure edge restores exactly the last completed stage, including
/// its FDP and popped images. An executable alias returns immediately.
fn Code::fp_expression(
  c : Code,
  plan : @optimize.SingleExpression,
  depth : Int32,
  steps : Array[@ir.Step],
  start : Int32,
  copies : RegionValues?,
  prune_stores : Bool,
  checks~ : FixedArray[@optimize.SingleCheck]? = None,
) -> (Int32, Int32) {
  // A preceding fragment's single-page proof describes its own IR
  // pointers. A split repair must validate both pages of each operand.
  c.single_page = None
  let double = plan.uses_binary64()
  let mut shared_reads = 0
  let mut dead = 0
  c.held = false
  c.vector_count = 0
  let last = plan.stages.length() - 1
  let saved = FP_VALUE + plan.values.length()
  let changed = saved + 1
  c.raw(b"\x02\x40\x02\x40")
  let repeat = c.cells is Some({ guard_once: true, .. })
  if repeat {
    // Only a previous successful trip through this expression can
    // have left pending cells. TOP, occupancy and FCW are invariant.
    c.raw(b"\x02\x40")
    c.get(FP_PENDING)
    c.raw(b"\x50\x45\x0d\x00")
  }
  c.fp_guard(plan.stages[last], plan.wide_arithmetic, repeat.to_int())
  if repeat {
    c.op(0x0b)
  }
  let rounded = if plan.wide_arithmetic &&
    plan.stages[last].status_exit is Rounded(id, _, _, _) {
    id
  } else {
    -1
  }
  // Keep the PC=64 bit and sticky PE in the same local. C1 is
  // needed at an arithmetic exit or a following EFLAGS comparison.
  let wide_state = if plan.wide_arithmetic {
    let flag = c.slot(changed + 1)
    c.value(@ir.FCW)
    c.lit(0x100UL)
    c.op(0x83)
    c.value(@ir.FSW)
    c.raw(b"\x42\x20\x83\x84")
    c.set(flag)
    Some(flag)
  } else {
    None
  }
  let pointer = changed + 1 + (wide_state is Some(_)).to_int()
  let window = if prune_stores {
    None
  } else {
    c.fp_window(plan, pointer, copies, double)
  }
  let staged = window is Some({ staged: true, .. })
  if window is Some(w) {
    shared_reads += w.saved_reads
    if w.staged {
      c.open_fp_arm(plan, w, checks, changed)
    }
  }
  let mut first = 0
  let mut memory = None
  for k, stage in plan.stages {
    let mut loaded = -1
    let mut arithmetic = false
    // Only an immediately preceding binary32 store may supply a
    // value. Each stage is free of writes before its terminal effect.
    let prior = if k > 0 &&
      !double &&
      plan.stages[k - 1].exit is Write(addr, @fp.F32, id) &&
      c.stack_word_offset(plan.stages[k - 1].last, addr) is Some(offset) {
      Some((offset, FP_VALUE + id))
    } else {
      None
    }
    let pairs = if window is Some(_) {
      None
    } else {
      c.fp_read_pairs(plan.values, first, stage.limit, pointer, copies)
    }
    for i = first; i < stage.limit; i = i + 1 {
      let v = plan.values[i]
      if @ir.x87_observation() {
        match v {
          Source(_) => c.fp_reason(4)
          Memory(_, _, fmt) =>
            c.fp_reason(
              match fmt {
                @fp.F32 => 5
                @fp.F64 => 6
                _ => 7
              },
            )
          Calculate(_, _, _) => c.fp_reason(8)
          _ => ()
        }
      }
      let pair = match pairs {
        Some(addresses) => addresses.get(i)
        None => None
      }
      if pair is Some((span, offset, cached)) && v is Memory(step, addr, _) {
        if !c.reuse_address(copies, step.pc) {
          c.fp_address(step, addr)
          c.save_address(copies, step.pc)
        }
        c.set(c.slot(FP_ADDRESS))
        c.pinned = false
        c.value(pointer)
        c.raw(b"\x50\x04\x40")
        // A two-base read group failed before any access. Check each
        // field against its own page before asking the shared adapter.
        // No store or forwarded value is part of this probe.
        c.move_call(FP_ADDRESS, 4, None, FP_VALUE + i, 1, indexed=false)
        c.op(0x05)
        if cached >= 0 {
          c.get(READ_COPY + cached)
        } else {
          c.scalar_load(span, offset, 4)
        }
        c.set(c.slot(FP_VALUE + i))
        c.op(0x0b)
        if copies is Some(state) &&
          state.uses.get(step.pc)
          is Some({ slot, capture: true, proof: Unchanged, }) {
          c.value(FP_VALUE + i)
          c.set(READ_COPY + slot)
        }
        loaded = i
      } else if window is None &&
        i > loaded &&
        c.short_access &&
        c.shared &&
        c.versioned &&
        v is Memory(step, id, _) &&
        @optimize.single_reads(plan.values, i, stage.limit) is Some(span) {
        shared_reads += span.loads.length() - 1
        loaded = c.fp_read_span(step, id, span, plan.values)
      }
      c.fp_result(
        i,
        v,
        i <= loaded,
        double,
        prior,
        window,
        checks,
        wide_state,
        final_round=i == rounded,
      )
      if v is Memory(_, _, _) {
        memory = Some(FP_ADDRESS)
      } else if v is Calculate(_, _, _) {
        arithmetic = true
      }
    }
    let overwritten = prune_stores &&
      c.outline &&
      c.low_index() &&
      c.stack_fields is Some(_) &&
      !c.batch &&
      !@ir.x87_observation() &&
      !double &&
      k < last &&
      plan.overwritten_word(k, (s, id) => c.stack_word_offset(s, id))
    if overwritten {
      dead += 1
    }
    first = stage.limit
    match stage.exit {
      WriteConstant(addr, fmt, k) => {
        c.fp_constant_bits(k, fmt)
        c.set(c.slot(FP_BITS))
        c.fp_memory(stage.last, addr, fmt, true, window~)
        memory = Some(FP_ADDRESS)
      }
      Write(addr, fmt, id) => {
        if fmt is (@fp.I16 | @fp.I32 | @fp.I64) {
          if @ir.x87_observation() {
            c.fp_reason(7)
          }
          let trunc = stage.last.x87 is Some((Store(_, _, true), _))
          c.fp_integer(id, fmt, trunc)
        } else if fmt == @fp.F32 && plan.wide_arithmetic {
          c.fp_wide_store(id)
        } else if fmt == @fp.F64 && !double {
          c.fp_number(id)
          c.raw(b"\xbb\xbd")
        } else {
          c.value(FP_VALUE + id)
        }
        c.set(c.slot(FP_BITS))
        c.fp_memory(stage.last, addr, fmt, true, overwritten~, window~)
        if plan.wide_arithmetic && fmt == @fp.F32 {
          c.fp_wide_status(id)
        }
        memory = Some(FP_ADDRESS)
      }
      Test(_, _, _) | Finish | Rounded(_, _, _, _) => ()
    }
    // A retry restores the last completed store. Intermediate PE
    // must only reach the frame once all guards of this stage pass.
    if arithmetic &&
      wide_state is Some(state) &&
      !(stage.status_exit is Rounded(_, _, _, _)) {
      c.value(@ir.FSW)
      c.get(state)
      c.raw(b"\x42\x20\x83\x84")
      c.set(VALUE + @ir.FSW)
    }
    if @ir.x87_observation() {
      let begin = if k == 0 { 0 } else { plan.stages[k - 1].count }
      for i in begin..<stage.count {
        if steps[start + i].x87 is Some(_) {
          c.fp_observe(steps[start + i], false)
        }
      }
    }
    if k != last {
      c.raw(b"\x02\x40")
      if !staged {
        c.value(FP_ADDRESS)
        c.set(c.slot(saved))
      }
      c.get(ALIAS)
      c.tee(c.slot(changed))
      c.raw(b"\x50\x45\x0d\x00")
    }
  }
  let final_stage = plan.stages[last]
  fn success(level : Int32) -> Unit {
    if final_stage.exit is Test(left, right, integer) {
      c.fp_compare(left, right, integer, double)
      if plan.status_before_pop {
        c.value(0)
        c.lit(0xffffffffffff0000UL)
        c.op(0x83)
        c.fp_status_at(final_stage.height + 1)
        c.op(0x84)
        c.set(VALUE)
      }
    }
    // Only the successful arm can reach the next expression. Keep
    // enough bits to restore every cell, including popped values.
    c.remember_float(final_stage, double)
    c.fp_commit(final_stage, memory, double)
    if rounded >= 0 && wide_state is Some(flags) {
      c.value(@ir.FSW)
      c.get(flags)
      c.lit(0x220UL)
      c.raw(b"\x83\x84")
      c.set(VALUE + @ir.FSW)
    }
    // A typed value is private to a single expression. Later expressions
    // reuse the physical local but have unrelated SSA numbers.
    if c.product is Some((id, slot)) && id >= 0 {
      c.product = Some((-1, slot))
    }
    if final_stage.exit is (Write(_, _, _) | WriteConstant(_, _, _)) {
      c.check_alias(level)
    }
  }
  if staged {
    c.close_fp_arm(plan.stages.length())
    c.op(0x0b) // end if, followed by the common recovery labels
  } else {
    success(depth + last + 2)
    c.with_index(0x0c, last + 1)
  }
  for i = last - 1; i >= 0; i = i - 1 {
    c.op(0x0b)
    if staged && plan.stages[i].exit is Write(addr, _, _) {
      // No GPR has changed on either failure arm. Rebuild the
      // preceding store's FDP only at the checkpoint that needs it.
      c.fp_address(plan.stages[i].last, addr)
      c.set(c.slot(saved))
    }
    c.fp_commit(plan.stages[i], Some(saved), double)
    c.value(changed)
    c.set(ALIAS)
    c.check_alias(depth + i + 2)
    if @ir.x87_observation() {
      c.fp_observe(steps[start + plan.stages[i].count], true)
    }
    c.replay(depth + i + 2, expression=true)
  }
  c.op(0x0b)
  if @ir.x87_observation() {
    c.fp_observe(steps[start], true)
  }
  c.replay(depth + 1, expression=true)
  c.op(0x0b)
  if staged {
    success(depth)
  }
  (shared_reads, dead)
}
