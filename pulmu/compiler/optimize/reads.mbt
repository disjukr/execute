// SPDX-License-Identifier: MIT

///|
priv struct Read {
  base : Int32
  index : Int32
  scale : Int32
  displacement : UInt64
  masked : Bool
  width : Int32
  ptr : Int32
}

///|
/// Only the outer 32-bit address mask is interchangeable with taking
/// offsets inside a checked page. A 4 GiB wrap also crosses a page.
/// Keep narrower masks and the addition of segment bases intact.
fn before_address_mask(s : @ir.Step, id : Int32) -> Int32 {
  if id >= @ir.SLOTS &&
    s.nodes[id - @ir.SLOTS] is Bin(And, input, k) &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(0xffffffffUL) {
    input
  } else {
    id
  }
}

///|
/// Match the original full-width effective address. A truncated
/// address or segment addition must keep its own check.
fn address_terms(s : @ir.Step, a : Int32) -> (Int32, Int32, Int32, UInt64)? {
  if a < @ir.PC {
    return Some((a, -1, 0, 0UL))
  }
  guard a >= @ir.SLOTS && s.nodes[a - @ir.SLOTS] is Bin(Add, left, right) else {
    return None
  }
  if left >= @ir.SLOTS &&
    s.nodes[left - @ir.SLOTS] is Literal(d) &&
    right < @ir.PC {
    return Some((right, -1, 0, d))
  }
  let (index, scale) = if right < @ir.PC {
    (right, 0)
  } else if right >= @ir.SLOTS &&
    s.nodes[right - @ir.SLOTS] is Bin(Shl, reg, k) &&
    reg < @ir.PC &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(shift) &&
    shift <= 3UL {
    (reg, shift.to_int())
  } else {
    return None
  }
  if left < @ir.PC {
    return Some((left, index, scale, 0UL))
  }
  guard left >= @ir.SLOTS &&
    s.nodes[left - @ir.SLOTS] is Bin(Add, k, base) &&
    base < @ir.PC &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(d) else {
    return None
  }
  Some((base, index, scale, d))
}

///|
/// A template can have independent stack accesses. A multi-block
/// loop must use a single unchanged record for every memory operand.
/// Self loops have their own pointer cache and retry scheme.
pub fn record_span(
  blocks : Array[@cfg.Block],
  looping~ : Bool = false,
) -> (Int32, Int32)? {
  let mut reg = -1
  let mut extent = 0
  let mut stores = 0
  let mut fields = 0
  let mut dirty = 0
  for b in blocks {
    let last = b.steps[b.steps.length() - 1]
    let dynamic = @cfg.fixed_target(last) is None && !@cfg.two_targets(b)
    if looping {
      if dynamic || b.successors.contains(b.pc) {
        return None
      }
    } else if b.successors.any(pc => pc <= b.pc) ||
      (dynamic && !b.successors.is_empty()) {
      return None
    }
    for s in b.steps {
      if s.event is Some(_) || s.barrier {
        return None
      }
      for (dst, _) in s.writes {
        if dst < @ir.PC {
          dirty = dirty | (1 << dst)
        }
      }
      let mut checked = false
      for node in s.nodes {
        match node {
          Check(a, bytes, false, write) => {
            guard !checked else { return None }
            checked = true
            if !looping &&
              (
                a == @ir.SP ||
                (
                  a >= @ir.SLOTS &&
                  s.nodes[a - @ir.SLOTS] is Bin(Sub, @ir.SP, _)
                )
              ) {
              continue
            }
            guard address_terms(s, a) is Some((base, -1, _, d)) &&
              base != @ir.SP &&
              d <= 4096UL - bytes.to_uint64() &&
              (reg == -1 || base == reg) else {
              return None
            }
            reg = base
            extent = extent.max(d.to_int() + bytes)
            fields += 1
            if write {
              stores += 1
            }
          }
          // The template's RET still validates its stack operand
          // independently after publishing any bound record stores.
          TrapIf(_, 18) if !looping && @cfg.returns(s) => ()
          Check(_, _, _, _)
          | Assist(_, _, _, _, _, _, _)
          | FloatEval(_, _, _, _, _, _)
          | Float4(_, _, _, _, _, _)
          | SkipIfZero(_, _)
          | CommitIf(_, _)
          | TrapIf(_, _)
          | Quotient(_, _, _) => return None
          _ => ()
        }
      }
    }
  }
  let useful = if looping { stores > 0 && fields >= 3 } else { stores >= 2 }
  guard useful && (dirty & (1 << reg)) == 0 else { return None }
  Some((reg, extent))
}

///|
pub fn covered_field(
  s : @ir.Step,
  a : Int32,
  bytes : Int32,
  span : (Int32, Int32),
) -> Bool {
  address_terms(s, a) is Some((base, -1, _, d)) &&
  base == span.0 &&
  bytes <= span.1 &&
  d <= (span.1 - bytes).to_uint64()
}

///|
/// A single ordinary scalar read. Do not move a read across a trap
/// or conditional effect.
fn scalar_read(s : @ir.Step) -> Read? {
  guard !s.barrier && s.event is None && s.stores.is_empty() else {
    return None
  }
  let mut checked = None
  let mut loaded = false
  for i, node in s.nodes {
    match node {
      Check(a, width, false, false) => {
        let input = before_address_mask(s, a)
        guard checked is None &&
          width is (1 | 2 | 4 | 8) &&
          address_terms(s, input) is Some((base, index, scale, displacement)) else {
          return None
        }
        if input != a && (base != @ir.SP || index >= 0 || displacement != 0UL) {
          return None
        }
        checked = Some(Read::{
          base,
          index,
          scale,
          displacement,
          masked: input != a,
          width,
          ptr: @ir.SLOTS + i,
        })
      }
      Load(ptr, 0, width) => {
        guard !loaded && checked is Some(r) && r.ptr == ptr && r.width == width else {
          return None
        }
        loaded = true
      }
      // A final RET can guard its loaded target. A failed group
      // replays from the first load to report the original fault PC.
      TrapIf(_, 18) if loaded && @cfg.returns(s) => ()
      _ if pure_integer(node) => ()
      _ => return None
    }
  }
  if loaded {
    checked
  } else {
    None
  }
}

///|
/// Recognize stack adjustments at the addressing width of the group.
/// POP ESP and POP RSP replace the stack pointer and end the group.
fn advance(s : @ir.Step, first : Read) -> UInt64? {
  let mut distance = 0UL
  for (slot, value) in s.writes {
    if slot == first.index {
      return None
    }
    if slot != first.base {
      continue
    }
    let v = if first.masked { before_address_mask(s, value) } else { value }
    guard first.base == @ir.SP &&
      distance == 0UL &&
      v >= @ir.SLOTS &&
      s.nodes[v - @ir.SLOTS] is Bin(Add, reg, k) &&
      reg == first.base &&
      k >= @ir.SLOTS &&
      s.nodes[k - @ir.SLOTS] is Literal(n) &&
      n != 0UL else {
      return None
    }
    distance = n
  }
  Some(distance)
}

///|
/// A field group can include arithmetic that cannot fault, leave the
/// block or observe memory. Address inputs are checked separately.
fn between_fields(step : @ir.Step) -> Bool {
  !step.barrier &&
  !step.branches &&
  step.event is None &&
  step.stores.is_empty() &&
  step.nodes.all(pure_integer)
}

///|
/// Only the single-page baseline may combine nearby reads. Its
/// guard covers the entire interval before translating the first
/// address. If it crosses a page, replay from the first instruction.
fn covered_reads(
  steps : Array[@ir.Step],
  start : Int32,
  group_fields : Bool,
) -> (Array[Int32], Int32)? {
  guard scalar_read(steps[start]) is Some(first) else { return None }
  let mut offsets : Array[Int32]? = None
  let mut span = first.width.to_uint64()
  let mut displacement = 0UL
  for i = start + 1; i < steps.length(); i = i + 1 {
    let previous = steps[i - 1]
    guard !previous.branches && advance(previous, first) is Some(delta_base) else {
      break
    }
    if first.masked && delta_base == 0UL {
      break
    }
    displacement += delta_base
    // Integer work between loads needs no second snapshot. Its writes
    // still participate in SSA and in the address check above.
    let step = steps[i]
    guard scalar_read(step) is Some(next) else {
      if !first.masked && between_fields(step) {
        continue
      }
      break
    }
    guard next.base == first.base &&
      next.index == first.index &&
      next.masked == first.masked &&
      next.scale == first.scale else {
      break
    }
    let delta = displacement + next.displacement - first.displacement
    // A gap extends only the single-page proof. Keep the original
    // offset and width of every load.
    if (delta > span && !group_fields) ||
      !@bounds.contains(0UL, 4096UL, delta, next.width.to_uint64()) {
      break
    }
    span = span.max(delta + next.width.to_uint64())
    let list = match offsets {
      Some(list) => list
      None => []
    }
    // Index offsets by instruction. A pure step has no Load to rewrite.
    while list.length() < i - start {
      list.push(0)
    }
    list.push(delta.to_int())
    offsets = Some(list)
  }
  if first.masked && offsets is Some(tail) && tail.length() < 3 {
    return None
  }
  offsets.map(list => (list, span.to_int()))
}
