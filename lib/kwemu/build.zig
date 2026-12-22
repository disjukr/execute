// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
pub fn build(b: *std.Build) void {
    const target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm64, .os_tag = .freestanding,
        .cpu_model = .{ .explicit = &std.Target.wasm.cpu.mvp },
        .cpu_features_add = std.Target.wasm.featureSet(&.{ .bulk_memory, .sign_ext, .nontrapping_fptoint, .mutable_globals, .atomics, .simd128 }),
    });
    const opts = kwOptions(b, false, false, 131072, 0, 0, false, 0, 1);
    const lib = b.addLibrary(.{
        .name = "kwemu-shared-x64", .linkage = .static,
        .root_module = kwemuModule(b, target, .ReleaseFast, kwHeader(b, target, .ReleaseFast, true, true), opts, false),
    });
    lib.bundle_compiler_rt = true;
    b.installArtifact(lib);

    const pulmu = b.step("pulmu", "Build the AMD64 function compiler");
    const check = b.step("pulmu-test", "Build the compiler and a reference CPU for differential tests");
    const kw = b.createModule(.{
        .root_source_file = b.path("src/pulmu-kw.zig"),
        .target = target,
        .optimize = .ReleaseFast,
        .imports = &.{
            .{ .name = "kw_h", .module = kwHeader(b, target, .ReleaseFast, true, false) },
            .{ .name = "kwemu_options", .module = opts },
        },
    });
    for ([_]bool{ false, true }) |oracle| {
        const exe = b.addExecutable(.{
            .name = if (oracle) "pulmu-oracle" else "pulmu",
            .root_module = b.createModule(.{
                .root_source_file = b.path(if (oracle) "src/pulmu/oracle.zig" else "src/pulmu/compiler.zig"),
                .target = target,
                .optimize = .ReleaseFast,
                .strip = true,
                .imports = &.{.{ .name = "kw", .module = kw }},
            }),
        });
        exe.entry = .disabled;
        exe.rdynamic = true;
        if (oracle) {
            exe.shared_memory = true;
            exe.max_memory = 16 * 1024 * 1024 * 1024;
        }
        const install = b.addInstallArtifact(exe, .{});
        check.dependOn(&install.step);
        if (!oracle) pulmu.dependOn(&install.step);
    }
}
fn kwOptions(b: *std.Build, stats: bool, jit: bool, jit_threshold: u32, jit_grow: u32, jit_chain_grow_shift: u32, a64_ref: bool, a64_fuzz: u32, a64_fuzz_seed: u64) *std.Build.Module {
    const o = b.addOptions();
    o.addOption(bool, "x86", true);
    o.addOption(u32, "x64_fuzz", 0);
    o.addOption(u64, "x64_fuzz_seed", 1);
    o.addOption(bool, "a64_ref", a64_ref);
    o.addOption(u32, "a64_fuzz", a64_fuzz);
    o.addOption(u64, "a64_fuzz_seed", a64_fuzz_seed);
    o.addOption(bool, "stats", stats);
    o.addOption(bool, "jit", jit);
    o.addOption(u32, "jit_threshold", jit_threshold);
    o.addOption(u32, "jit_grow", jit_grow);
    o.addOption(u32, "jit_chain_grow_shift", jit_chain_grow_shift);
    return o.createModule();
}

fn kwHeader(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, shared_decode: bool, pulmu: bool) *std.Build.Module {
    const tc = b.addTranslateC(.{
        .root_source_file = b.path("include/kw_emu.h"),
        .target = target,
        .optimize = optimize,
        .link_libc = false,
    });
    if (shared_decode) tc.defineCMacro("KW_SHARED_X64_DECODE", "1");
    if (pulmu) tc.defineCMacro("KW_PULMU", "1");
    return tc.createModule();
}

fn kwemuModule(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, kw_h: *std.Build.Module, opts: *std.Build.Module, stats: bool) *std.Build.Module {
    return b.createModule(.{
        .root_source_file = b.path("src/libkwemu.zig"),
        .target = target,
        .optimize = optimize,
        .single_threaded = true,
        .stack_protector = false,
        .strip = optimize != .Debug and !stats,
        .imports = &.{ .{ .name = "kw_h", .module = kw_h }, .{ .name = "kwemu_options", .module = opts } },
    });
}

