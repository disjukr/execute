// SPDX-License-Identifier: MIT

///|
/// Track integer and flag arguments read before their first assignment.
/// Code addresses are relocations and never ordinary integer constants.
pub fn arguments(block : @cfg.Block) -> Array[Int32] {
  let seen = FixedArray::make(@ir.OF + 1, false)
  let args = []
  fn use_arg(id : Int32) -> Unit {
    if id <= @ir.OF && id != @ir.PC && !seen[id] {
      seen[id] = true
      args.push(id)
    }
  }
  for step in block.steps {
    step.each_input(use_arg)
    for (slot, _) in step.writes {
      if slot <= @ir.OF {
        seen[slot] = true
      }
    }
  }
  args
}
