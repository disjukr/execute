// SPDX-License-Identifier: MIT

///|
/// Slots 0..12 count frame traffic and completed instructions. Only a
/// detailed CPU trace allocates this array. Inspect a complete single
/// trip every 1,021 replays. Vary the phase on power-of-two loops.
pub const REPLAY_COUNTERS = 40

///|
fn sample_actions(c : FixedArray[UInt64], run : Run) -> Unit {
  c[16] += 1UL
  c[17] += run.size
  match run.exit {
    Next(_) => ()
    Go(_) => c[18] += 1UL
    Branch(_, _, _) => {
      c[19] += 1UL
      if !run.steps.is_empty() {
        match run.steps[run.steps.length() - 1] {
          TestReg(_, _, _)
          | TestJump(_, _, _, _, _, _)
          | AluImm(Cmp | Test, _, _, _)
          | AluReg(Cmp | Test, _, _, _) => c[33] += 1UL
          CompareMem(_, _, _, _, _, _)
          | ReadJump(_, _, _, _, _, _, _, _, _, _)
          | CompareReg(_, _, _, _, _, _)
          | AluLoad(_, Cmp | Test, _, _, _, _) => c[34] += 1UL
          _ => ()
        }
      }
    }
    Call(_, _, _) => c[20] += 1UL
    Ret(_, _, _) => {
      c[21] += 1UL
      if run.size <= 4UL {
        c[35] += 1UL
      }
    }
    Indirect(_, _, _, _, _, call, _) => {
      c[22] += 1UL
      c[23] += call.to_uint64()
    }
  }
  for i = 0; i < run.steps.length(); i = i + 1 {
    match run.steps[i] {
      Load(_, _, base, _, _)
      | ReadJump(_, base, _, _, _, _, _, _, _, _)
      | ReadExtend(_, _, base, _, _, _, _, _)
      | AluLoad(_, _, _, base, _, _)
      | CompareMem(_, _, base, _, _, _)
      | CompareReg(_, _, base, _, _, _) => {
        c[24] += 1UL
        c[36] += ((base & 31) == @ir.SP).to_uint64()
      }
      Store(_, _, _, base, _, _, _) | StoreImmediate(_, _, _, base, _, _) => {
        c[25] += 1UL
        c[36] += ((base & 31) == @ir.SP).to_uint64()
      }
      Transfer(_, _, _, code, _, _) => {
        c[26] += (code >> 3).to_uint64()
        continue i + (code >> 3)
      }
      Push(_, _, _) | Pop(_, _) => c[27] += 1UL
      Copy(_, _, _)
      | Set(_, _)
      | Extend(_, _, _, _, _)
      | Field(_, _, _, _, _, _, _, _)
      | Exchange(_, _, _, _, _) => c[28] += 1UL
      Address(_, _, _, _) => c[29] += 1UL
      Wide(_, _, _, _, _, _, _)
      | LoadLane(_, _, _, _, _)
      | CopyWide(_, _)
      | ClearWide(_)
      | Scalar(_, _, _, _, _, _)
      | Packed(_, _, _, _, _, _)
      | ShuffleDwords(_, _, _, _, _) => c[30] += 1UL
      Lifted(_) => c[31] += 1UL
      Other(_, _, _) => c[32] += 1UL
      _ => c[37] += 1UL
    }
  }
}

///|
/// Self edges are counted in completed iterations even if one replay
/// retires many trips. Partial replays break a sequence. A promotion
/// or eviction can end it before we observe a normal loop exit.
fn profile_run(
  c : FixedArray[UInt64],
  run : Run,
  retired : UInt64,
  pc : UInt64,
  next : UInt64,
) -> Unit {
  if retired == run.size && c[9] % 1021UL == 1UL {
    sample_actions(c, run)
  }
  if run.exit is Branch(_, _, dst) && dst == pc {
    if retired < run.size || retired % run.size != 0UL {
      run.trips = 0UL
      return
    }
    run.trips += retired / run.size
    if next != pc {
      c[13] += 1UL
      c[14] += run.trips
      c[15] = c[15].max(run.trips)
      run.trips = 0UL
    }
  }
  if retired >= run.size {
    c[38] += if next == pc { retired } else { retired - run.size }
  }
}
