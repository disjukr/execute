// SPDX-License-Identifier: MIT

///|
/// A full architectural write kills the entry definition. The lifter
/// explicitly merges the previous value for high/low byte and word
/// writes. A 32-bit write in long mode needs no such merge. Keep all
/// source reads before the simultaneous writes of one instruction.
fn call_use_def(block : @cfg.Block) -> (Int32, Int32) {
  let mut read = 0
  let mut changed = 0
  for step in block.steps {
    step.each_input(id => {
      if id >= 0 && id < @ir.PC {
        read = read | ((1 << id) & changed.lnot())
      }
    })
    for (slot, value) in step.writes {
      if slot < @ir.PC && value != slot {
        changed = changed | (1 << slot)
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
fn call_liveness(blocks : Array[@cfg.Block]) -> (Int32, Array[Int32]) {
  let n = blocks.length()
  let labels = Map([])
  let facts = blocks.map(call_use_def)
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
}

///|
fn CallSignature::new(incoming : Int32, outgoing : Int32) -> CallSignature {
  fn slots(mask : Int32) -> Array[Int32] {
    let ids = []
    for i in 0..<@ir.PC {
      if (mask & (1 << i)) != 0 {
        ids.push(i)
      }
    }
    ids
  }
  { inputs: slots(incoming), results: slots(outgoing), incoming, outgoing, }
}

///|
fn CallGroup::plan_values(group : CallGroup, body : Array[@cfg.Block]) -> Unit {
  let (read, exits) = call_liveness(body)
  let mut changed = 0
  for mask in exits {
    changed = changed | mask
  }
  let mut produced = 0
  let mut needed = 0
  let uses = []
  for b in group.prefix {
    produced = produced | call_use_def(b).1
  }
  for i, b in group.members {
    let (consumed, defined) = call_use_def(b)
    if (i & 1) == 0 {
      produced = produced | defined
    } else {
      needed = needed | consumed
      uses.push(consumed)
    }
  }
  // Values already resident in the frame have no caller store to
  // eliminate. Leave them there until an instruction actually needs them.
  group.signatures.push(CallSignature::new(read & produced, needed & changed))
  for consumed in uses {
    group.signatures.push(CallSignature::new(consumed & changed, 0))
  }
}

///|
fn CallGroup::signature(group : CallGroup, index : Int32) -> CallSignature {
  group.signatures[if index < 0 { 0 } else { 1 + index / 2 }]
}
