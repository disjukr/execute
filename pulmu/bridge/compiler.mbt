// SPDX-License-Identifier: MIT

///|
priv struct Translation {
  entries : Array[UInt64]
  installed : Map[UInt64, Bool]
  starts : Array[UInt64]
  mut observed : Map[UInt64, Int32]?
  mut neighbor : ((UInt64) -> @ir.Image?)?
  mut leaf : ((UInt64) -> @ir.Image?)?
  mut borrowed : Array[UInt64]?
  mut continuation : UInt64?
  mut bytes : Bytes
}

///|
let product : Translation = {
  entries: [],
  installed: Map([]),
  starts: [],
  observed: None,
  neighbor: None,
  leaf: None,
  borrowed: None,
  continuation: None,
  bytes: b"",
}

///|
/// The live adapter and its private regions bind to the same process.
let process_epoch : Ref[UInt64] = Ref(0UL)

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
#export_name("installed")
pub fn installed(pc : UInt64) -> Unit {
  product.installed[pc] = true
}

///|
#export_name("blockCount")
pub fn block_count() -> Int32 {
  product.starts.length()
}

///|
#export_name("blockPc")
pub fn block_pc(index : Int32) -> UInt64 {
  product.starts[index]
}

///|
/// The PE build walks direct edges across page boundaries to a fixed
/// point. Runtime compilers only need to discover their local graph.
/// Use the same decoder in both cases, including alternate entry streams.
let exits : Array[UInt64] = []

///|
#export_name("discover")
pub fn discover() -> Int32 {
  let blocks = @cfg.discover(
    session.image,
    product.entries,
    paged=true,
    installed=product.installed,
  )
  product.installed.clear()
  product.entries.clear()
  product.starts.clear()
  exits.clear()
  for block in blocks {
    product.starts.push(block.pc)
    for target in block.successors {
      if !@bounds.contains(session.image.base, 4096UL, target, 1UL) {
        exits.push(target)
      }
    }
  }
  exits.length()
}

///|
#export_name("successor")
pub fn successor(index : Int32) -> UInt64 {
  exits[index]
}

///|
#export_name("compile")
pub fn compile(
  follow : Bool,
  maximum : UInt64,
  tier : Int32,
  sharing : Int32,
  paged : Bool,
  relocate : Bool,
  deopt : Bool,
  private_memory : Bool,
) -> Int32 {
  let outline = product.observed is Some(_)
  fn discover(entries : Array[UInt64]) -> Array[@cfg.Block] {
    @cfg.discover(
      session.image,
      entries,
      follow~,
      paged~,
      observed=product.observed,
      neighbor=product.neighbor,
      continuation=product.continuation,
      installed=product.installed,
    )
  }
  let series = if paged &&
    deopt &&
    tier == 1 &&
    outline &&
    product.installed.is_empty() {
    @optimize.series(product.entries, session.image, discover)
  } else {
    None
  }
  let blocks = match series {
    Some(plan) => plan.blocks
    None => discover(product.entries)
  }
  if series is None && tier == 1 && product.leaf is Some(resolve) {
    @cfg.include_leaves(blocks, resolve)
  }
  product.observed = None
  product.neighbor = None
  product.leaf = None
  product.continuation = None
  product.starts.clear()
  if series is Some(_) {
    for pc in product.entries {
      product.starts.push(pc)
    }
    session.image.clear_steps()
  }
  product.entries.clear()
  product.installed.clear()
  for block in blocks {
    if series is None || block.pc - session.image.base >= 4096UL {
      product.starts.push(block.pc)
    }
    if block.pc - session.image.base >= 4096UL &&
      product.borrowed is Some(pages) {
      let base = block.pc & 0xfffffffffffff000UL
      if !pages.contains(base) {
        pages.push(base)
      }
    }
    if paged && block.pc - session.image.base < 4096UL {
      // Wasm holds the executable form. An overlapping entry can
      // always lift again from the immutable page if it needs the IR.
      for step in block.steps {
        session.image.discard(step.pc)
      }
    }
  }
  product.borrowed = None
  product.bytes = if blocks.is_empty() {
    b""
  } else {
    @wasm.emit(
      blocks,
      maximum,
      optimize=tier >= 2,
      epoch_address=process_epoch.val,
      outline~,
      series~,
      deopt=paged && deopt,
      private_memory=private_memory && !paged && sharing == 0,
      image=Some(session.image),
      shared=sharing != 0,
      versioned=paged && sharing == 2,
      paged~,
      relocate=if paged && relocate {
        Some((session.image.base, session.image.long_mode))
      } else {
        None
      },
    )
  }
  product.bytes.length()
}

///|
#export_name("output")
pub fn output(index : Int32) -> Byte {
  product.bytes[index]
}

///|
#export_name("outputWord")
pub fn output_word(index : Int32) -> UInt32 {
  let bytes = product.bytes
  guard index >= 0 && index <= bytes.length() - 4 else {
    abort("short compiler output")
  }
  bytes.unsafe_read_uint32_le(index)
}
