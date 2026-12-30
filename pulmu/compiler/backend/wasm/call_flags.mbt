// SPDX-License-Identifier: MIT

///|
/// An unfinished arithmetic definition may cross a normal RET when
/// every continuation replaces the same bits without reading them.
/// The producer number identifies exact IR nodes (including operation,
/// width, carry and sign rules), with at most four captured operands.
priv struct ReturnedFlags {
  plans : Map[(Int32, Int32), @optimize.DeferredFlags]
  programs : Array[@optimize.FlagRecovery]
  captures : Int32
}

///|
/// A conditional write does not prove that a flag was discarded.
/// A shift by CL can retain the old result even if this recording
/// never had a zero count. INC and DEC cannot kill an incoming CF.
fn first_flag_write(b : @cfg.Block) -> (Int32, Int32) {
  let mut available = 63 << @ir.CF
  for i, s in b.steps {
    if s.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_))) {
      return (0, 0)
    }
    s.each_input(id => {
      if id >= @ir.CF && id <= @ir.OF {
        available = available & (1 << id).lnot()
      }
    })
    let mut written = 0
    for (slot, v) in s.writes {
      if slot >= @ir.CF && slot <= @ir.OF && slot != v {
        written = written | (1 << slot)
      }
    }
    if written != 0 {
      return (available & written, i + 1)
    }
  }
  (0, 0)
}

///|
/// Walk back from a decoded RET. No flag use, another writer or
/// possible internal successor may follow the selected definition.
/// A specialized arm bypassing the recipe returns tag zero and has
/// already published its own complete state.
fn CallGroup::return_flags(
  group : CallGroup,
  blocks : Array[@cfg.Block],
  parts : Array[Array[@optimize.Fragment]],
) -> Unit {
  let leaf = group.signature(-1)
  let mut dead = 63 << @ir.CF
  for i, site in group.members {
    if (i & 1) == 1 {
      let (mask, n) = first_flag_write(site)
      dead = dead & mask
      group.signature(i).overwrite = n
    }
  }
  dead = dead & leaf.outgoing.lnot()
  guard dead.popcnt() >= 3 else { return }
  let plans = Map([])
  let programs : Array[@optimize.FlagRecovery] = []
  let mut captures = 0
  for i, b in blocks {
    if !@cfg.returns(b.steps[b.steps.length() - 1]) {
      continue
    }
    let fragments = parts[i]
    for j = fragments.length() - 1; j >= 0; j = j - 1 {
      let f = fragments[j]
      let step = f.step
      if step.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_))) {
        break
      }
      if step.writes.any(w => w.0 >= @ir.CF && w.0 <= @ir.OF) {
        if !f.grouped_reads &&
          !f.grouped_stores &&
          @optimize.defer_return_flags(step, dead) is Some(plan) &&
          !plan.recover.nodes.any(n => n is CodeAddress(_)) {
          if !programs.contains(plan.recover) {
            programs.push(plan.recover)
          }
          captures = captures.max(plan.capture.length())
          plans[(i, j)] = plan
        }
        break
      }
      let mut reads = false
      step.each_input(id => if id >= @ir.CF && id <= @ir.OF { reads = true })
      if reads {
        break
      }
    }
  }
  // A deferred definition returns a tag and its captured sources.
  // Keep these out of already crowded adaptive result lists.
  if !programs.is_empty() &&
    (group.requested != 14 || leaf.results.length() + captures + 1 <= 2) {
    leaf.delayed = Some({ plans, programs, captures, })
  }
}

///|
fn CallSignature::scalar_returns(sig : CallSignature) -> Int32 {
  let extra = match sig.delayed {
    Some(flags) => 1 + flags.captures
    None => 0
  }
  sig.results.length() +
  (sig.relay is Some(_)).to_int() +
  sig.returns_stop().to_int() +
  extra +
  (if sig.outputs.is_empty() { 0 } else { 2 }) +
  (!sig.rets.is_empty()).to_int()
}

///|
/// Only the independent wrapper, an interrupted call, a wrong
/// destination or a short continuation needs the original definition.
/// Use fresh temporary locals. The caller still owns the epoch, fuel
/// and any live results. No operation here can access guest memory.
fn Code::restore_return_flags(
  c : Code,
  sig : CallSignature,
  base : Int32,
) -> Unit {
  guard sig.delayed is Some(flags) else { return }
  let tag = base + sig.results.length() + sig.returns_stop().to_int()
  let repair = Code::new(compact=true)
  repair.next_local = c.next_local
  for i, program in flags.programs {
    repair.with_index(0x20, tag)
    repair.lit((i + 1).to_uint64())
    repair.raw(b"\x51\x04\x40")
    for j in 0..<flags.captures {
      repair.with_index(0x20, tag + j + 1)
      repair.set(FLAG_COPY + j)
    }
    repair.flag_values(program, FLAG_COPY)
    for (slot, _) in program.writes {
      repair.save(slot, VALUE + slot)
    }
    repair.op(0x0b)
  }
  c.next_local = repair.next_local
  c.bytes.append(repair.bytes)
}

///|
/// The consumer's returned count is on top of the Wasm stack. Its
/// first flag writer is irrevocable only when that instruction retired.
fn Code::check_overwrite(
  c : Code,
  group : CallGroup,
  destination : Int32,
  base : Int32,
) -> Unit {
  let sig = group.signature(-1)
  guard sig.delayed is Some(_) else { return }
  let temp = c.next_local
  c.next_local += 1
  c.with_index(0x22, temp)
  c.lit(group.signature(destination).overwrite.to_uint64())
  c.raw(b"\x54\x04\x40")
  c.restore_return_flags(sig, base)
  c.op(0x0b)
  c.with_index(0x20, temp)
}
