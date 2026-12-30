// SPDX-License-Identifier: MIT

///|
/// The guest frame stores pairs in logical ST order. The status
/// register holds TOP and exception flags, and the tag word still
/// uses physical numbering. Treat a raw pair as one live value. Never
/// use the payload or the empty tag as a shortcut for precision.
fn stack_pair(slot : Int32) -> Int32 {
  if slot < @ir.ST || slot >= @ir.ST + 16 {
    return 0
  }
  3 << (@ir.ST - @ir.FCW + ((slot - @ir.ST) & -2))
}

///|
/// Walk backwards across the simultaneous ST rotations emitted for
/// pushes, pops and swaps. An untouched cell moved by a rotation
/// needs an argument only when a later instruction consumes it.
/// Other cells retain their ordinary frame homes on every exit.
fn stack_needed(block : @cfg.Block, after : Int32) -> Int32 {
  let mut live = after
  for i = block.steps.length() - 1; i >= 0; i = i - 1 {
    let s = block.steps[i]
    let mut used = 0
    let mut written = 0
    fn use_slot(slot : Int32) -> Unit {
      used = used | stack_pair(slot)
    }
    for node in s.nodes {
      node.each_input(use_slot)
    }
    for store in s.stores {
      use_slot(store.address)
      use_slot(store.value)
    }
    for (slot, value) in s.writes {
      let pair = stack_pair(slot)
      if pair == 0 || (live & pair) != 0 {
        use_slot(value)
      }
      if slot != value && pair != 0 {
        written = written | (1 << (slot - @ir.FCW))
      }
    }
    live = (live & written.lnot()) | used
  }
  live
}

///|
fn stack_inputs(blocks : Array[@cfg.Block]) -> Int32 {
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let edges = blocks.map(b => b.successors.filter_map(pc => labels.get(pc)))
  let inputs = FixedArray::make(blocks.length(), 0)
  let mut changed = true
  while changed {
    changed = false
    for i = blocks.length() - 1; i >= 0; i = i - 1 {
      let mut mask = 0
      for j in edges[i] {
        mask = mask | inputs[j]
      }
      let next = stack_needed(blocks[i], mask)
      if inputs[i] != next {
        changed = true
        inputs[i] = next
      }
    }
  }
  inputs[0]
}

///|
/// FSW and FTW move together when both are live. FCW is the source
/// of rounding, precision and mask controls. Preserve the complete
/// integer images across this boundary, including exceptional and
/// noncanonical 80-bit values. The callee's existing arithmetic guards
/// still decide whether to use a narrowed representation internally.
fn transfer_stack(dest : Array[CallLane], mask : Int32) -> Unit {
  if (mask & 1) != 0 {
    dest.push({ slot: @ir.FCW, kind: 0x7e, })
  }
  if (mask & 6) == 6 {
    dest.push({ slot: @ir.FSW, kind: 0x7b, })
  } else if (mask & 6) != 0 {
    dest.push({
      slot: if (mask & 2) != 0 {
        @ir.FSW
      } else {
        @ir.FTW
      },
      kind: 0x7e,
    })
  }
  for i in 0..<8 {
    let slot = @ir.ST + 2 * i
    if (mask & stack_pair(slot)) != 0 {
      dest.push({ slot, kind: 0x7b, })
    }
  }
}

///|
fn CallGroup::plan_stack(group : CallGroup, blocks : Array[@cfg.Block]) -> Unit {
  let (incoming, outgoing, uses, kept) = group.value_flow(blocks, @ir.FCW)
  let stack = (0xffff << (@ir.ST - @ir.FCW)) | 7
  guard ((incoming | outgoing | kept) & stack) != 0 else { return }
  let leaf = group.signature(-1)
  transfer_stack(leaf.args, incoming & (stack_inputs(blocks) | 7))
  let mut results = 0
  for i, mask in uses {
    let slots = mask & (stack_needed(group.members[2 * i + 1], 0) | 7)
    transfer_stack(group.signatures[i + 1].args, slots)
    results = results | slots
  }
  leaf.retain(@ir.FCW, results & kept)
  transfer_stack(leaf.returns, results & outgoing)
}
