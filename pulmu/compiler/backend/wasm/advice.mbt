// SPDX-License-Identifier: MIT

///|
/// One little-endian word per baseline block. Bits 0..11 identify
/// the page offset (version 1) or the root's index in a private
/// region request (version 2). Bits 12..19 hold the instruction count, 20..23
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
/// Advice can change which passes we retry, never their proofs.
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

///|
/// Per-instance Tier 1 counts never cross the guest ABI. Only a complete
/// block reaching its transfer gets a vote. For literal branches the
/// high word holds visits plus non-fallthrough transfers. An optional
/// RET counter instead records the surviving vote margin. Neither is proof.
fn Code::observe_transfer(
  c : Code,
  block : @cfg.Block,
  index : Int32,
  cycle : Bool,
  record_return : Bool,
  actual~ : UInt64? = None,
  vote~ : Int32? = None,
) -> Unit {
  fn transfer_pc() -> Unit {
    match actual {
      Some(pc) => c.address(pc)
      None => c.value(@ir.PC)
    }
  }
  let id = c.imported_globals() + index
  c.with_index(0x23, id)
  let fallthrough = block.steps[block.steps.length() - 1].next
  let branch = @cfg.two_targets(block) && block.successors.contains(fallthrough)
  if cycle {
    // Induction and array paths can commit many complete trips in
    // one pass. Every transfer but the last must be a self edge.
    c.get(ROUTE_FUEL)
    c.get(FUEL)
    c.op(0x7d)
    c.lit(block.steps.length().to_uint64())
    c.op(0x80)
    if branch {
      let back = block.pc != fallthrough
      c.lit(if back { 0x200000001UL } else { 0x100000001UL })
      c.op(0x7e)
      c.value(@ir.PC)
      c.address(fallthrough)
      c.op(if back { 0x51 } else { 0x52 })
      if vote is Some(saved) {
        c.with_index(0x22, saved)
      }
      c.raw(b"\xad\x42\x20\x86")
      c.op(if back { 0x7d } else { 0x7c })
    }
    c.get(FUEL)
    c.set(ROUTE_FUEL)
  } else if record_return {
    // Cancel pairs of unlike return addresses. With an empty high
    // word, the next completed RET starts a new candidate. A rare
    // exit cannot overwrite a strong candidate just before sampling.
    transfer_pc()
    c.with_index(0x23, id + 1)
    c.with_index(0x23, id)
    c.lit(0x100000000UL)
    c.raw(b"\x54\x1b")
    c.with_index(0x24, id + 1)
    c.lit(0x100000001UL)
    c.lit(0xffffffff00000001UL)
    c.with_index(0x23, id + 1)
    transfer_pc()
    c.raw(b"\x51\x1b")
  } else if branch && actual is Some(pc) {
    c.lit(if pc != fallthrough { 0x200000001UL } else { 0x100000001UL })
  } else if branch {
    c.lit(0x200000001UL)
    c.lit(0x100000001UL)
    c.value(@ir.PC)
    c.address(fallthrough)
    c.op(0x52)
    if vote is Some(saved) {
      c.with_index(0x22, saved)
    }
    c.op(0x1b)
  } else {
    c.lit(1UL)
  }
  c.op(0x7c)
  c.with_index(0x24, id)
}
