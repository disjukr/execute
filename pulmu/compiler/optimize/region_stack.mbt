// SPDX-License-Identifier: MIT

///|
/// Each word names the GPR version written by a dominating store.
/// Only the backend's existing stack-range proof
/// can supply an offset. All stores still execute in program order.
#derive(Eq)
priv struct WordSource {
  block : Int32
  reg : Int32
  version : Int32
  width : Int32
}

///|
pub(all) enum WordValue {
  WordRegister(Int32)
  WordCopy(Int32)
}

///|
pub(all) struct SavedWord {
  ptr : Int32
  offset : Int32
  value : WordValue
}

///|
pub(all) struct RegionStack {
  save : Array[Array[(Int32, Int32)]]
  read : Array[Array[SavedWord?]]
}

///|
pub const STACK_COPIES = 16

///|
/// A private region has already related every ESP displacement to
/// the original entry. Only one validated page may contain this
/// entire activation. Offset is relative to that page's bound range.
pub(all) struct StackSpan {
  step : @ir.Step
  offset : Int32
  checks : Int32
  forwarded : Int32
  reused : Int32
  removed : Int32
  flags : DeferredFlags?
}

///|
/// Fuse scalar moves and arithmetic between adjacent recovery points.
/// The block budget is paid up front, the lease forbids interference
/// and all stores stay invisible until the final register assignment.
/// The ordinary arm keeps every fault and intermediate guest PC.
fn RegionGraph::stack_span(
  self : RegionGraph,
  index : Int32,
  blocks : Array[@cfg.Block],
  address : (@ir.Step, Int32, Int32) -> Int32?,
  used : FixedArray[Bool],
) -> StackSpan? {
  let block = blocks[index]
  let steps = block.steps
  guard steps.length() >= 2 &&
    steps.length() <= 24 &&
    !block.successors.contains(block.pc) &&
    @cfg.fixed_target(steps[steps.length() - 1]) is Some(_) else {
    return None
  }
  // Require more than one check even after local SSA grouping.
  let mut checks = 0
  let body = self.code[index]
  for item in body {
    for effect in item.effects {
      match effect {
        Access(i) if item.step.nodes[i] is Check(_, _, _, _) => checks += 1
        Barrier | Event => return None
        _ => ()
      }
    }
  }
  guard checks >= 2 else { return None }
  // The scalar arm may have folded a flag input that no longer
  // resides in a local. Never reintroduce such an input here.
  for step in steps {
    let mut reads_flags = false
    step.each_input(id => if arithmetic_flag(id) { reads_flags = true })
    if reads_flags {
      return None
    }
  }
  guard record_block(steps, false, fields=true, stack=Some(address)) is Ok(plan) else {
    return None
  }
  let point = body[body.length() - 1].after
  let flags = delayed_flags(plan.step, point, used, covered=true)
  Some({
    step: plan.step,
    offset: plan.low.to_int(),
    checks,
    forwarded: plan.forwarded,
    reused: plan.reused,
    removed: plan.removed,
    flags,
  })
}

///|
fn word_store(
  step : @ir.Step,
  store : @ir.Store,
  address : (@ir.Step, Int32, Int32) -> Int32?,
) -> Int32? {
  guard store.address >= @ir.SLOTS &&
    step.nodes[store.address - @ir.SLOTS] is Check(a, size, false, true) &&
    store.offset >= 0 &&
    store.offset + store.bytes <= size &&
    address(step, a, size) is Some(offset) else {
    return None
  }
  Some(offset + store.offset)
}

///|
/// Meet reaching stores at a memory phi. An unseen backedge, a
/// synthetic root or a different definition on any arm discards
/// that fact. This also keeps values local to one loop iteration.
fn RegionGraph::stack_input(
  self : RegionGraph,
  version : Int32,
  stored : Map[Int32, Map[Int32, WordSource]],
) -> Map[Int32, WordSource] {
  if self.phis.get(version) is Some(phi) {
    guard phi.args is [first, ..] && stored.get(first) is Some(initial) else {
      return Map([])
    }
    let common = Map([])
    for at, source in initial {
      if phi.args.all(id => {
          stored.get(id) is Some(arm) && arm.get(at) == Some(source)
        }) {
        common[at] = source
      }
    }
    common
  } else {
    match stored.get(version) {
      Some(map) => map.copy()
      None => Map([])
    }
  }
}

///|
/// The proof is conditional on a still-live exclusive lease and
/// the physical range checked in the private entry prologue. A read
/// through a shared mapping always follows its original load path.
fn RegionGraph::stack_words(
  self : RegionGraph,
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  address : (@ir.Step, Int32, Int32) -> Int32?,
  qwords~ : Bool = false,
) -> RegionStack? {
  let save = Array::makei(blocks.length(), _ => [])
  let read : Array[Array[SavedWord?]] = self.code.map(body => {
    Array::make(body.length(), None)
  })
  let copies = Map([])
  let stored : Map[Int32, Map[Int32, WordSource]] = Map([])
  for block in self.order {
    if block == blocks.length() {
      continue
    }
    let body = self.code[block]
    let entry = body[0].before
    let facts = self.stack_input(entry.slots[@ir.SLOTS], stored)
    let cycle = blocks[block].successors.contains(blocks[block].pc)
    for part, item in body {
      let s = item.step
      if s.barrier ||
        s.event is Some(_) ||
        s.nodes.any(n => {
          n is (Assist(_, _, _, _, _, _, _) | CommitIf(_, _) | SkipIfZero(_, _))
        }) {
        facts.clear()
        continue
      }
      // A RET always loads and compares the guest's actual return
      // address. Keep multi-projection and grouped accesses intact.
      if !cycle &&
        (!s.branches || @cfg.fixed_target(s) is Some(_)) &&
        !parts[block][part].grouped_reads &&
        s.x87 is None &&
        s.stores.is_empty() {
        for i, node in s.nodes {
          guard node is Load(ptr, 0, width) &&
            (width == 4 || (width == 8 && qwords)) &&
            ptr == @ir.SLOTS + i - 1 &&
            ptr >= @ir.SLOTS &&
            s.nodes[i - 1] is Check(a, bytes, false, false) &&
            bytes == width &&
            address(s, a, bytes) is Some(offset) &&
            facts.get(offset) is Some(source) &&
            source.width == width else {
            continue
          }
          let value = if item.value(source.reg) == source.version {
            // Includes arguments produced in the caller before a PUSH.
            // An inlined callee can consume the same local directly.
            WordRegister(source.reg)
          } else if self.code[source.block][0].before.slots[source.reg] ==
            source.version {
            let key = (source.block, source.version)
            let copy = match copies.get(key) {
              Some(k) => k
              None if copies.length() < STACK_COPIES => {
                let k = copies.length()
                copies[key] = k
                save[source.block].push((source.reg, k))
                k
              }
              _ => continue
            }
            WordCopy(copy)
          } else {
            continue
          }
          read[block][part] = Some({ ptr, offset, value, })
          break
        }
      }
      for effect in item.effects {
        guard effect is Store(index) else { continue }
        let store = s.stores[index]
        guard word_store(s, store, address) is Some(at) else {
          // Includes arbitrary pointers and aliases through a second
          // virtual mapping. Never assume that different bases disjoin.
          facts.clear()
          continue
        }
        // A 4-byte store can overlap the last byte of an 8-byte save.
        // Retain independent neighboring saves of either width.
        let back = if qwords { 7 } else { 3 }
        for offset in (at - back)..<(at + store.bytes) {
          if facts.get(offset) is Some(saved) && offset + saved.width > at {
            facts.remove(offset)
          }
        }
        // The 32-bit lift masks a GPR before storing it. Peel exactly
        // that mask, since the receiving local will truncate again.
        let value = store.value
        let reg = if store.bytes == 4 &&
          value >= @ir.SLOTS &&
          s.nodes[value - @ir.SLOTS] is Bin(And, x, k) &&
          k >= @ir.SLOTS &&
          s.nodes[k - @ir.SLOTS] is Literal(0xffffffffUL) {
          x
        } else {
          value
        }
        if !cycle &&
          (store.bytes == 4 || (qwords && store.bytes == 8)) &&
          reg < @ir.PC {
          facts[at] = {
            block,
            reg,
            version: item.value(reg),
            width: store.bytes,
          }
        }
      }
    }
    stored[self.out[block][@ir.SLOTS]] = facts
  }
  if read.any(group => group.any(word => word is Some(_))) {
    Some({ save, read, })
  } else {
    None
  }
}
