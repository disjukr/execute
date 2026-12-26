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
fn emit_key(out : StringBuilder, key : UInt64) -> Unit {
  let hex = b"0123456789abcdef"
  for i in 0..<8 {
    let n = (key >> (i * 8)).to_int() & 255
    out.write_string("\\")
    out.write_char(hex[n >> 4].to_int().unsafe_to_char())
    out.write_char(hex[n & 15].to_int().unsafe_to_char())
  }
}

///|
/// The catalog is sorted once, at build time. Its ordinal is the exact
/// position in a private, immutable function table. The low bit of each
/// packed key tells the planner whether the instruction ends a block.
#export_name("handlers")
pub fn handlers() -> Int32 {
  let catalog = prototypes()
  let keys = catalog.forms.keys().to_array()
  keys.sort()
  let code = StringBuilder()
  let names = StringBuilder()
  let data = StringBuilder()
  let bodies : Map[String, Int32] = Map([])
  for key in keys {
    let (ins, wide) = catalog.forms[key]
    // Parameterize the decoded x87 opcode, leaving explicit FOP
    // resets from FNINIT and FNSAVE as literal zero.
    let template = match ins.op {
      X87(op, _) => { ..ins, op: X87(op, FIELD.to_int()), }
      _ => ins
    }
    let step = @ir.lift(template, BASE_PC, long_mode=wide)
    let body : Body = { ins, step, pointers: {}, }
    let wat = body.emit()
    let index = match bodies.get(wat) {
      Some(index) => index
      None => {
        let index = bodies.length()
        bodies[wat] = index
        code.write_string("(func $h\{index} \{wat})\n")
        index
      }
    }
    names.write_string(" $h\{index}")
    emit_key(data, (key << 1) | step.branches.to_uint64())
  }
  let n = keys.length()
  code.write_string(
    (
      $| (table $bodies \{n} \{n} funcref)
      $| (elem (table $bodies) (i32.const 0) func\{names.to_string()})
      $| (data $keys "\{data.to_string()}")
      $| (func (export "formCount") (result i32) (i32.const \{n}))
      $| (func (export "copyForms") (param i32)
      $|   (memory.init $state $keys (local.get 0) (i32.const 0) (i32.const \{n * 8})))
    ),
  )
  component.val = @utf8.encode(code.to_string())
  component.val.length()
}
