// Appended only to the temporary copy of the v64 crate.
use cpu::global_pointers as gp;
use x64::state as regs;

#[repr(align(4096))]
struct BenchPage([u8; 4096]);
static mut BENCH_SOURCE: BenchPage = BenchPage([0; 4096]);
static mut BENCH_DATA: BenchPage = BenchPage([0; 4096]);
static mut BENCH_CODE: Vec<u8> = Vec::new();
static mut BENCH_INFO: [u32; 4] = [0; 4];

#[no_mangle]
pub unsafe fn bench_setup(addr: u64) -> u32 {
    *gp::cpl = 3;
    *gp::cr = 0x80000011u32 as i32;
    *gp::cr.add(4) = 0x200;
    *gp::protected_mode = true;
    *gp::x64_cs_long = 1;
    *gp::x64_efer = regs::EFER_LMA | regs::EFER_LME;
    *gp::mxcsr = 0x1f80;
    *gp::xcr0 = 3;

    // Preload the real JIT access cache for the one data page.
    let ptr = (&raw mut BENCH_DATA) as u32;
    let backing = ptr.wrapping_sub(cpu::memory::mem8 as u32);
    for write in [false, true] {
        x64::jac::fill(0, true, write, addr, backing, false, false);
    }
    *gp::x64_jac_base = x64::jac::base(0, true);
    *gp::x64_jac_epoch = x64::jac::epoch_bits(0);
    ptr
}

#[no_mangle]
pub unsafe fn bench_reset(pc: u32, n: u32, ax: u64, dx: u64, di: u32) {
    *gp::flags = 0x202;
    *gp::flags_changed = 0;
    *gp::x64_page_exit = 0;
    *gp::x64_page_linear = (pc & !4095) as u64;
    *gp::x64_page_chain = 0;
    *gp::x64_page_lazy_kind = 0;
    regs::write_rip(pc as u64);
    regs::write_gpr(0, ax, 64);
    regs::write_gpr(1, n as u64, 64);
    regs::write_gpr(2, dx, 64);
    regs::write_gpr(7, di as u64, 64);
}

#[no_mangle]
pub unsafe fn bench_compile(offset: u16) -> u32 {
    // One hot Long64 page, inline lookups, no cross-page chaining.
    let env = x64::pagegen::CompileEnv::current(
        false, false, None, false, false, false, None, false, &[],
    );
    let code = x64::pagegen::compile_with(
        &env, &(*(&raw const BENCH_SOURCE)).0, &[], &[offset], String::from("bench"),
    ).expect("compile page");
    BENCH_INFO = [
        code.instructions as u32, code.templated as u32, code.blocks as u32, code.bytes.len() as u32,
    ];
    BENCH_CODE = code.bytes;
    (&raw const BENCH_INFO) as u32
}

#[no_mangle]
pub fn bench_source() -> u32 { (&raw mut BENCH_SOURCE) as u32 }
#[no_mangle]
pub unsafe fn bench_bytes() -> u32 { (*(&raw const BENCH_CODE)).as_ptr() as u32 }
#[no_mangle]
pub fn bench_xmm() -> u32 { regs::xmm_offset(0) }
#[no_mangle]
pub unsafe fn bench_ax() -> u64 { regs::read_gpr(0) }
#[no_mangle]
pub unsafe fn bench_cx() -> u64 { regs::read_gpr(1) }
#[no_mangle]
pub unsafe fn bench_ip() -> u64 { regs::read_rip() }
#[no_mangle]
pub unsafe fn bench_exit() -> u32 { *gp::x64_page_exit }
