// SPDX-License-Identifier: MIT

///|
/// A read either uses a byte displacement from a certified span or
/// the full SSA address of an input-dependent access. All dynamic
/// accesses are reads. The backend must reject physical aliases with
/// writable spans before committing the trip.
pub(all) enum LoopRead {
  Field(Int32, Int32)
  Indexed(Int32)
}

///|
/// The address is an index into spans, not a virtual register.
pub(all) struct LoopStore {
  span : Int32
  offset : Int32
  bytes : Int32
  value : Int32
}

///|
/// A loop has a single commit point. Failure before it needs the
/// original header values, including the original memory and budget.
/// A successful trip supplies all backedge arguments simultaneously.
pub(all) struct LoopBody {
  spans : Array[ArraySpan]
  nodes : Array[@ir.Node]
  reads : Map[Int32, LoopRead]
  stores : Array[LoopStore]
  writes : Array[(Int32, Int32)]
  guards : Array[Int32]
  cells : Map[Int32, LoopCell]
  // Map a span to the low four displacement bits of any aligned
  // vector operand. They must agree throughout the window.
  aligned : Map[Int32, Int32]
  reused : Int32
  forwarded : Int32
  eliminated : Int32
  count : Int32
}

///|
priv struct LoopMemory {
  reads : Map[Int32, LoopRead]
  stores : Array[LoopStore]
  inputs : Map[Int32, (Int32, Int32)]
  mut reused : Int32
  mut forwarded : Int32
}

///|
/// An initial word is safe to project only if the original loop
/// already reads the whole word. Never add an access through a hole
/// or grow a field merely because another field is nearby.
pub(all) struct LoopCell {
  span : Int32
  bytes : Int32
  next : Int32?
}

///|
fn initial_words(walk : ArrayWalk) -> Map[Int32, (Int32, Int32)] {
  let result = Map([])
  for i, part in walk.parts {
    guard walk.fields[i] is Some((index, displacement)) else { continue }
    let span = walk.spans[index]
    let width = span.high - span.low
    if displacement == span.low &&
      part.step.nodes.any(n => n is Load(_, 0, bytes) && width == bytes) {
      result[index] = (width, -1)
    }
  }
  result
}

///|
/// Keep only complete, invariantly addressed words. A loop-carried
/// value must be the unique final store of its full span. Distinct
/// spans may still alias: the emitter proves disjointness at entry.
fn loop_cells(
  mem : LoopMemory,
  spans : Array[ArraySpan],
  stores : Array[LoopStore],
) -> Map[Int32, LoopCell] {
  let cells = Map([])
  for i, pair in mem.inputs {
    let (bytes, id) = pair
    if id < 0 || spans[i].stride != 0 {
      continue
    }
    let updates = stores.filter(s => s.span == i)
    let next = match updates {
      [] => None
      [s] if s.offset == 0 && s.bytes == bytes => Some(s.value)
      _ => continue
    }
    cells[id] = { span: i, bytes, next, }
  }
  cells
}

///|
/// Query the latest overlapping version. A covered little-endian
/// subword can be extracted from a wider store. A partial overlap
/// that needs a merge is left to the original, ordered lowering.
fn LoopMemory::read(
  self : LoopMemory,
  v : Values,
  source : LoopRead,
  width : Int32,
) -> Int32? {
  if source is Field(span, offset) {
    for i = self.stores.length() - 1; i >= 0; i = i - 1 {
      let s = self.stores[i]
      if s.span != span ||
        s.offset + s.bytes <= offset ||
        offset + width <= s.offset {
        continue
      }
      guard s.offset <= offset && offset + width <= s.offset + s.bytes else {
        return None
      }
      let shift = v.add(Literal(((offset - s.offset) * 8).to_uint64()))
      let bits = v.binary(Shr, s.value, shift)
      self.forwarded += 1
      return Some(v.binary(And, bits, v.add(Literal(@ir.mask(width * 8)))))
    }
    // Any overlapping store above already forwarded or rejected
    // the access. Only a read of the original bytes reaches here.
    if self.inputs.get(span) is Some((bytes, prior)) {
      let id = if prior < 0 {
        let id = v.add(Load(0, 0, bytes))
        self.inputs[span] = (bytes, id)
        self.reads[id] = Field(span, 0)
        id
      } else {
        self.reused += 1
        prior
      }
      if width == bytes {
        return Some(id)
      }
      let shift = v.add(Literal((offset * 8).to_uint64()))
      let bits = v.binary(Shr, id, shift)
      return Some(v.binary(And, bits, v.add(Literal(@ir.mask(width * 8)))))
    }
  }
  let address = match source {
    Indexed(id) => id
    Field(_, _) => 0
  }
  let id = v.add(Load(address, 0, width))
  self.reads[id] = source
  Some(id)
}

///|
/// Split labels do not require a second implementation of the loop.
/// Run the same proof once over the complete fallthrough chain.
pub fn close_loop_bodies(
  blocks : Array[@cfg.Block],
  fields~ : Bool = false,
  carry~ : Bool = false,
) -> (Array[@cfg.Block], Map[Int32, LoopBody]) {
  close_trips(blocks, merged => loop_body(merged, fields~, carry~))
}

///|
/// Rebuild a scalar dataflow graph from the region, using the
/// architectural slots only for header parameters. No intermediate
/// version is written to the frame. The emitter must certify a
/// private mapping or validate all data versions before commit.
pub fn loop_body(
  block : @cfg.Block,
  fields~ : Bool = false,
  carry~ : Bool = false,
) -> LoopBody? {
  guard block.successors.contains(block.pc) &&
    block.steps.any(s => s.nodes.any(n => n is FloatEval(_, _, _, _, _, _))) &&
    walk_spans(block.steps, true, true) is Some(walk) else {
    return None
  }
  form_body(block, walk, fields, carry)
}

///|
/// The private PE32 backend has no version snapshot. Prove that
/// every access is a fixed field, and check speculative arithmetic
/// before committing the first store or register for each trip.
pub fn private_body32(block : @cfg.Block) -> (LoopBody, Int32, Bool)? {
  let once = !block.successors.contains(block.pc)
  let candidate = match
    walk_spans(block.steps, false, true, private32=true, once~) {
    Some(plan) => Some(plan)
    // A read-only traversal can replace its index on every backedge.
    // Bound the extra SSA work and only admit complete single trips.
    None if !once &&
      block.steps.length() <= 24 &&
      block.steps.all(s => s.stores.is_empty()) =>
      walk_spans(block.steps, false, true, private32=true, per_trip=true)
    None => None
  }
  guard candidate is Some(walk) &&
    !walk.partial &&
    form_body(block, walk, false, false, private32=true) is Some(body) else {
    return None
  }
  // Each private trip loads its inputs anew and commits every store
  // before the backedge. Physical overlap between spans is harmless
  // if no load moved above a store to a different span within a trip.
  // Stores remain in order. Elimination covers only complete overwrites.
  let mut checks = 0
  let mut written = 0
  let mut ordered = true
  for i, field in walk.fields {
    guard field is Some((span, _)) else { continue }
    checks += 1
    let bit = 1 << span
    let s = walk.parts[i].step
    if (written & bit.lnot()) != 0 && s.nodes.any(n => n is Load(_, _, _)) {
      ordered = false
    }
    if !s.stores.is_empty() {
      written = written | bit
    }
  }
  Some((body, if once { checks - walk.spans.length() } else { 0 }, ordered))
}

///|
/// Estimate the inputs to the first address in a fragment. A store
/// can also read its data register before the check. Only the address
/// terms affect where to cut. The full proof uses the original steps.
fn section_bases(s : @ir.Step) -> Int32? {
  if s.branches {
    return None
  }
  for n in s.nodes {
    if n is Check(a, _, _, _) {
      guard range_form(s, a) is Some(form) else { return None }
      let mut mask = 0
      for reg, scale in form.row.terms {
        if scale != 0UL {
          mask = mask | (1 << reg)
        }
      }
      return Some(mask)
    }
  }
  None
}

///|
pub(all) struct PrivateSection {
  parts : Array[Fragment]
  first : Int32
  last : Int32
  plan : LoopBody
  saved : Int32
  ordered : Bool
}

///|
/// A prologue can load the source or destination pointer of a long
/// unrolled copy. Cut at a fragment boundary after its definition.
/// Only try the largest candidate, and keep the exact scalar fragments
/// for both sides of the section and any failed page or alias check.
pub fn private_section32(block : @cfg.Block) -> PrivateSection? {
  guard block.steps.length() >= 9 && block.steps.length() <= 80 else {
    return None
  }
  let mut checks = 0
  for s in block.steps {
    guard !s.barrier &&
      s.x87 is None &&
      s.event is None &&
      !(s.writes is [(@ir.FIP, _), ..]) else {
      return None
    }
    if s.nodes.any(n => n is Check(_, _, _, _)) {
      checks += 1
    }
  }
  guard checks >= 8 else { return None }
  let parts = baseline(block.steps)
  let mut first = 0
  let mut limit = 0
  let mut end = parts.length()
  let mut needed = 0
  for i = parts.length() - 1; i >= 0; i = i - 1 {
    let s = parts[i].step
    guard section_bases(s) is Some(bases) else {
      end = i
      needed = 0
      continue
    }
    if s.writes.any(w => w.0 < @ir.PC && (needed & (1 << w.0)) != 0) {
      end = i + 1
      needed = 0
    }
    needed = needed | bases
    if end - i > limit - first {
      first = i
      limit = end
    }
  }
  guard limit - first >= 8 else { return None }
  let lo = parts[first].start
  let last = limit - 1
  let hi = parts[last].end
  guard lo > 0 || hi < block.steps.length() else { return None }
  let steps = block.steps[lo:hi].to_owned()
  let section : @cfg.Block = {
    pc: steps[0].pc,
    root: true,
    steps,
    successors: [],
  }
  guard private_body32(section) is Some((plan, saved, ordered)) && saved >= 4 else {
    return None
  }
  Some({ parts, first, last, plan, saved, ordered, })
}

///|
fn form_body(
  block : @cfg.Block,
  walk : ArrayWalk,
  fields : Bool,
  carry : Bool,
  private32~ : Bool = false,
) -> LoopBody? {
  guard region_graph([{ ..block, root: true, }], [walk.parts], []) is Some(g) else {
    return None
  }
  let steps = g.code[0]
  let ids = FixedArray::make(g.count, -1)
  for slot in 0..<@ir.SLOTS {
    ids[steps[0].before.slots[slot]] = slot
  }
  let v : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let floats : LoopFloats = { ranges: Map([]), guards: [], }
  let mem : LoopMemory = {
    reads: Map([]),
    stores: [],
    forwarded: 0,
    reused: 0,
    inputs: if fields {
      initial_words(walk)
    } else {
      Map([])
    },
  }
  let aligned = Map([])
  let zero = v.add(Literal(0UL))
  let mut effects = steps[0].before.slots[@ir.SLOTS]
  for index, part in steps {
    guard !part.raw_inputs && part.before.slots[@ir.SLOTS] == effects else {
      return None
    }
    let s = part.step
    fn input(id : Int32) -> Int32 {
      ids[part.value(id)]
    }
    let mut access = None
    for j, node in s.nodes {
      let id = match node {
        Check(a, size, align, _) => {
          if align {
            guard size == 16 &&
              walk.fields[index] is Some((i, d)) &&
              (walk.spans[i].stride & 15) == 0 else {
              return None
            }
            let low = (d - walk.spans[i].low) & 15
            guard aligned.get(i).unwrap_or(low) == low else { return None }
            aligned[i] = low
          }
          access = Some(
            match walk.fields[index] {
              Some((i, d)) => LoopRead::Field(i, d - walk.spans[i].low)
              None => LoopRead::Indexed(input(a))
            },
          )
          zero
        }
        Load(_, off, width) => {
          let source = match access {
            Some(Field(i, d)) => LoopRead::Field(i, d + off)
            Some(Indexed(a)) if off == 0 => LoopRead::Indexed(a)
            _ => return None
          }
          guard mem.read(v, source, width) is Some(id) else { return None }
          id
        }
        FloatEval(code, a, hi, b, bh, ctrl) if private32 => {
          guard input(ctrl) == @ir.MXCSR &&
            input(hi) == zero &&
            input(bh) == zero &&
            (
              @ir.sse_arithmetic(code) ||
              @ir.sse_integer(code) ||
              code == @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true)
            ) else {
            return None
          }
          v.add(FloatEval(code, input(a), zero, input(b), zero, @ir.MXCSR))
        }
        FloatEval(code, a, hi, b, bh, ctrl) => {
          guard input(ctrl) == @ir.MXCSR &&
            input(hi) == zero &&
            input(bh) == zero &&
            floats.lower(v, code, input(a), input(b)) is Some(result) else {
            return None
          }
          result
        }
        // Only SSE metadata is admitted. A newly set precision flag
        // would leave the masked, sticky entry state unchanged.
        FloatMeta(a) => {
          guard a >= @ir.SLOTS &&
            s.nodes[a - @ir.SLOTS] is FloatEval(_, _, _, _, _, _) else {
            return None
          }
          zero
        }
        Float4(_, _, _, _, _, _) | Float4Half(_, _) if private32 =>
          v.add(map_inputs(node, input))
        // Every private lane rejects exceptional inputs or results
        // before committing. PE is either masked or proved absent.
        TrapIf(_, 19) if private32 => zero
        TrapIf(cond, 19) => {
          guard input(cond) == zero else { return None }
          zero
        }
        n if pure_integer(n) || packed_integer(n) =>
          v.fold(map_inputs(n, input))
        _ => return None
      }
      ids[part.first + j] = id
    }
    for store in s.stores {
      guard access is Some(Field(span, offset)) else { return None }
      mem.stores.push({
        span,
        offset: offset + store.offset,
        bytes: store.bytes,
        value: input(store.value),
      })
    }
    for (slot, from) in s.writes {
      let value = input(from)
      guard private32 || slot != @ir.MXCSR || value == @ir.MXCSR else {
        return None
      }
      ids[part.after.slots[slot]] = value
    }
    effects = part.after.slots[@ir.SLOTS]
  }
  let writes = []
  for slot in 0..<@ir.SLOTS {
    let id = ids[g.out[0][slot]]
    guard id >= 0 else { return None }
    if slot != id {
      writes.push((slot, id))
    }
  }
  // Unobserved stores can disappear only when a later store fully
  // overwrites them. Loads already consume their reaching definition.
  let stores = []
  for i, store in mem.stores {
    let mut covered = false
    for j in (i + 1)..<mem.stores.length() {
      let next = mem.stores[j]
      if next.span == store.span &&
        next.offset <= store.offset &&
        store.offset + store.bytes <= next.offset + next.bytes {
        covered = true
        break
      }
    }
    if !covered {
      stores.push(store)
    }
  }
  Some({
    spans: walk.spans,
    aligned,
    nodes: v.nodes,
    reads: mem.reads,
    stores,
    writes,
    guards: floats.guards,
    cells: if carry {
      loop_cells(mem, walk.spans, stores)
    } else {
      Map([])
    },
    reused: mem.reused,
    forwarded: mem.forwarded,
    eliminated: mem.stores.length() - stores.length(),
    count: block.steps.length(),
  })
}
