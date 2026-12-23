// SPDX-License-Identifier: MIT

///|
/// A block ends at control flow, a requested entry, or an instruction
/// that cannot be lowered. A successor can be outside the snapshot.
pub(all) struct Block {
  pc : UInt64
  root : Bool
  steps : Array[@ir.Step]
  successors : Array[UInt64]
}

///|
fn literal(step : @ir.Step, value : Int32) -> UInt64? {
  if value >= @ir.SLOTS && step.nodes[value - @ir.SLOTS] is CodeAddress(pc) {
    Some(pc)
  } else {
    None
  }
}

///|
pub fn fixed_target(step : @ir.Step) -> UInt64? {
  if step.event is Some(_) {
    return None
  }
  if !step.branches {
    return Some(step.next)
  }
  for (slot, value) in step.writes {
    if slot == @ir.PC {
      return literal(step, value)
    }
  }
  None
}

///|
pub fn targets(step : @ir.Step) -> Array[UInt64] {
  if step.event is Some(_) {
    return []
  }
  if !step.branches {
    return [step.next]
  }
  let edges = []
  for (slot, v) in step.writes {
    if slot != @ir.PC {
      continue
    }
    if literal(step, v) is Some(pc) {
      edges.push(pc)
    } else if v >= @ir.SLOTS && step.nodes[v - @ir.SLOTS] is Select(_, yes, no) {
      for arm in [yes, no] {
        if literal(step, arm) is Some(pc) {
          edges.push(pc)
        }
      }
    }
  }
  // A call writes its return address. Include the continuation, but
  // never rely on guest code returning to this address.
  if step.stores.length() > 0 {
    edges.push(step.next)
  }
  edges
}

///|
/// Walk only from known entry points. A branch into the middle of a
/// previously decoded instruction starts an independent instruction stream.
pub fn discover(
  image : @ir.Image,
  entries : Array[UInt64],
  follow~ : Bool = true,
  paged~ : Bool = false,
  observed~ : Map[UInt64, Int32]? = None,
  installed~ : Map[UInt64, Bool] = Map([]),
) -> Array[Block] {
  let starts : Map[UInt64, Bool] = Map([])
  let work = []
  let decoded : Map[UInt64, @ir.Step] = Map([])
  // The fetch window may include the first 14 bytes of the next page
  // to finish decoding a split instruction. Only its own page can
  // validate an instruction starting there, including its next byte.
  fn can_enter(pc : UInt64) -> Bool {
    image.contains(pc) && (!paged || pc - image.base < 4096UL)
  }
  fn enqueue(pc : UInt64) -> Unit {
    if can_enter(pc) && !starts.contains(pc) && !installed.contains(pc) {
      starts[pc] = true
      work.push(pc)
    }
  }
  fn successors(step : @ir.Step) -> Array[UInt64] {
    let edges = targets(step)
    if follow &&
      observed is Some(_) &&
      step.branches &&
      image.destinations(step.pc) is Some((first, second)) {
      if !edges.contains(first) {
        edges.push(first)
      }
      if second != first && !edges.contains(second) {
        edges.push(second)
      }
    }
    edges
  }
  for pc in entries {
    enqueue(pc)
  }
  let roots = work.length()
  for i = 0; i < work.length(); i = i + 1 {
    let mut pc = work[i]
    while can_enter(pc) && !installed.contains(pc) {
      if decoded.contains(pc) {
        enqueue(pc)
        break
      }
      let step = image.step(pc) catch { _ => break }
      decoded[pc] = step
      if step.branches {
        if follow {
          for dst in successors(step) {
            // On a synchronous baseline request only join destinations
            // already repeated by this interpreter. A cold edge returns
            // the architectural PC to the normal interpreter or link path.
            if observed is Some(counts) && counts.get(dst).unwrap_or(0) < 2 {
              continue
            }
            enqueue(dst)
          }
        }
        break
      }
      pc = step.next
    }
  }
  let blocks = []
  for index, pc in work {
    let steps = []
    let mut addr = pc
    while decoded.get(addr) is Some(step) {
      steps.push(step)
      if step.branches || starts.contains(step.next) {
        break
      }
      addr = step.next
    }
    if steps.length() > 0 {
      blocks.push({
        pc,
        root: index < roots,
        steps,
        successors: successors(steps[steps.length() - 1]),
      })
    }
  }
  blocks
}
