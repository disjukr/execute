// SPDX-License-Identifier: MIT

///|
priv struct Translation {
  entries : Array[UInt64]
  mut bytes : Bytes
}

///|
let product : Translation = { entries: [], bytes: b"", }

///|
#export_name("probe")
pub fn probe(pc : UInt64) -> Int32 {
  if !session.image.contains(pc) {
    return 1
  }
  ignore(
    session.image.step(pc) catch {
      Truncated => return 2
      TooLong => return 3
      Unsupported => return 4
      Invalid => return 5
    },
  )
  0
}

///|
#export_name("entry")
pub fn entry(pc : UInt64) -> Unit {
  product.entries.push(pc)
}

///|
#export_name("compile")
pub fn compile(
  follow : Bool,
  maximum : UInt64,
  tier : Int32,
  shared : Bool,
  paged : Bool,
) -> Int32 {
  let blocks = @cfg.discover(session.image, product.entries, follow~)
  product.entries.clear()
  product.bytes = if blocks.is_empty() {
    b""
  } else {
    @wasm.emit(blocks, maximum, optimize=tier >= 2, shared~, paged~)
  }
  product.bytes.length()
}

///|
#export_name("output")
pub fn output(index : Int32) -> Byte {
  product.bytes[index]
}
