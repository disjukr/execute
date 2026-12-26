// SPDX-License-Identifier: MIT

///|
/// The low bit is the retirement credit. A failed check or trap
/// returns its reason with no credit. A write to executable memory
/// commits fully before reporting CODE_CHANGED.
fn Body::emit(self : Body) -> String {
  let code = StringBuilder()
  let step = self.step
  fn line(s : String) -> Unit {
    code.write_string(s)
    code.write_string("\n")
  }
  line(
    "(type $handler) (param $frame i64) (param $p i32) (param $checks i32) (param $locked i32) (result i64)",
  )
  line("(local $err i32) (local $result i64)")
  for i, n in step.nodes {
    if !(n
      is (Check(_, _, _, _) | SkipIfZero(_, _) | CommitIf(_, _) | TrapIf(_, _))) {
      line("(local $t\{i + @ir.SLOTS} i64)")
    }
  }
  for i, change in step.writes {
    if change.1 < @ir.SLOTS {
      line("(local $save\{i} i64)")
    }
  }
  if step.barrier {
    line("(atomic.fence)")
  }
  line("(local.set $result (i64.const 1))")
  for i, node in step.nodes {
    let id = i + @ir.SLOTS
    match node {
      Check(a, w, aligned, write) => {
        let flags = write.to_int() | (aligned.to_int() << 1)
        self.pointers[id] = self.pointers.length() * 16
        guard self.pointers.length() <= @handler.MAX_CHECKS else {
          abort("too many checked operands")
        }
        line(
          "(local.set $err (call $check (local.get $frame) \{self.value(a)} (i32.const \{w}) (i32.const \{flags}) \{self.pointer(id)}))",
        )
        line(
          (
            $| (if (local.get $err)
            $|   (then
            $|     (if (i32.ne (local.get $err) (i32.const 9))
            $|       (then (return (i64.extend_i32_u (i32.shl (local.get $err) (i32.const 1))))))
            $|     (local.set $result (i64.const 19))))
          ),
        )
      }
      CommitIf(cond, writes) => {
        line("(if (i64.ne \{self.value(cond)} (i64.const 0)) (then")
        for (slot, id) in writes {
          line(
            "(call $slot (local.get $frame) \{self.slot(slot)}) \{self.value(id)}",
          )
        }
        for _ in writes {
          line("i64.store $guest")
        }
        line("(return (i64.const 1))))")
      }
      SkipIfZero(a, next) =>
        line(
          (
            $| (if (i64.eqz \{self.value(a)})
            $|   (then (i64.store $guest offset=\{@ir.PC * 8} (local.get $frame) \{self.address(next)})
            $|     (return (i64.const 1))))
          ),
        )
      TrapIf(a, reason) =>
        line(
          (
            $| (if (i64.ne \{self.value(a)} (i64.const 0))
            $|   (then (i64.store $guest offset=\{(@ir.SLOTS + 1) * 8} (local.get $frame) \{self.value(@ir.PC)})
            $|     (return (i64.const \{reason * 2}))))
          ),
        )
      _ => line("(local.set $t\{id} \{self.expression(node)})")
    }
  }
  // The boundary has parallel assignments. Capture direct register
  // sources before the first write, including aliases such as XCHG.
  for i, change in step.writes {
    if change.1 < @ir.SLOTS {
      line("(local.set $save\{i} \{self.value(change.1)})")
    }
  }
  for s in step.stores {
    line(
      "(call $write (local.get $frame) \{self.pointer(s.address)} (i32.const \{s.offset}) (i32.const \{s.bytes}) (local.get $locked) \{self.value(s.value)})",
    )
  }
  for i, change in step.writes {
    let (slot, id) = change
    let value = if id < @ir.SLOTS {
      "(local.get $save\{i})"
    } else {
      self.value(id)
    }
    line(
      "(i64.store $guest (call $slot (local.get $frame) \{self.slot(slot)}) \{value})",
    )
  }
  if step.event is Some(event) {
    line("(i64.const \{event.code() * 2 + 1})")
  } else {
    line("(local.get $result)")
  }
  code.to_string()
}

///|
/// Return the generated body and the number of checked memory operands.
pub fn body(ins : @x86.Instruction, step : @ir.Step) -> (String, Int32) {
  let body : Body = { ins, step, pointers: {}, }
  let wat = body.emit()
  (wat, body.pointers.length())
}
