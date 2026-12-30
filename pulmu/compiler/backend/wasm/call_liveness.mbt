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
/// Compute the entry values reaching a use and the changes reaching
/// each decoded RET. A join can carry both a fresh definition and an
/// incoming value. In particular a loop's second trip must never kill
/// a use on its first trip. Faults and budget exits are handled by the
/// private epilogue, independently of this normal-edge analysis.
fn call_liveness(
  blocks : Array[@cfg.Block],
  flags~ : Bool = false,
  bank~ : Int32 = 0,
) -> (Int32, Array[Int32]) {
  let n = blocks.length()
  let labels = Map([])
  let facts = blocks.map(b => call_use_def(b, flags~, bank~))
  let live = FixedArray::make(n, 0)
  let dirty = FixedArray::make(n, 0)
  let exits = []
  for i, b in blocks {
    labels[b.pc] = i
    if @cfg.returns(b.steps[b.steps.length() - 1]) {
      exits.push(i)
    }
  }
  let edges : Array[Array[Int32]] = blocks.map(b => {
    b.successors.filter_map(pc => labels.get(pc))
  })
  let mut again = true
  while again {
    again = false
    for i, (read, defined) in facts {
      let mut inputs = read
      let outputs = dirty[i] | defined
      for to in edges[i] {
        inputs = inputs | (live[to] & defined.lnot())
        let next = dirty[to] | outputs
        if dirty[to] != next {
          dirty[to] = next
          again = true
        }
      }
      if inputs != live[i] {
        live[i] = inputs
        again = true
      }
    }
  }
  (live[0], exits.map(i => dirty[i] | facts[i].1))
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
  mut delayed : ReturnedFlags?
  mut overwrite : Int32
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
    delayed: None,
    overwrite: 0,
  }
}

///|
fn CallGroup::value_flow(
  group : CallGroup,
  body : Array[@cfg.Block],
  bank : Int32,
) -> (Int32, Int32, Array[Int32]) {
  let flags = group.mode >= 6
  let (read, exits) = call_liveness(body, flags~, bank~)
  let mut changed = 0
  for mask in exits {
    changed = changed | mask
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
  (read & produced, needed & changed, uses.map(mask => mask & changed))
}

///|
fn CallGroup::plan_values(group : CallGroup, body : Array[@cfg.Block]) -> Unit {
  let (incoming, outgoing, uses) = group.value_flow(body, 0)
  group.signatures.push(CallSignature::new(incoming, outgoing))
  for consumed in uses {
    group.signatures.push(CallSignature::new(consumed, 0))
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
  group.signatures[if index < 0 { 0 } else { 1 + index / 2 }]
}
