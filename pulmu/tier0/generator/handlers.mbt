// SPDX-License-Identifier: MIT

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
      X87(op, _) => { ..ins, op: X87(op, @emit.FIELD.to_int()), }
      _ => ins
    }
    let step = @ir.lift(template, @emit.BASE_PC, long_mode=wide)
    let (wat, _) = @emit.body(ins, step)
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
