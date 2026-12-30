// SPDX-License-Identifier: MIT

///|
/// A full architectural write kills the entry definition. The lifter
/// explicitly merges the previous value for high/low byte and word
/// writes. A 32-bit write in long mode needs no such merge. Keep all
/// source reads before the simultaneous writes of one instruction.
fn call_use_def(
  block : @cfg.Block,
  flags~ : Bool,
  bank~ : Int32,
) -> (Int32, Int32) {
  fn eligible(id : Int32) -> Bool {
    if bank == 0 {
      (id >= 0 && id < @ir.PC) || (flags && id >= @ir.CF && id <= @ir.OF)
    } else {
      id >= bank && id < bank + 32
    }
  }
  let mut read = 0
  let mut changed = 0
  for step in block.steps {
    step.each_input(id => {
      if eligible(id) {
        read = read | ((1 << (id - bank)) & changed.lnot())
      }
    })
    for (slot, value) in step.writes {
      if eligible(slot) && value != slot {
        changed = changed | (1 << (slot - bank))
      }
    }
  }
  (read, changed)
}

///|
/// Entry reads and any definitions on the paths to one decoded RET.
/// A path through a loop can both read and replace the same entry value.
priv struct CallExit {
  reads : Int32
  writes : Int32
}

///|
/// The complete set of clobbers includes paths that cannot reach a RET,
/// alternate commits and early exits. Only its complement may be kept
/// solely by the sender. The summary lives with the immutable code group.
priv struct CallSummary {
  inputs : Int32
  exits : Array[CallExit]
  preserved : Int32
}

///|
fn call_summary(
  blocks : Array[@cfg.Block],
  flags~ : Bool = false,
  bank~ : Int32 = 0,
) -> CallSummary {
  let n = blocks.length()
  let labels = Map([])
  let facts = blocks.map(b => call_use_def(b, flags~, bank~))
  let available = FixedArray::make(n, 0)
  let used = FixedArray::make(n, 0)
  let dirty = FixedArray::make(n, 0)
  let mut clobbers = 0
  for i, b in blocks {
    labels[b.pc] = i
    clobbers = clobbers | facts[i].1
    for step in b.steps {
      if step.barrier || step.event is Some(_) || @cfg.call(step) {
        // Do not infer preservation across another unproved call.
        clobbers = -1
      }
      for node in step.nodes {
        if node is CommitIf(_, writes) {
          for (slot, value) in writes {
            if slot != value && slot >= bank && slot < bank + 32 {
              clobbers = clobbers | (1 << (slot - bank))
            }
          }
        }
      }
    }
  }
  let edges = blocks.map(b => b.successors.filter_map(pc => labels.get(pc)))
  // Propagate possible entry definitions, reads of those definitions
  // and new definitions independently. Never intersect two RET arms.
  available[0] = -1
  let mut again = true
  while again {
    again = false
    for i, (read, defined) in facts {
      let reads = used[i] | (read & available[i])
      let writes = dirty[i] | defined
      let carry = available[i] & defined.lnot()
      for to in edges[i] {
        let next = available[to] | carry
        let seen = used[to] | reads
        let changes = dirty[to] | writes
        if available[to] != next || used[to] != seen || dirty[to] != changes {
          available[to] = next
          used[to] = seen
          dirty[to] = changes
          again = true
        }
      }
    }
  }
  let exits : Array[CallExit] = []
  let mut inputs = 0
  for i, (read, defined) in facts {
    let b = blocks[i]
    let reads = used[i] | (read & available[i])
    if @cfg.returns(b.steps[b.steps.length() - 1]) {
      exits.push({ reads, writes: dirty[i] | defined, })
    } else {
      // Include reads from paths that loop or exit before any RET.
      inputs = inputs | reads
    }
  }
  for arm in exits {
    inputs = inputs | arm.reads
  }
  { inputs, exits, preserved: clobbers.lnot(), }
}

///|
/// Use an ordered signature for each distinct body. A shared callee
/// returns the union required by its callers. Each continuation has its
/// own signature and the sender publishes any other results to the frame.
priv struct CallSignature {
  inputs : Array[Int32]
  results : Array[Int32]
  incoming : Int32
  outgoing : Int32
  args : Array[CallLane]
  returns : Array[CallLane]
  kept : Array[Int32]
  sources : Array[StackWrite]
  outputs : Array[StackWrite]
  mut word : StackRead?
  mut page : PageUse?
  calls : Array[PageSource]
  rets : Array[PageSource]
  mut delayed : ReturnedFlags?
  mut overwrite : Int32
  mut relay : CallRelay?
}

///|
fn CallSignature::new(incoming : Int32, outgoing : Int32) -> CallSignature {
  fn slots(mask : Int32) -> Array[Int32] {
    let ids = []
    for i in 0..<(@ir.OF + 1) {
      if (mask & (1 << i)) != 0 {
        ids.push(i)
      }
    }
    ids
  }
  {
    inputs: slots(incoming),
    results: slots(outgoing),
    incoming,
    outgoing,
    args: [],
    returns: [],
    kept: [],
    sources: [],
    outputs: [],
    word: None,
    page: None,
    calls: [],
    rets: [],
    delayed: None,
    overwrite: 0,
    relay: None,
  }
}

///|
fn CallGroup::value_flow(
  group : CallGroup,
  body : Array[@cfg.Block],
  bank : Int32,
) -> (Int32, Int32, Array[Int32], Int32) {
  let flags = group.mode >= 6
  let summary = call_summary(body, flags~, bank~)
  let mut changed = 0
  for arm in summary.exits {
    changed = changed | arm.writes
  }
  let mut produced = 0
  let mut needed = 0
  let uses = []
  for b in group.prefix {
    produced = produced | call_use_def(b, flags~, bank~).1
  }
  for i, b in group.members {
    let (consumed, defined) = call_use_def(b, flags~, bank~)
    if (i & 1) == 0 {
      produced = produced | defined
    } else {
      needed = needed | consumed
      uses.push(consumed)
    }
  }
  // Values already resident in the frame have no caller store to
  // eliminate. Leave them there until an instruction actually needs them.
  let mut kept = if group.mode >= 9 {
    produced & needed & summary.preserved
  } else {
    0
  }
  if bank == @ir.FCW {
    // Never treat half of an extended image as preserved. Control,
    // status and tags remain independent until edge construction.
    let mut pairs = kept & 7
    for i in 0..<8 {
      let pair = stack_pair(@ir.ST + 2 * i)
      if (kept & pair) == pair {
        pairs = pairs | pair
      }
    }
    kept = pairs
  }
  (
    summary.inputs & produced,
    needed & changed,
    uses.map(mask => mask & (changed | kept)),
    kept,
  )
}

///|
/// Keep a local in the sending function across the entire call.
/// The recipient can read it as an input but never needs to return it.
fn CallSignature::retain(
  sig : CallSignature,
  bank : Int32,
  mask : Int32,
) -> Unit {
  let mut rest = mask
  while rest != 0 {
    let bit = rest.ctz()
    sig.kept.push(bank + bit)
    rest = rest & (rest - 1)
  }
}

///|
fn CallGroup::plan_values(group : CallGroup, body : Array[@cfg.Block]) -> Unit {
  if group.chain {
    return group.plan_chain(body)
  }
  let (incoming, outgoing, uses, kept) = group.value_flow(body, 0)
  let pc = if group.mode >= 13 { 1 << @ir.PC } else { 0 }
  let leaf = CallSignature::new(incoming, outgoing | pc)
  leaf.retain(0, kept)
  group.signatures.push(leaf)
  for i, consumed in uses {
    let control = if pc != 0 && local_resume_pc(group.members[i * 2 + 1]) {
      pc
    } else {
      0
    }
    group.signatures.push(CallSignature::new(consumed | control, 0))
  }
  if group.mode >= 7 {
    group.plan_vectors(body)
  }
  if group.mode >= 8 {
    group.plan_stack(body)
  }
}

///|
fn CallGroup::signature(group : CallGroup, index : Int32) -> CallSignature {
  if index == 0 && group.chain {
    group.signatures[group.signatures.length() - 1]
  } else {
    group.signatures[if index < 0 { 0 } else { 1 + index / 2 }]
  }
}
