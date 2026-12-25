// SPDX-License-Identifier: MIT

///|
/// Version 1 of pulmu:advice. One little-endian word per baseline
/// block. This does not encode an entry, edge, permission or value.
/// Bits 0..11 are the offset, 12..19 the instruction count, 20..23
/// the saturating check count, 24..27 the mixed pass result, then
/// store, cycle, array refusal and a failure added by the registry.
fn summary_word(
  block : @cfg.Block,
  offset : Int32,
  mixed : Int32,
  cycle : Bool,
  rejected_array : Bool,
) -> Int32 {
  let mut checks = 0
  let mut write = false
  for step in block.steps {
    write = write || !step.stores.is_empty()
    for node in step.nodes {
      if node is Check(_, _, _, _) {
        checks += 1
      }
    }
  }
  offset |
  (block.steps.length() << 12) |
  (checks.min(15) << 20) |
  (mixed << 24) |
  (write.to_int() << 28) |
  (cycle.to_int() << 29) |
  (rejected_array.to_int() << 30)
}

///|
/// Even an invalid or stale hint can only suppress an optional pass.
/// Unknown codes, mismatched block boundaries and nonlocal records
/// are ignored. Rebuild every successful proof for this actual job.
fn matching_advice(block : @cfg.Block, input : Map[UInt64, Int32]?) -> Int32 {
  guard input is Some(rows) &&
    rows.get(block.pc) is Some(word) &&
    ((word >> 12) & 255) == block.steps.length() &&
    ((word >> 24) & 15) <= 8 else {
    return 0
  }
  word
}

///|
fn rejection_code(reason : @optimize.MixedSkip) -> Int32 {
  match reason {
    Shape => 2
    Barrier => 3
    Address => 4
    Extent => 5
    Access => 6
    Overlap => 7
    Effect => 8
  }
}
