// SPDX-License-Identifier: MIT

///|
/// Choose once for the shared body, before generating any of the
/// endpoints. A second sender cannot specialize the same callee under
/// a different contract. Its continuation still takes its own subset.
/// This is a pressure estimate, not a correctness condition. The data
/// flow and the recovery rules are identical to the forced policies.
fn CallGroup::choose_abi(group : CallGroup, blocks : Array[@cfg.Block]) -> Unit {
  group.mode = 9
  group.plan_values(blocks)
  let leaf = group.signature(-1)
  let mut scalars = 0
  let mut typed = 0
  let mut x87 = false
  let mut flags = false
  let mut common = leaf.outgoing
  for i, sig in group.signatures {
    scalars = scalars.max(sig.inputs.length())
    typed = typed.max(sig.args.length())
    for lane in sig.args {
      x87 = x87 || lane.slot >= @ir.FCW
    }
    flags = flags || (sig.incoming | sig.outgoing) >> @ir.CF != 0
    if i > 0 {
      common = common & sig.incoming
    }
  }
  let kept = leaf.kept.length()
  let results = leaf.results.length()
  let lanes = leaf.returns.length()
  let input = leaf.incoming & 0xffff
  let output = leaf.outgoing & 0xffff
  // Count transportable values, not registers read from the existing
  // frame. CALL and RET alone always update SP.
  let useful = ((input | output) & (1 << @ir.SP).lnot()) != 0
  let extras = flags || typed + lanes + kept > 0
  // In the x64 V8 call windows four fixed words occupy argument
  // registers. The first scalar reuses the public label. More than
  // two produced three or more pushes on the wide integer path.
  // Keep a small vector bank separate from the scalar allowance.
  let compact = scalars <= 2 &&
    results <= 1 &&
    typed <= 2 &&
    lanes <= 1 &&
    kept <= 2
  let mut mode = 3
  if compact && extras {
    mode = if kept > 0 {
      9
    } else if x87 {
      8
    } else if typed + lanes > 0 {
      7
    } else {
      6
    }
  } else if useful && input.popcnt() <= 2 && output.popcnt() <= 1 {
    mode = 5
  } else if (common & 1) != 0 && (input & 0xffee) != 0 {
    // Only choose the fixed accumulator convention when every
    // continuation consumes it and a single useful argument exists.
    group.pick_argument(blocks)
    if group.argument >= 0 {
      mode = 4
    }
  }
  group.choice.append([scalars, results, typed, lanes, kept])
  group.mode = mode
  if mode < 5 {
    group.signatures.clear()
  } else if mode == 5 && extras {
    // Do not rescan the IR. Kept values now travel through the frame.
    // Consumers take only values still returned by the narrowed leaf.
    group.signatures[0] = CallSignature::new(input, output)
    for i = 1; i < group.signatures.length(); i = i + 1 {
      group.signatures[i] = CallSignature::new(
        group.signatures[i].incoming & output,
        0,
      )
    }
  }
}
