// SPDX-License-Identifier: MIT

///|
/// Gather the already checked dwords. Never widen a source load,
/// including when samples are contiguous in the recorded input.
fn Code::loop_formula(c : Code, tree : @optimize.LoopFormula) -> Unit {
  match tree {
    Arithmetic(action, left, right) => {
      c.loop_formula(left)
      c.loop_formula(right)
      // Keep the original rounding points. Never fuse or commute.
      c.with_index(
        0xfd,
        match action {
          FAdd => 0xe4
          FSub => 0xe5
          FMul => 0xe6
          _ => abort("invalid packed operation")
        },
      )
    }
    Words(ids) | Convert(ids) => {
      c.value(ids[0])
      c.raw(b"\xa7\xfd\x11")
      for i in 1..<4 {
        if ids[i] != ids[0] {
          c.value(ids[i])
          c.raw(b"\xa7\xfd\x1c")
          c.op(i)
        }
      }
      if tree is Convert(_) {
        c.with_index(0xfd, 0xfa)
      }
    }
  }
}

///|
/// These are final results. No consumer can observe a packed lane
/// before this point. Restore only those used outside the wide store,
/// with the same zero-extended binary32 bits as the scalar definition.
fn Code::loop_results(
  c : Code,
  plan : @optimize.LoopBody,
  vectors : @optimize.LoopVectors,
  homes : FixedArray[Int32],
) -> Unit {
  for k, pack in vectors.packs {
    c.loop_formula(pack.tree)
    c.set(VECTOR_SOURCE + k)
    for i in 0..<4 {
      let id = plan.stores[pack.first + i].value
      let home = homes[id - @ir.SLOTS]
      if home != 0 {
        c.get(VECTOR_SOURCE + k)
        c.raw(b"\xfd\x1b")
        c.op(i)
        c.op(0xad)
        c.set(c.slot(home))
      }
    }
  }
}
