// SPDX-License-Identifier: MIT

///|
/// Feed exactly the same entry bytes to the three release compilers.
/// The output includes the actual generated module for byte comparison.
fn compile(code : Bytes, start : UInt64, optimize : Bool) -> Bytes {
  let image = @ir.Image::new(code, start)
  let blocks = @cfg.discover(image, [start])
  @wasm.emit(blocks, 1UL, optimize~)
}

///|
fn main {
  let args = @env.args()
  let code = @hex.decode(args[args.length() - 1][:]) catch {
    _ => abort("expected the AMD64 pulmu fixture as hex")
  }
  let base = 0x140001000UL
  let data = 0x400000000UL
  let iterations = 2500
  for optimize in [false, true] {
    let warm = compile(code, base, optimize)
    let start = @env.now()
    let mut total = 0
    for i in 0..<iterations {
      let output = compile(code, base + (i.to_uint64() << 16), optimize)
      total += output.length()
    }
    let elapsed = @env.now() - start
    let encoded = @hex.encode(warm[:])
    println("\{iterations} \{elapsed} \{total} \{encoded}")
  }
  let image = @ir.Image::new(code, base)
  let cpu = @interpreter.Cpu::new(data, 4096)
  cpu.write(@ir.PC, base)
  cpu.write(@ir.SP, data + 0xf08UL)
  let start = @env.now()
  let count = cpu.run(image, 5000000UL)
  let elapsed = @env.now() - start
  println("\{count} \{elapsed} \{cpu.read(0)} \{cpu.read(@ir.PC)}")
}
