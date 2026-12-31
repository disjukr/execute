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
/// this point. A changed code epoch sends the entire uncommitted
/// iteration to the ordinary path with its per-edge checks.
fn Code::commit_words(
  c : Code,
  step : @ir.Step,
  stores : Int32,
  writes : Array[(Int32, Int32)],
  count : Int32,
  fallback : Int32,
) -> Unit {
  c.raw(b"\x23\x00\xfe\x11\x03\x00")
  c.get(EPOCH)
  c.op(0x52)
  c.with_index(0x0d, fallback)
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
/// register image.
fn Code::word_path(
  c : Code,
  path : @optimize.WordPath,
  edge : @ir.LoopEdge,
  depth : Int32,
  epoch : UInt64,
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
  for i, node in step.nodes {
    let id = @ir.SLOTS + i
    if c.stack is Some(uses) && uses[i] == 1 {
      continue
    }
    match node {
      Literal(_) | CodeAddress(_) => continue
      TrapIf(cond, 18) => {
        c.value(cond)
        if path.exits.get(id) is Some(q) {
          c.raw(b"\x50\x45\x04\x40")
          c.commit_words(step, q.stores, q.writes, q.retired, 1)
          c.loop_edge(edge, 0, q.pc, depth + 1, epoch, true, false)
          c.op(0x0b)
        } else {
          c.raw(b"\x50\x45\x0d\x00")
        }
        continue
      }
      Check(addr, width, _, writes) =>
        c.trip_pointer(
          id,
          addr,
          width,
          probes,
          read_cache=!writes && !path.probes.contains(id),
        )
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
  c.commit_words(step, step.stores.length(), step.writes, path.count, 0)
  c.typed = prior
  c.stack = None
  c.constants = None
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
  c.word_path(path, edge, depth + 2, epoch)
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
