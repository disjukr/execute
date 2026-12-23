// SPDX-License-Identifier: MIT

///|
/// Separate the live CPU and its decoded pages from the flat reference CPU.
/// Changing compiler input must never replace a guest's architectural state.
priv struct Live {
  cpu : @interpreter.Cpu
  bus : @interpreter.Bus
  pages : Map[UInt64, (@ir.Image, Map[UInt64, Int32])]
}

///|
let live : Ref[Live?] = Ref(None)

///|
#export_name("adapter")
pub fn adapter(maximum : UInt64) -> Int32 {
  product.bytes = @wasm.adapter(maximum)
  product.bytes.length()
}

///|
/// Native function references are typed Wasm references on the GC backend.
/// The portable compiler and interpreter stay usable on other targets.
#export_name("connect")
pub fn connect(
  frame : UInt64,
  shared : Bool,
  page : FuncRef[(UInt64, Int32) -> UInt64],
  load : FuncRef[(UInt64, Int32) -> UInt64],
  store : FuncRef[(UInt64, Int32, UInt64) -> UInt64],
  sync : FuncRef[(UInt64, Int32) -> UInt64],
) -> Unit {
  let bus : @interpreter.Bus = { frame, shared, page, load, store, sync, }
  let cpu = @interpreter.Cpu::new(0UL, 0, bus=Some(bus))
  live.val = Some({ cpu, bus, pages: Map([]), })
}

///|
#export_name("keepPage")
pub fn keep_page() -> Unit {
  if live.val is Some(l) {
    l.pages[session.image.base] = (session.image, Map([]))
  }
}

///|
#export_name("dropPage")
pub fn drop_page(base : UInt64) -> Unit {
  if live.val is Some(l) {
    l.pages.remove(base)
  }
}

///|
#export_name("clearPages")
pub fn clear_pages() -> Unit {
  if live.val is Some(l) {
    l.pages.clear()
  }
}

///|
#export_name("selectPage")
pub fn select_page(base : UInt64) -> Bool {
  guard live.val is Some(l) else { return false }
  guard l.pages.get(base) is Some((image, _)) else { return false }
  session.image = image
  true
}

///|
#export_name("markJit")
pub fn mark_jit(base : UInt64, pc : UInt64) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some((_, visits)) {
    visits[pc] = -1
  }
}

///|
#export_name("runPage")
pub fn run_page(budget : UInt64, threshold : Int32) -> UInt64 {
  guard live.val is Some(l) else { abort("interpreter not bound") }
  let (image, visits) = l.pages[session.image.base]
  l.cpu.restore(l.bus)
  let n = l.cpu.run(image, budget, visits=Some(visits), threshold~)
  let stop = l.cpu.stop
  l.cpu.save(l.bus, reason(stop), fault_address(stop))
  n
}
