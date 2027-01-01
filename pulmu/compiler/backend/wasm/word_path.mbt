// SPDX-License-Identifier: MIT

///|
/// No read can depend on a partially overlapping store. For a proven
/// overwrite use its low word directly. For a pointer passed by the
/// caller select the most recent exact physical match at run time.
fn Code::word_read(
  c : Code,
  read : @optimize.WordRead,
  ptr : Int32,
  width : Int32,
) -> Unit {
  for w in read.hazards {
    c.guard_prior_store(w, ptr, width)
  }
  for w in read.select {
    c.guard_prior_store(w, ptr, width, allow_exact=true)
  }
  if read.forwarded is Some(value) {
    c.value(value)
    c.raw(b"\xa7\xad")
  } else {
    c.value(ptr)
    c.mem(loop_load(width), 0, 0)
  }
  for w in read.select {
    c.value(w.value)
    c.raw(b"\xa7\xad")
    c.value(w.address)
    c.value(ptr)
    c.raw(b"\x52\x1b")
  }
}

///|
/// No host service, blocking access or architectural write preceded
/// this point. On a multi-page path a changed epoch sends the uncommitted
/// iteration to the ordinary path with its per-edge checks.
fn Code::commit_words(
  c : Code,
  step : @ir.Step,
  stores : Int32,
  writes : Array[(Int32, Int32)],
  count : Int32,
  fallback : Int32?,
) -> Unit {
  if fallback is Some(label) {
    c.raw(b"\x23\x00\xfe\x11\x03\x00")
    c.get(EPOCH)
    c.op(0x52)
    c.with_index(0x0d, label)
  }
  for i in 0..<stores {
    let w = step.stores[i]
    c.value(w.address)
    c.value(w.value)
    c.mem(
      if w.bytes == 4 {
        0x3e
      } else if w.bytes == 2 {
        0x3d
      } else {
        0x3c
      },
      0,
      0,
    )
  }
  c.assign(writes)
  c.retire(count)
}

///|
/// One iteration starts with the true guest state. Guards precede
/// every derived address and each dynamic edge. Keep side-exit values
/// and forwarded stores live independently of their uses in the final
/// register image. For a repeating baseline, leave the loop and its
/// fallback block open for the caller's votes and backedge.
fn Code::word_path(
  c : Code,
  path : @optimize.WordPath,
  side_exit : (@optimize.WordExit) -> Unit,
  profiled~ : Bool,
  repeat~ : Bool = false,
) -> Unit {
  let step = path.step
  c.get(FUEL)
  c.lit(path.count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  c.indexed_guard()
  c.constants = Some(step.nodes)
  c.stack = stack_values(step)
  let prior = c.typed
  if c.stack is Some(uses) {
    for store in step.stores {
      if store.value >= @ir.SLOTS {
        uses[store.value - @ir.SLOTS] = -1
      }
    }
    for _, q in path.exits {
      for (_, v) in q.writes {
        if v >= @ir.SLOTS {
          uses[v - @ir.SLOTS] = -1
        }
      }
    }
    let typed = TypedLocals::new(reals=false)
    c.typed = Some(typed)
    typed.start(step, uses, None)
  }
  let probes = Some(path.probes)
  // The low page index is stable until control returns to the host.
  // Hoist address calculations and translations, never guest loads or
  // conditional exits. A whole probe group has the same mobility.
  fn emit(invariant : Bool) -> Unit {
    for i, node in step.nodes {
      let id = @ir.SLOTS + i
      if repeat && invariant != (path.fixed[id] && !(node is TrapIf(_, _))) {
        continue
      }
      if c.stack is Some(uses) && uses[i] == 1 {
        continue
      }
      match node {
        Literal(_) | CodeAddress(_) => continue
        TrapIf(cond, 18) => {
          c.value(cond)
          if path.exits.get(id) is Some(q) {
            c.raw(b"\x50\x45\x04\x40")
            c.commit_words(
              step,
              q.stores,
              q.writes,
              q.retired,
              if profiled {
                Some(1)
              } else {
                None
              },
            )
            side_exit(q)
            c.op(0x0b)
          } else {
            c.raw(b"\x50\x45\x0d\x00")
          }
          continue
        }
        Check(addr, width, _, writes) =>
          c.trip_pointer(id, addr, width, probes, writes)
        Load(ptr, _, width) => c.word_read(path.reads[ptr], ptr, width)
        _ => {
          if c.save_word(i) {
            continue
          }
          c.node(node, 0, id)
        }
      }
      c.set(c.slot(id))
    }
  }
  if repeat {
    emit(true)
    c.raw(b"\x03\x40\x02\x40")
  }
  emit(false)
  c.commit_words(
    step,
    step.stores.length(),
    step.writes,
    path.count,
    if profiled {
      Some(0)
    } else {
      None
    },
  )
  c.typed = prior
  c.stack = None
  c.constants = None
}

///|
/// All internal RETs must land at the exact saved continuations before
/// any store commits. Publish each real transfer, including consecutive
/// returns from a shared callee, using the scalar feedback row layout.
fn Code::call_chain32(
  c : Code,
  chain : @optimize.CallChain,
  blocks : Array[@cfg.Block],
  depth : Int32,
  observe : Bool,
  offsets : FixedArray[Int32]?,
) -> Unit {
  let { path, order, repeat, } = chain
  let exit = depth + 1 + 2 * repeat.to_int()
  fn observe_prefix(retired : Int32) -> Unit {
    guard observe else { return }
    let mut count = 0
    for i, k in order {
      count += blocks[k].steps.length()
      // Only the final transfer consumes the committed PC. Earlier
      // transfers include the actual returns to saved continuations.
      let actual = if count < retired && i + 1 < order.length() {
        Some(blocks[order[i + 1]].pc)
      } else {
        None
      }
      let (row, target) = match offsets {
        Some(rows) => (rows[k], rows[k + 1] == rows[k] + 2)
        None => (k, false)
      }
      c.observe_transfer(blocks[k], row, false, target, actual~)
      if count >= retired {
        break
      }
    }
  }
  c.raw(b"\x02\x40")
  c.word_path(
    path,
    q => {
      observe_prefix(q.retired)
      c.yield_if_spent(exit + 1)
      c.path_exit(q.pc, exit + 1, None)
    },
    profiled=false,
    repeat~,
  )
  observe_prefix(path.count)
  c.yield_if_spent(exit)
  if repeat {
    c.get(FUEL)
    c.lit(path.count.to_uint64())
    c.op(0x5a)
    c.value(@ir.PC)
    c.address(path.step.pc)
    c.raw(b"\x51\x71\x0d\x01")
  }
  // A committed outer RET can also target an interior label.
  // Re-enter dispatch with the actual PC, including a short last trip.
  c.path_exit(path.last, exit, None)
  if repeat {
    c.raw(b"\x0b\x0b")
  }
  c.op(0x0b)
}

///|
/// A matching continuation alone does not prove the indirect target.
/// Only the actual PC of the committed CALL can repeat the path. A
/// failed second trip exits at its own head. Never re-enter the scalar
/// body with the stack layout cached at the original public entry.
fn Code::return_cycle32(
  c : Code,
  path : @optimize.WordPath,
  edge : @ir.LoopEdge,
  depth : Int32,
  epoch : UInt64,
) -> Unit {
  c.raw(b"\x03\x40\x02\x40")
  c.word_path(
    path,
    q => c.loop_edge(edge, 0, q.pc, depth + 3, epoch, true, false),
    profiled=true,
  )
  c.get(FUEL)
  c.lit(path.count.to_uint64())
  c.op(0x5a)
  c.value(@ir.PC)
  c.address(path.step.pc)
  c.raw(b"\x51\x71\x04\x40")
  c.check_transition(
    path.last & 0xfffffffffffff000UL,
    Some(path.step.pc),
    epoch,
    depth + 3,
  )
  c.raw(b"\x0c\x02\x0b")
  c.loop_edge(edge, 0, path.last, depth + 2, epoch, true, false)
  c.op(0x0b)
  c.get(BUDGET)
  c.get(FUEL)
  c.raw(b"\x52\x04\x40")
  c.lit(1UL)
  c.set(STOP)
  c.with_index(0x0c, depth + 2)
  c.raw(b"\x0b\x0b")
}
