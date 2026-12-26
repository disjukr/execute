// SPDX-License-Identifier: MIT

///|
/// Fuse a run under one exception-mask guard. Reads keep their order.
/// Only the last instruction may store, so a failed translation before
/// commit can replay from the first instruction. Logical stack rotations,
/// physical tags, FIP, FDP and FOP become ordinary SSA assignments.
pub fn masked_x87(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  first : Int32,
) -> (Int32, @ir.Step)? {
  guard first >= 0 && first + 1 < parts.length() else { return None }
  let start = parts[first].start
  let mut end = start
  for i = first; i < parts.length() && i < first + 8; i = i + 1 {
    let part = parts[i]
    guard part.start == end && part.end == end + 1 else { break }
    let step = steps[end]
    guard !step.barrier &&
      !step.branches &&
      step.event is None &&
      step.writes is [(@ir.FIP, _), ..] &&
      !step.writes.any(w => w.0 == @ir.FCW) &&
      (i == first || step.pc == steps[end - 1].next) else {
      break
    }
    if step.nodes.any(n => {
        match n {
          SkipIfZero(_, _) => true
          TrapIf(_, reason) => reason != 21
          _ => false
        }
      }) {
      break
    }
    end += 1
    if !step.stores.is_empty() {
      break
    }
  }
  guard end - start >= 2 else { return None }
  let inputs = FixedArray::make(@ir.SLOTS, any_bits)
  inputs[@ir.FCW] = { must: 63UL, may: any_bits.may, }
  let (part, _) = fuse(steps, start, end, inputs, None)
  // A guard can remove a wait only if its pending bit is provably zero.
  guard !part.step.nodes.any(n => n is (TrapIf(_, _) | CommitIf(_, _))) else {
    return None
  }
  Some((first + end - start, part.step))
}
