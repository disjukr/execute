// SPDX-License-Identifier: MIT

///|
/// A direct predecessor proves the block arguments at its branch.
/// An independent dispatch (including a guessed return) must check
/// precisely these bits before reaching the same specialized code.
pub(all) struct EntryFact {
  slot : Int32
  mask : UInt64
  expected : UInt64
}

///|
pub(all) struct Plan {
  parts : Array[Fragment]
  guards : Array[EntryFact]
}

///|
/// Track integer and flag arguments read before their first assignment.
/// Code addresses are relocations and never ordinary integer constants.
fn arguments(block : @cfg.Block) -> Array[Int32] {
  let seen = FixedArray::make(@ir.OF + 1, false)
  let args = []
  fn use_arg(id : Int32) -> Unit {
    if id <= @ir.OF && id != @ir.PC && !seen[id] {
      seen[id] = true
      args.push(id)
    }
  }
  for step in block.steps {
    step.each_input(use_arg)
    for (slot, _) in step.writes {
      if slot <= @ir.OF {
        seen[slot] = true
      }
    }
  }
  args
}

///|
/// Propagate only along executable, direct edges. Each previously
/// unknown entry starts with no facts. At a join, keep the intersection
/// of the known bits from every reachable predecessor. A changing
/// loop-carried argument widens immediately to avoid iterating a full
/// word one bit at a time. Other invariants remain available.
pub fn specialize(
  blocks : Array[@cfg.Block],
  grouped~ : Bool = false,
  group_reads~ : Bool = false,
  group_stores~ : Bool = false,
  reuse~ : (WorkerCache, Array[BlockFacts])? = None,
) -> Array[Plan] {
  let n = blocks.length()
  let labels = Map([])
  let args = match reuse {
    Some((_, facts)) => facts.map(f => f.arguments())
    None => blocks.map(arguments)
  }
  let pending = FixedArray::make(n, false)
  let visited = FixedArray::make(n, false)
  let incoming = FixedArray::makei(n, _ => FixedArray::make(@ir.SLOTS, any_bits))
  let plans : Array[Plan] = []
  // Select fault and store boundaries once, even if a loop changes the
  // incoming facts. The guided JIT must preserve the checked access
  // widths, store order and replay PCs chosen for the baseline.
  let groups = if grouped && reuse is Some((cache, facts)) {
    Some(facts.map(f => cache.baseline(f, group_reads~, group_stores~)))
  } else if grouped {
    Some(
      blocks.map(b => {
        baseline(
          b.steps,
          group_reads~,
          group_stores~,
          group_fields=b.successors.contains(b.pc),
        )
      }),
    )
  } else {
    None
  }
  let queue = []
  fn schedule(index : Int32) -> Unit {
    if !pending[index] {
      pending[index] = true
      queue.push(index)
    }
    visited[index] = true
  }
  for i, block in blocks {
    labels[block.pc] = i
    plans.push({ parts: [], guards: [], })
    if block.root {
      schedule(i)
    }
  }
  let mut pos = 0
  let mut missing = 0
  while true {
    if pos == queue.length() {
      // An arm removed by folding can still be an indirect destination.
      // Never let an unanalysed block jump into a specialized successor.
      while missing < n && visited[missing] {
        missing += 1
      }
      if missing == n {
        break
      }
      schedule(missing)
    }
    let i = queue[pos]
    pos += 1
    pending[i] = false
    let block = blocks[i]
    let state = incoming[i].copy()
    let guards = []
    for slot in args[i] {
      let b = state[slot]
      let mask = (b.must ^ b.may).lnot()
      if mask != 0UL {
        guards.push({ slot, mask, expected: b.must, })
      }
    }
    let parts = if groups is Some(all) {
      all[i].map(part => {
        let (folded, _) = fuse([part.step], 0, 1, state, None)
        { ..part, step: folded.step, single_page: folded.single_page, }
      })
    } else {
      analyze(block.steps, true, false, state)
    }
    plans[i] = { parts, guards, }
    let last = parts[parts.length() - 1].step
    let fixed = @cfg.fixed_target(last)
    for target in block.successors {
      guard labels.get(target) is Some(dst) else { continue }
      if blocks[dst].root {
        continue
      }
      // CALL puts its continuation into discovery, but a callee may
      // change every register before it returns there.
      let continuation = last.branches &&
        !last.stores.is_empty() &&
        target == last.next
      if !continuation && fixed is Some(pc) && target != pc {
        continue
      }
      let mut changed = !visited[dst]
      for slot in args[dst] {
        let old = incoming[dst][slot]
        let fact = if continuation { any_bits } else { state[slot] }
        let merged : Bits = if !visited[dst] {
          fact
        } else {
          { must: old.must & fact.must, may: old.may | fact.may, }
        }
        if old.must != merged.must || old.may != merged.may {
          incoming[dst][slot] = if visited[dst] && dst <= i {
            any_bits
          } else {
            merged
          }
          changed = true
        }
      }
      if changed {
        schedule(dst)
      }
    }
  }
  plans
}
