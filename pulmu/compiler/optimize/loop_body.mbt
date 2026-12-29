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
  forwarded : Int32
  eliminated : Int32
  count : Int32
}

///|
priv struct LoopMemory {
  reads : Map[Int32, LoopRead]
  stores : Array[LoopStore]
  mut forwarded : Int32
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
/// Rebuild a scalar dataflow graph from the region, using the
/// architectural slots only for header parameters. No intermediate
/// version is written to the frame. Speculation is restricted to a
/// pinned private mapping with no atomics or external effects.
pub fn loop_body(block : @cfg.Block) -> LoopBody? {
  guard block.successors.contains(block.pc) &&
    block.steps.any(s => s.nodes.any(n => n is FloatEval(_, _, _, _, _, _))) &&
    array_walk(block.steps, partial=true) is Some(walk) &&
    region_graph([{ ..block, root: true, }], [walk.parts], []) is Some(g) else {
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
  let mem : LoopMemory = { reads: Map([]), stores: [], forwarded: 0, }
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
        Check(a, _, false, _) => {
          access = Some(
            match walk.fields[index] {
              Some((i, d)) => LoopRead::Field(i, d - walk.spans[i].low)
              None => LoopRead::Indexed(input(a))
            },
          )
          zero
        }
        Load(_, 0, width) => {
          guard access is Some(source) && mem.read(v, source, width) is Some(id) else {
            return None
          }
          id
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
        TrapIf(cond, 19) => {
          guard input(cond) == zero else { return None }
          zero
        }
        n if pure_integer(n) || n is Lanes(_, _, _, _) =>
          v.fold(map_inputs(n, input))
        _ => return None
      }
      ids[part.first + j] = id
    }
    for store in s.stores {
      guard access is Some(Field(span, offset)) else { return None }
      mem.stores.push({
        span,
        offset,
        bytes: store.bytes,
        value: input(store.value),
      })
    }
    for (slot, from) in s.writes {
      let value = input(from)
      guard slot != @ir.MXCSR || value == @ir.MXCSR else { return None }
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
    nodes: v.nodes,
    reads: mem.reads,
    stores,
    writes,
    guards: floats.guards,
    forwarded: mem.forwarded,
    eliminated: mem.stores.length() - stores.length(),
    count: block.steps.length(),
  })
}
