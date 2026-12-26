// SPDX-License-Identifier: MIT

///|
pub(all) struct Unrolled {
  step : @ir.Step
  factor : Int32
  count : Int32
  removed : Int32
}

///|
pub(all) enum UnrollSkip {
  Size
  Effect
  Counter
}

///|
/// Fuse a bounded prefix of a register-only countdown. The backedges
/// are guaranteed by the counter check in the preheader. Leave the last
/// trip to the original loop, which must overwrite every omitted result
/// before it can be read, exit, fault or run out of budget.
pub fn Countdown::unroll(
  self : Countdown,
  trips : Int32,
) -> Result[Unrolled, UnrollSkip] {
  let b = self.block
  let size = b.steps.length()
  guard size >= 3 && size <= 12 else { return Err(Size) }
  let written = FixedArray::make(@ir.SLOTS, false)
  let live = FixedArray::make(@ir.SLOTS, false)
  let mut nodes = 0
  for i, s in b.steps {
    guard s.event is None &&
      !s.barrier &&
      s.stores.is_empty() &&
      s.branches == (i + 1 == size) &&
      (i + 1 == size || s.next == b.steps[i + 1].pc) &&
      s.nodes.all(n => pure_integer(n) || n is (Count(_, _) | ByteSwap(_))) else {
      return Err(Effect)
    }
    nodes += s.nodes.length()
    s.each_input(id => if id < @ir.SLOTS && !written[id] { live[id] = true })
    for (slot, _) in s.writes {
      if slot == self.counter && i != size - 2 {
        return Err(Counter)
      }
      written[slot] = true
    }
  }
  let factor = if trips >= 16 && nodes <= 96 { 4 } else { 2 }
  guard nodes * factor <= 384 else { return Err(Size) }
  let steps = Array::makei(size * factor, i => b.steps[i % size])
  let (body, _) = fuse(
    steps,
    0,
    steps.length(),
    FixedArray::make(@ir.SLOTS, any_bits),
    None,
  )
  // The scalar tail has at least one full trip. No exit-only flags
  // or PC assignment can be observed between the unrolled iterations.
  let writes = body.step.writes.filter(w => live[w.0])
  let step = compact({ ..body.step, writes, }, None, [], None)
  Ok({
    step,
    factor,
    count: size,
    removed: body.step.writes.length() - writes.length(),
  })
}
