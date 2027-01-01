// SPDX-License-Identifier: MIT

///|
/// All uses of one affine base in a single trip, including the
/// displacement of each checked operand in the original IR. A span
/// proves translation only. It never proves absence of aliasing.
pub(all) struct ArraySpan {
  terms : Array[(Int32, UInt64)]
  low : Int32
  high : Int32
  narrow : Bool
  stride : Int32
  rights : Int32
  pointer : Int32
}

///|
pub(all) struct ArrayWalk {
  parts : Array[Fragment]
  // At most one checked scalar operand per baseline fragment.
  // (span, displacement) is absent for dynamic addresses and pure work.
  fields : Array[(Int32, Int32)?]
  spans : Array[ArraySpan]
  distance : Int32
  partial : Bool
}

///|
/// Recover a field's displacement on the first trip and the byte
/// increment between trips in the address's own arithmetic domain.
fn array_field(
  steps : Array[@ir.Step],
  changes : FixedArray[(Int32, Int32)?],
  k : Int32,
  s : @ir.Step,
  address : Int32,
  once~ : Bool = false,
  displaced~ : Bool = false,
) -> (Array[(Int32, UInt64)], Bool, Int32, Int32)? {
  guard range_form(s, address) is Some(form) else { return None }
  let mask = if form.masked { 0xffffffffUL } else { 0xffffffffffffffffUL }
  let terms = []
  let mut bias = form.row.bias
  let mut stride = 0UL
  for reg, scale in form.row.terms {
    let factor = scale & mask
    if factor == 0UL {
      continue
    }
    terms.push((reg, factor))
    // A single trip only needs the prefix before this operand. A POP
    // can kill a base after its last use and several earlier stack
    // adjustments may all contribute to the same address.
    if once && changes[reg] is Some(_) {
      for j in 0..<k {
        let mut seen = false
        for (slot, id) in steps[j].writes {
          if slot == reg {
            // Register outputs of one step commit in parallel.
            guard !seen else { return None }
            seen = true
            guard form.advance(steps[j], reg, id) is Some(delta) else {
              return None
            }
            bias += factor * delta
          }
        }
      }
    } else if changes[reg] is Some((pos, id)) {
      guard pos >= 0 && form.advance(steps[pos], reg, id) is Some(delta) else {
        return None
      }
      let add = factor * delta
      if pos < k {
        bias += add
      }
      stride += add
    }
  }
  let advance = stride.to_int()
  // Keep the exclusive end of any operand representable as an Int32.
  // A masked address discards the sign extension at the page probe.
  let d = bias.to_int()
  guard (displaced || terms.length() >= 1) &&
    terms.length() <= 2 &&
    (if displaced { d <= 0x7fffffff - 16 } else { d >= -1024 && d <= 1024 }) &&
    advance >= -512 &&
    advance <= 512 &&
    (
      form.masked ||
      (
        advance.to_int64().reinterpret_as_uint64() == stride &&
        d.to_int64().reinterpret_as_uint64() == bias
      )
    ) else {
    return None
  }
  Some((terms, form.masked, d, advance))
}

///|
/// A single self edge has one latch. A contributing register must
/// either be invariant or be defined exactly once by adding a constant
/// to itself. A guard failure keeps the entire ordinary block available.
/// Tier 2 can keep ordinary indexed reads between certified accesses.
/// Limit the extra analysis to loops with frequent reusable fields.
pub fn array_walk(
  steps : Array[@ir.Step],
  partial~ : Bool = false,
) -> ArrayWalk? {
  walk_spans(steps, partial, false)
}

///|
/// Packed integer operations have neither a floating-point environment
/// nor an exceptional exit. Keep their two halves in the ordinary SSA graph.
fn packed_integer(n : @ir.Node) -> Bool {
  n
  is (Lanes(_, _, _, _)
  | Shuffle(_, _, _, _, _)
  | Swizzle(_, _, _)
  | PackedShift(_, _, _, _)
  | Narrow(_, _, _, _)
  | MoveMask(_, _, _))
}

///|
/// A single page check covers exactly two adjacent projections. No
/// other effect may intervene between the check and the transfer.
fn vector_field(s : @ir.Step, j : Int32, write : Bool) -> Bool {
  let ptr = @ir.SLOTS + j
  if write {
    guard s.stores is [low, high] else { return false }
    low.address == ptr &&
    low.offset == 0 &&
    low.bytes == 8 &&
    high.address == ptr &&
    high.offset == 8 &&
    high.bytes == 8 &&
    s.nodes[j + 1:].all(n => pure_integer(n) || packed_integer(n))
  } else {
    j + 2 < s.nodes.length() &&
    s.nodes[j + 1] is Load(a, 0, 8) &&
    a == ptr &&
    s.nodes[j + 2] is Load(b, 8, 8) &&
    b == ptr
  }
}

///|
/// The pointer-walk backend counts bytes and needs one common
/// absolute stride. A Region SSA loop advances each span separately
/// and bounds its inner loop by the shortest remaining trip count.
fn walk_spans(
  steps : Array[@ir.Step],
  partial : Bool,
  independent : Bool,
  private32~ : Bool = false,
  once~ : Bool = false,
  per_trip~ : Bool = false,
) -> ArrayWalk? {
  // Private PE32 probes also work for non-repeating copies. Distant
  // fields need separate spans, even for the same base register.
  // Even a single advancing operand can reuse its translation across
  // the full page. A value-dependent cursor needs multiple fields to
  // pay for probing again at the next header.
  guard steps.length() >= (if private32 && !once { 3 } else { 4 }) &&
    steps.length() <= (if partial { 192 } else if private32 { 80 } else { 20 }) &&
    (private32 || steps.any(s => !s.stores.is_empty())) else {
    return None
  }
  let changes : FixedArray[(Int32, Int32)?] = FixedArray::make(@ir.PC, None)
  let mut checks = 0
  for k, s in steps {
    guard !s.barrier &&
      s.x87 is None &&
      s.event is None &&
      s.stores.length() <= (if private32 { 2 } else { 1 }) &&
      (!s.branches || k == steps.length() - 1) else {
      return None
    }
    let scalar = private32 &&
      !once &&
      !per_trip &&
      s.writes.any(w => w.0 == @ir.MXCSR) &&
      s.nodes.any(n => n is FloatEval(_, _, _, _, _, _))
    for (reg, id) in s.writes {
      if private32 && reg == @ir.MXCSR && !scalar && s.binary_float4() is None {
        return None
      }
      if reg < @ir.PC {
        changes[reg] = if changes[reg] is None {
          Some((k, id))
        } else {
          Some((-1, -1))
        }
      }
    }
    for n in s.nodes {
      match n {
        Check(_, size, aligned, _) => {
          if private32 && aligned && size != 16 {
            return None
          }
          checks += 1
        }
        Load(_, _, _) => ()
        n if private32 && packed_integer(n) => ()
        FloatEval(_, _, _, _, _, _) | FloatMeta(_) | TrapIf(_, 19) if scalar =>
          ()
        Float4(_, _, _, _, _, _) | Float4Half(_, _) | TrapIf(_, 19) if private32 &&
          !once &&
          !per_trip &&
          s.binary_float4() is Some(_) => ()
        // The numeric evaluator operates on bits and MXCSR only.
        // A lane trap still exits at the original in-order instruction.
        // The private emitter accepts only the cases validated above.
        FloatEval(_, _, _, _, _, _)
        | FloatMeta(_)
        | FloatBinary(_, _, _, _)
        | Int32ToDouble(_, _)
        | Float4(_, _, _, _, _, _)
        | Float4Half(_, _)
        | Lanes(_, _, _, _)
        | TrapIf(_, 19) => if private32 { return None }
        _ => if !pure_integer(n) { return None }
      }
    }
  }
  // A one-shot transfer can have many more fields than a loop.
  // Its translations are used once, so it must save probes locally.
  let minimum = if per_trip { 2 } else if private32 && !once { 1 } else { 3 }
  let maximum = if partial {
    48
  } else if once {
    steps.length()
  } else if private32 {
    16
  } else {
    8
  }
  guard checks >= minimum && checks <= maximum else { return None }
  // Each part begins at its only faultable instruction. Share the
  // ordinary integer and SSE work between hits and misses.
  let parts = baseline(steps)
  // A load can choose the next record. Rebuild addresses in terms of
  // this trip's inputs, so e.g. a shift of an index before the first
  // load is visible to each subsequent field. With forwarding disabled
  // fuse preserves every check in order, even for dead loads. Use this
  // graph only for the proof. The original parts still define effects.
  let header = if per_trip {
    guard private32 && !once && !partial && steps.all(s => s.stores.is_empty()) else {
      return None
    }
    let (trip, _) = fuse(
      steps,
      0,
      steps.length(),
      FixedArray::make(@ir.SLOTS, any_bits),
      None,
    )
    let probes = trip.step.nodes.filter(n => n is Check(_, _, _, _))
    guard probes.length() == checks else { return None }
    Some((trip.step, probes))
  } else {
    None
  }
  let mut next = @ir.SLOTS
  for part in parts {
    next = next.max(@ir.SLOTS + part.step.nodes.length())
  }
  let spans : Array[ArraySpan] = []
  let fields = Array::make(parts.length(), None)
  let mut covered = 0
  let mut distance = 0
  for i, part in parts {
    let s = part.step
    let mut checked = false
    for j, node in s.nodes {
      guard node is Check(a, width, aligned, write) else {
        // Only a load from this exact check may consume its pointer.
        // A high half must belong to the same immediately preceding check.
        if private32 &&
          node is Load(ptr, offset, 8) &&
          offset is (0 | 8) &&
          ptr >= @ir.SLOTS &&
          ptr == @ir.SLOTS + j - 1 - offset / 8 &&
          s.nodes[ptr - @ir.SLOTS] is Check(_, 16, _, false) {
          continue
        }
        if node is Load(ptr, offset, bytes) &&
          (
            j == 0 ||
            ptr != @ir.SLOTS + j - 1 ||
            offset != 0 ||
            !(s.nodes[j - 1] is Check(_, n, false, _) && n == bytes)
          ) {
          return None
        }
        continue
      }
      guard !checked &&
        ((!aligned && width is (1 | 2 | 4 | 8)) || (private32 && width == 16)) &&
        write == !s.stores.is_empty() else {
        return None
      }
      checked = true
      let update = write && s.single_update()
      if width == 16 {
        guard vector_field(s, j, write) else { return None }
      } else if write {
        // Only a private, validated read/write page can replace the
        // ordinary locked read-modify-write. No barriers or traps.
        guard s.stores is [field] &&
          field.address == @ir.SLOTS + j &&
          field.bytes == width &&
          field.offset == 0 &&
          (if update {
            partial || private32
          } else {
            s.nodes[j + 1:].all(pure_integer)
          }) else {
          return None
        }
      } else {
        guard j + 1 < s.nodes.length() &&
          s.nodes[j + 1] is Load(ptr, 0, len) &&
          ptr == @ir.SLOTS + j &&
          len == width else {
          return None
        }
      }
      let proof = if header is Some((trip, probes)) {
        guard covered < checks &&
          probes[covered] is Check(addr, n, align, false) &&
          n == width &&
          align == aligned else {
          return None
        }
        // No address may depend on data loaded during this trip.
        // A zero stride forces a new set of probes at every back edge.
        array_field(
          steps,
          changes,
          0,
          trip,
          addr,
          once=true,
          displaced=private32,
        )
      } else {
        array_field(
          steps,
          changes,
          part.start,
          s,
          a,
          once~,
          displaced=private32,
        )
      }
      guard proof is Some((terms, narrow, d, advance)) else {
        // A varying index can depend on an earlier load or a store
        // through another mapping. Keep that access in program order.
        if partial && !write {
          continue
        }
        return None
      }
      if advance != 0 {
        guard independent || distance == 0 || distance == advance.abs() else {
          return None
        }
        distance = distance.max(advance.abs())
      }
      let rights = if update { 3 } else if write { 2 } else { 1 }
      let mut at = -1
      for index, span in spans {
        if span.narrow == narrow &&
          span.terms == terms &&
          (
            !private32 ||
            span.high.max(d + width).to_int64() - span.low.min(d).to_int64() <=
            4096L
          ) {
          at = index
          break
        }
      }
      if at < 0 {
        guard spans.length() < (if private32 { 5 } else { 3 }) else {
          return None
        }
        at = spans.length()
        spans.push({
          terms,
          low: d,
          high: d + width,
          narrow,
          stride: advance,
          rights,
          pointer: next + at,
        })
      } else {
        let old = spans[at]
        spans[at] = {
          ..old,
          low: old.low.min(d),
          high: old.high.max(d + width),
          rights: old.rights | rights,
        }
      }
      fields[i] = Some((at, d))
      covered += 1
    }
    guard checked || s.stores.is_empty() else { return None }
  }
  // A missed guard still pays for the preheader. Avoid a speculative
  // prefix for sparse fields or an entirely invariant set of bases.
  // A fixed-stride private PE32 walk can amortize even one probe per
  // field over multiple trips. A per-trip proof has to save a probe
  // within one iteration. Both must cover all accesses.
  // A straight-line block must save a probe relative to its scalar
  // path. Single-span records already have a cheaper specialized path.
  guard (once || distance > 0 || (per_trip && covered > spans.length())) &&
    ((private32 && !once) || (spans.length() >= 2 && spans.length() < covered)) &&
    (covered == checks || (covered >= 4 && 2 * covered >= checks)) else {
    return None
  }
  Some({ parts, fields, spans, distance, partial: covered != checks, })
}

///|
/// A capture or a tier transition may expose a public entry in the
/// middle of a straight-line loop. Keep each original suffix as a
/// label, but let the complete header run the proven array body. No
/// branch, callback or page transition may be hidden by the copy.
/// Count and check the full trip even on the header's first visit.
pub fn close_array_walks(
  blocks : Array[@cfg.Block],
) -> (Array[@cfg.Block], Map[Int32, ArrayWalk]) {
  close_trips(blocks, merged => {
    guard array_walk(merged.steps, partial=true) is Some(plan) && plan.partial else {
      return None
    }
    Some(plan)
  })
}

///|
/// Keep the public suffixes and their own assumptions intact. A
/// failed analysis must leave even the original header unchanged.
fn[T] close_trips(
  blocks : Array[@cfg.Block],
  select : (@cfg.Block) -> T?,
) -> (Array[@cfg.Block], Map[Int32, T]) {
  let walks : Map[Int32, T] = Map([])
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let mut result = blocks
  let mut extra = 0
  for tail in blocks {
    guard @cfg.two_targets(tail) else { continue }
    let limit = tail.steps[tail.steps.length() - 1].next
    for entry in tail.successors {
      guard entry < tail.pc &&
        limit > tail.pc &&
        limit - (entry & 0xfffffffffffff000UL) <= 4096UL &&
        labels.get(entry) is Some(index) &&
        !walks.contains(index) else {
        continue
      }
      let header = blocks[index]
      let mut b = header
      let mut length = header.steps.length()
      let chain = [b]
      while b.pc < tail.pc && chain.length() < 4 {
        let last = b.steps[b.steps.length() - 1]
        guard !last.branches &&
          b.successors is [next] &&
          next == last.next &&
          next > b.pc &&
          next <= tail.pc &&
          labels.get(next) is Some(n) else {
          break
        }
        b = blocks[n]
        length += b.steps.length()
        chain.push(b)
      }
      let cost = length - header.steps.length()
      guard b.pc == tail.pc && length <= 192 && extra + cost <= 192 else {
        continue
      }
      let steps = []
      for part in chain {
        for step in part.steps {
          steps.push(step)
        }
      }
      let merged = { ..header, steps, successors: tail.successors, }
      guard select(merged) is Some(plan) else { continue }
      if walks.is_empty() {
        result = blocks.copy()
      }
      extra += cost
      walks[index] = plan
      result[index] = merged
    }
  }
  (result, walks)
}
