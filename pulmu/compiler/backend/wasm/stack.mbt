// SPDX-License-Identifier: MIT

///|
/// A single scalar consumer can build a short expression on the Wasm
/// operand stack. Mark all effects and shared values as local. The walk
/// also pins inputs that the emitter can expand at multiple use sites
/// (notably an address tested for alignment, range and page crossings).
fn stack_values(step : @ir.Step) -> FixedArray[Int32]? {
  let n = step.nodes.length()
  guard n >= 3 && n <= 256 else { return None }
  let uses = FixedArray::make(n, -1)
  fn use_value(id : Int32) -> Unit {
    if id >= @ir.SLOTS {
      let i = id - @ir.SLOTS
      uses[i] = if uses[i] == 0 { 1 } else { -1 }
    }
  }
  fn pin(id : Int32) -> Unit {
    if id >= @ir.SLOTS {
      uses[id - @ir.SLOTS] = -1
    }
  }
  for i, node in step.nodes {
    match node {
      Bin(_, _, _)
      | Bit(_, _)
      | SignExtend(_, _)
      | EvenParity(_)
      | Auxiliary(_, _, _)
      | Select(_, _, _) => {
        uses[i] = 0
        node.each_input(use_value)
      }
      TrapIf(_, _) | SkipIfZero(_, _) | Count(_, _) =>
        node.each_input(use_value)
      _ => node.each_input(pin)
    }
  }
  for store in step.stores {
    pin(store.address)
    use_value(store.value)
  }
  for (slot, id) in step.writes {
    // A cycle can test the PC and update several loop-carried values
    // before materializing flags on the exit path.
    if slot == @ir.PC {
      pin(id)
    } else {
      use_value(id)
    }
  }
  Some(uses)
}
