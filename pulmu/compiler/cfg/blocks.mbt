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
/// True when the PC is selected exclusively from these two literal
/// successors. An indirect call's continuation is not such a choice.
pub fn two_targets(block : Block) -> Bool {
  guard block.successors is [a, b] else { return false }
  let step = block.steps[block.steps.length() - 1]
  guard step.branches && step.event is None else { return false }
  for (slot, v) in step.writes {
    if slot == @ir.PC &&
      v >= @ir.SLOTS &&
      step.nodes[v - @ir.SLOTS] is Select(_, yes, no) {
      return literal(step, yes) == Some(a) && literal(step, no) == Some(b)
    }
  }
  false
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
  observed~ : Map[UInt64, Ref[Int32]]? = None,
  neighbor~ : ((UInt64) -> @ir.Image?)? = None,
  continuation~ : UInt64? = None,
  restore~ : ((@ir.Image, UInt64) -> Unit)? = None,
  close_function~ : Bool = false,
  installed~ : Map[UInt64, Bool] = Map([]),
) -> Array[Block] {
  let starts : Map[UInt64, Bool] = Map([])
  let work = []
  let windows = []
  let decoded : Map[UInt64, @ir.Step] = Map([])
  let sweep = entries.length() > 1 &&
    observed is Some(counts) &&
    counts.get(entries[0]) is Some({ val: 1, })
  // The fetch window may include the first 14 bytes of the next page
  // to finish decoding a split instruction. Only its own page can
  // validate an instruction starting there, including its next byte.
  fn can_enter(source : @ir.Image, pc : UInt64) -> Bool {
    source.contains(pc) && (!paged || pc - source.base < 4096UL)
  }
  fn enqueue(pc : UInt64) -> Unit {
    if starts.contains(pc) ||
      installed.contains(pc) ||
      (close_function && work.length() >= 128) {
      return
    }
    let window = if can_enter(image, pc) {
      image
    } else {
      guard neighbor is Some(fetch) && fetch(pc) is Some(other) else { return }
      other
    }
    starts[pc] = true
    work.push(pc)
    windows.push(window)
  }
  fn successors(source : @ir.Image, step : @ir.Step) -> Array[UInt64] {
    let edges = targets(step)
    // A group of independent targets may only have run once, before
    // recording any per-branch history. Try the caller we came from
    // for a RET. As with all recorded edges, this is a prediction.
    if sweep &&
      source.base == image.base &&
      continuation is Some(site) &&
      returns(step) {
      edges.push(site)
    }
    // A compiled caller exited to this newly warmed indirect callee,
    // which returned to the continuation. The stack and actual PC
    // remain authoritative if either edge changes again.
    if source.base != image.base &&
      continuation == Some(step.next) &&
      step.branches &&
      !step.stores.is_empty() &&
      fixed_target(step) is None &&
      (sweep || entries.length() == 1) &&
      !edges.contains(entries[0]) {
      edges.push(entries[0])
    }
    if follow &&
      observed is Some(_) &&
      step.branches &&
      source.destinations(step.pc) is Some((first, second)) {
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
    let source = windows[i]
    // Reuse only verified lifts. Walk the current roots, exclusions
    // and observed destinations even when all instructions survived.
    if restore is Some(seed) && source.known(pc) is None {
      seed(source, pc)
    }
    while can_enter(source, pc) && !installed.contains(pc) {
      if decoded.contains(pc) {
        enqueue(pc)
        break
      }
      if close_function && decoded.length() >= 1024 {
        break
      }
      let step = source.step(pc) catch { _ => break }
      decoded[pc] = step
      if step.branches {
        if follow {
          for dst in successors(source, step) {
            // On a synchronous baseline request only join destinations
            // already repeated by this interpreter. A cold edge returns
            // the architectural PC to the normal interpreter or link path.
            // A private CFG also closes unvisited conditional arms.
            // Keep unrelated functions out. The initial worklist
            // already includes the callee and continuation of any
            // call contained in the original body.
            if close_function && call(step) && dst != step.next {
              continue
            }
            if !close_function &&
              observed is Some(counts) &&
              dst - image.base < 4096UL &&
              !(counts.get(dst) is Some(n) && n.val >= 2) {
              continue
            }
            enqueue(dst)
          }
        }
        break
      }
      pc = step.next
      if follow && neighbor is Some(_) && pc - source.base >= 4096UL {
        enqueue(pc)
      }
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
        successors: successors(windows[index], steps[steps.length() - 1]),
      })
    }
  }
  if !close_function &&
    neighbor is Some(_) &&
    blocks.any(b => !can_enter(image, b.pc)) {
    keep_cycles(blocks, image.base)
  } else {
    blocks
  }
}

///|
/// Pay the extra dependency and epoch checks only for a round trip.
/// A call's continuation is a possible entry but not a taken edge.
fn keep_cycles(blocks : Array[Block], base : UInt64) -> Array[Block] {
  let incoming : Map[UInt64, Array[UInt64]] = Map([])
  let reaches = Map([])
  let work = []
  for block in blocks {
    if block.root {
      reaches[block.pc] = true
      work.push(block.pc)
    }
    let last = block.steps[block.steps.length() - 1]
    for to in block.successors {
      if !last.stores.is_empty() && to == last.next && last.branches {
        continue
      }
      if incoming.get(to) is Some(edges) {
        edges.push(block.pc)
      } else {
        incoming[to] = [block.pc]
      }
    }
  }
  for i = 0; i < work.length(); i = i + 1 {
    if incoming.get(work[i]) is Some(edges) {
      for from in edges {
        if !reaches.contains(from) {
          reaches[from] = true
          work.push(from)
        }
      }
    }
  }
  blocks.filter(b => b.pc - base < 4096UL || reaches.contains(b.pc))
}
