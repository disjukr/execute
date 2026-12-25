// SPDX-License-Identifier: MIT

///|
/// A compiler instance owns one code snapshot. Transfer only scalars
/// across this boundary so that Wasm and WasmGC share the same API.
priv struct Session {
  mut code : FixedArray[Byte]
  mut image : @ir.Image
  mut input_slot : Int32
}

///|
let session : Session = {
  code: [],
  image: @ir.Image::new(b"", 0UL),
  input_slot: -1,
}

///|
/// The host owns every input byte until seal copies the completed buffer.
#export_name("beginCode")
pub fn begin_code(size : Int32) -> Unit {
  session.input_slot = -1
  product.entries.clear()
  product.installed.clear()
  product.weights = None
  product.starts.clear()
  product.bytes = b""
  if session.code.length() != size {
    session.code = FixedArray::make(size, 0)
  }
}

///|
#export_name("putWords")
pub fn put_words(
  index : Int32,
  a : UInt32,
  b : UInt32,
  c : UInt32,
  d : UInt32,
) -> Unit {
  let bytes = session.code
  guard index >= 0 && index <= bytes.length() - 16 else {
    abort("short compiler input")
  }
  bytes.unsafe_write_uint32_le(index, a)
  bytes.unsafe_write_uint32_le(index + 4, b)
  bytes.unsafe_write_uint32_le(index + 8, c)
  bytes.unsafe_write_uint32_le(index + 12, d)
}

///|
#export_name("putCode")
pub fn put_code(index : Int32, byte : Byte) -> Unit {
  session.code[index] = byte
}

///|
#export_name("seal")
pub fn seal(base : UInt64, long_mode : Bool) -> Unit {
  session.image = @ir.Image::new(
    Bytes::from_array(session.code[:]),
    base,
    long_mode~,
  )
}

///|
/// Only single-page jobs in a background compiler request retention.
/// A hash selects a slot, never an instruction. Verify the complete
/// fetch window, including the split-instruction suffix, on every hit.
let inputs : FixedArray[@ir.Image?] = FixedArray::make(64, None)

///|
/// Share only position-independent decodes across unrelated snapshots
/// in this compiler worker. Never retain the live CPU's page history.
let worker_decodes : Ref[@ir.DecodeCache?] = Ref(None)

///|
#export_name("sealWorker")
pub fn seal_worker(base : UInt64, long_mode : Bool, hash : Int32) -> Int32 {
  if session.code.length() > 4110 {
    seal(base, long_mode)
    return 0
  }
  let code = Bytes::from_array(session.code[:])
  let slot = (hash ^ (hash >> 16)) & (inputs.length() - 1)
  session.input_slot = slot
  if inputs[slot] is Some(image) &&
    image.base == base &&
    image.long_mode == long_mode &&
    image.code == code {
    image.clear_observations()
    session.image = image
    return image.cached()
  }
  if long_mode && worker_decodes.val is None {
    worker_decodes.val = Some(@ir.DecodeCache::new())
  }
  session.image = @ir.Image::new(
    code,
    base,
    long_mode~,
    decoder=worker_decodes.val,
  )
  0
}
