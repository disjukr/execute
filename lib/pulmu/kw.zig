// SPDX-License-Identifier: GPL-2.0-or-later
// Materialized alongside kwemu's x64 sources. The same decoder, CPU
// configuration and register layout are used by the compiler and the oracle.
pub const decode = @import("x64/decode.zig");
pub const state = @import("x64/state.zig");
pub const ctrl = @import("x64/ctrl.zig");
pub const run = @import("x64/run.zig");
pub const Machine = @import("x64/jit/tests.zig").Machine;
pub const poll_interval = @import("x64/tier.zig").max_block;
pub const mmu = @import("emu/kwemu.zig");
pub const jit = @import("emu/jitcore.zig");
