// SPDX-License-Identifier: MIT

///|
/// A private cache for one live compiler. The JS adapter keeps the
/// instantiated functions under the same IDs. Installed links own
/// their function and argument independently of these search tables.
priv struct TemplateCache {
  variants : Array[(@templates.Template, Bytes, Int32)]
  catalog : Map[(Int32, UInt64, Int32), Array[(Array[@cfg.Block], Int32)]]
  patterns : Map[(Int32, UInt64, UInt64), Array[@templates.Pattern]]
  mut seq : Int32
}

///|
let template_cache : TemplateCache = {
  variants: [],
  catalog: Map([]),
  patterns: Map([]),
  seq: 0,
}

///|
let translation_tags : Ref[Bool] = Ref(false)

///|
/// Reuse a body only after matching every node in the translated
/// fragment. The length signature just reduces the candidate set.
/// Include the memory limits and synchronization mode in both keys.
fn TemplateCache::emit(
  self : TemplateCache,
  groups : Array[@templates.Template],
  image : @ir.Image,
  sharing : Int32,
  maximum : UInt64,
) -> Int32 {
  for group in groups {
    let mut hash = 0
    for b in group.blocks {
      for s in b.steps {
        hash = hash * 31 + s.nodes.length()
      }
    }
    let key = (sharing, maximum, hash)
    let found = match self.catalog.get(key) {
      Some(a) => a
      None => {
        let a = []
        self.catalog[key] = a
        a
      }
    }
    let mut known = 0
    for (body, idx) in found {
      if group.matches(body) {
        known = idx
        break
      }
    }
    if known != 0 {
      self.variants.push((group, b"", known))
      continue
    }
    let bytes = @wasm.emit(
      group.blocks,
      maximum,
      outline=true,
      deopt=true,
      paged=true,
      shared=sharing != 0,
      versioned=sharing == 2,
      relocate=Some((group.blocks[0].pc, true)),
      parameters=group.parameters,
      records=translation_tags.val,
    )
    self.seq += 1
    found.push((group.blocks, self.seq))
    if group.pattern(image, self.seq) is Some((prefix, pattern)) {
      let mark = (sharing, maximum, prefix)
      if self.patterns.get(mark) is Some(candidates) {
        candidates.push(pattern)
      } else {
        self.patterns[mark] = [pattern]
      }
    }
    self.variants.push((group, bytes, self.seq))
  }

  return -self.variants.length()
}

///|
/// The first visit to each address proved an instruction boundary.
/// An earlier template can cover it and its internal branch entries.
/// No PC becomes executable until the normal installation checks run.
fn TemplateCache::reuse(
  self : TemplateCache,
  image : @ir.Image,
  sharing : Int32,
  maximum : UInt64,
) -> Unit {
  if self.patterns.is_empty() {
    return
  }
  let seen = Map([])
  product.entries.sort()
  let scratch = @ir.StepBuffer::new()
  for pc in product.entries {
    if product.installed.contains(pc) || pc - image.base >= 4096UL {
      continue
    }
    let offset = (pc - image.base).to_int()
    if offset + 8 > image.code.length() {
      continue
    }
    let prefix = image.code.unsafe_read_uint64_le(offset)
    guard self.patterns.get((sharing, maximum, prefix)) is Some(candidates) else {
      continue
    }
    for p in candidates {
      guard p.bind(image, pc, scratch) is Some(args) else { continue }
      let rows = match seen.get(p.id) {
        Some(rows) => rows
        None => {
          let rows = []
          seen[p.id] = rows
          self.variants.push(
            (
              @templates.Template::{
                blocks: p.body,
                bindings: rows,
                parameters: p.parameters,
              },
              b"",
              p.id,
            ),
          )
          rows
        }
      }
      rows.push(args)
      for b in p.body {
        product.installed[b.pc - p.body[0].pc + pc] = true
      }
      break
    }
  }
}

///|
#export_name("templateCode")
pub fn template_code(index : Int32) -> Int32 {
  product.bytes = template_cache.variants[index].1
  product.bytes.length()
}

///|
#export_name("templateId")
pub fn template_id(index : Int32) -> Int32 {
  template_cache.variants[index].2
}

///|
#export_name("templateCount")
pub fn template_count(index : Int32) -> Int32 {
  let group = template_cache.variants[index].0
  group.blocks.length() * group.bindings.length()
}

///|
fn template_entry(group : @templates.Template, index : Int32) -> UInt64 {
  let width = group.blocks.length()
  group.bindings[index / width].origin +
  (group.blocks[index % width].pc - group.blocks[0].pc)
}

///|
#export_name("templatePc")
pub fn template_pc(index : Int32, entry : Int32) -> UInt64 {
  template_entry(template_cache.variants[index].0, entry)
}

///|
#export_name("finishTemplates")
pub fn finish_templates() -> Unit {
  template_cache.variants.clear()
  product.bytes = b""
}

///|
#export_name("templateBinding")
pub fn template_binding(index : Int32, entry : Int32, origin : Bool) -> UInt64 {
  let group = template_cache.variants[index].0
  let binding = group.bindings[entry / group.blocks.length()]
  if origin {
    binding.origin
  } else {
    binding.values
  }
}

///|
/// Dropping templates never revokes a published entry. The execution
/// module owns its function table, origin and per-entry arguments.
#export_name("clearTemplates")
pub fn clear_templates() -> Unit {
  finish_templates()
  template_cache.patterns.clear()
  template_cache.catalog.clear()
  template_cache.seq = 0
}

///|
#export_name("releaseInput")
pub fn release_input() -> Unit {
  clear_templates()
  session.code = []
  session.image = @ir.Image::new(b"", 0UL)
  session.input_slot = -1
  product.starts.clear()
}
