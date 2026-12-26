// SPDX-License-Identifier: MIT

///|
test "loop preheaders share stable addresses but leave both checks and loads in the body" {
  let steps = sequence(b"\x8b\x43\x04\x8b\x53\x04\x83\xe9\x01\x75\xf5")
  let parts = @optimize.optimize(steps, split_stores=true)
  let motion = @optimize.loop_invariants(parts).unwrap()
  assert_eq(parts.length(), 2)
  let addresses = []
  for i, part in parts {
    assert_true(motion.base >= @ir.SLOTS + part.step.nodes.length())
    for j, node in part.step.nodes {
      let id = motion.remap[i][j]
      match node {
        Check(a, _, _, _) => {
          assert_eq(id, 0)
          addresses.push(motion.remap[i][a - @ir.SLOTS])
        }
        Load(_, _, _) => assert_eq(id, 0)
        _ => ()
      }
    }
  }
  assert_eq(addresses.length(), 2)
  assert_true(addresses[0] >= motion.base)
  assert_eq(addresses[0], addresses[1])
}

///|
test "late writes invalidate the entire chain of dependent address calculations" {
  let steps = sequence(b"\x8b\x44\xcb\x04\x48\xff\xc1\x75\xf7")
  let parts = @optimize.optimize(steps, split_stores=true)
  if @optimize.loop_invariants(parts) is Some(motion) {
    for i, part in parts {
      for node in part.step.nodes {
        if node is Check(a, _, _, _) {
          assert_eq(motion.remap[i][a - @ir.SLOTS], 0)
        }
      }
    }
  }
}
