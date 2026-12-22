// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
const integer = @import("integer.zig");
const xmm = @import("xmm.zig");
const relocation = @import("relocation.zig");
const Block = ir.Block;
const Ref = ir.Ref;

fn highByte(i: x86.Insn, reg: u4, size: u8) bool {
    return size == 8 and !i.raw.has_rex and reg >= 4 and reg < 8;
}

fn read(b: *Block, i: x86.Insn, operand: x86.Operand, size: u8) !Ref {
    return switch (operand) {
        .reg => |r| if (highByte(i, r, size))
            b.mask(try b.binary(.shr, b.state[r - 4], try b.imm(8)), 8)
        else
            b.mask(b.state[r], size),
        .imm => |v| b.imm(v & ir.widthMask(size)),
        .address => unreachable,
    };
}

fn write(b: *Block, i: x86.Insn, r: u4, val: Ref) !void {
    const v = try b.mask(val, i.size);
    if (i.size >= 32) {
        b.state[r] = v;
        return;
    }
    const high = highByte(i, r, i.size);
    const slot = if (high) r - 4 else r;
    const mask = if (high) 0xff00 else ir.widthMask(i.size);
    const old = try b.binary(.and_, b.state[slot], try b.imm(~mask));
    b.state[slot] = try b.binary(.or_, old, if (high) try b.binary(.shl, v, try b.imm(8)) else v);
}

fn address(b: *Block, i: x86.Insn, next: u64) !Ref {
    const raw = i.raw;
    var a = try b.imm(@bitCast(raw.disp));
    if (raw.has_sib) {
        const index: u4 = (raw.rexX() << 3) | @as(u4, @truncate((raw.sib >> 3) & 7));
        if (index != 4) {
            const scaled = try b.binary(.shl, b.state[index], try b.imm(raw.sib >> 6));
            a = try b.binary(.add, a, scaled);
        }
        if (raw.sib & 7 != 5 or raw.mod() != 0) {
            const base: u4 = (raw.rexB() << 3) | @as(u4, @truncate(raw.sib & 7));
            a = try b.binary(.add, a, b.state[base]);
        }
    } else if (raw.mod() == 0 and raw.modrm & 7 == 5) {
        const rip = try b.value(.{ .op = .rip, .imm = relocation.index(next) });
        a = try b.binary(.add, rip, try b.binary(.add, a, try b.imm(relocation.offset(next))));
    } else {
        a = try b.binary(.add, a, b.state[raw.rmField()]);
    }
    return b.mask(a, raw.addr_size);
}

fn condition(b: *Block, cc: u4) !Ref {
    // Fuse an immediately preceding CMP into an unsigned comparison. Bias
    // signed inputs by their sign bit so their order is unsigned. The real
    // flags still exist for side exits and any later consumers.
    if (b.comparison) |cmp| {
        if (cmp.at + 1 == b.count) switch (cc) {
            2, 3, 6, 7, 12...15 => {
                var x = cmp.a;
                var y = cmp.b;
                if (cc >= 12) {
                    const bias = try b.imm(@as(u64, 1) << @intCast(cmp.width - 1));
                    x = try b.mask(try b.binary(.add, x, bias), cmp.width);
                    y = try b.mask(try b.binary(.add, y, bias), cmp.width);
                }
                const reverse = cc == 6 or cc == 7 or cc >= 14;
                const lt = if (reverse) try b.binary(.lt, y, x) else try b.binary(.lt, x, y);
                return if (reverse == (cc & 1 != 0)) lt else b.binary(.xor, lt, try b.imm(1));
            },
            else => {},
        };
    }
    const s = &b.state;
    const result = switch (@as(u3, @truncate(cc >> 1))) {
        0 => s[ir.of],
        1 => s[ir.cf],
        2 => s[ir.zf],
        3 => try b.binary(.or_, s[ir.cf], s[ir.zf]),
        4 => s[ir.sf],
        5 => s[ir.pf],
        6 => try b.binary(.xor, s[ir.sf], s[ir.of]),
        7 => try b.binary(.or_, s[ir.zf], try b.binary(.xor, s[ir.sf], s[ir.of])),
    };
    return if (cc & 1 == 0) result else b.binary(.xor, result, try b.imm(1));
}

fn memoryAddress(b: *Block, i: x86.Insn, next: u64) !Ref {
    const va = try address(b, i, next);
    if (i.raw.seg != 5 and i.raw.seg != 6) return va;
    const base = try b.value(.{ .op = if (i.raw.seg == 5) .fs else .gs });
    return b.binary(.add, base, va);
}

fn relative(b: *Block, offset: u64) !Ref {
    const origin = try b.value(.{ .op = .rip, .imm = relocation.index(offset) });
    return b.binary(.add, origin, try b.imm(relocation.offset(offset)));
}

fn alu(b: *Block, i: x86.Insn, a: Ref, v: Ref) !Ref {
    if (i.kind == .cmp) b.comparison = .{ .at = b.count, .a = a, .b = v, .width = i.size };
    const op: ir.Op = switch (i.kind) {
        .and_, .test_ => .and_,
        .or_ => .or_,
        .xor => .xor,
        .inc, .add, .adc => .add,
        .dec, .sub, .cmp, .neg, .sbb => .sub,
        else => unreachable,
    };
    const zero = try b.imm(0);
    const x = if (i.kind == .neg) zero else a;
    const y = switch (i.kind) {
        .neg => a,
        .inc, .dec => try b.imm(1),
        else => v,
    };
    const carry = i.kind == .adc or i.kind == .sbb;
    const s = &b.state;
    const partial = try b.mask(try b.binary(op, x, y), i.size);
    const res = if (carry) try b.mask(try b.binary(op, partial, s[ir.cf]), i.size) else partial;
    if (op == .add or op == .sub) {
        if (i.kind != .inc and i.kind != .dec) {
            const cf = if (op == .add) try b.binary(.lt, partial, x) else try b.binary(.lt, x, y);
            s[ir.cf] = if (carry) try b.binary(.or_, cf, if (op == .add)
                try b.binary(.lt, res, partial)
            else
                try b.binary(.lt, partial, s[ir.cf])) else cf;
        }
        const xy = try b.binary(.xor, x, y);
        const xr = try b.binary(.xor, x, res);
        const other = if (op == .add) try b.binary(.xor, y, res) else xy;
        s[ir.of] = try b.extract(try b.binary(.and_, xr, other), i.size - 1);
        s[ir.af] = try b.extract(try b.binary(.xor, xy, res), 4);
    } else {
        s[ir.cf] = zero;
        s[ir.of] = zero;
        s[ir.af] = zero;
    }
    try integer.resultFlags(b, res, i.size);
    return res;
}

fn probe(b: *Block, va: Ref, size: u8, writing: bool, s: *const ir.Snapshot) !Ref {
    return b.effect(.{ .op = if (writing) .probe_write else .probe_read, .a = va, .imm = size / 8 }, s);
}

fn load(b: *Block, va: Ref, size: u8, s: *const ir.Snapshot) !Ref {
    const host = try probe(b, va, size, false, s);
    return b.effect(.{ .op = .load, .a = host, .imm = size / 8 }, null);
}

fn store(b: *Block, host: Ref, size: u8, val: Ref) !void {
    _ = try b.effect(.{ .op = .store, .a = host, .b = val, .imm = size / 8 }, null);
}

fn locked(b: *Block, i: x86.Insn, next: u64) !void {
    const s = try b.snapshot(next - i.raw.len);
    const va = try memoryAddress(b, i, next);
    const host = try probe(b, va, i.size, true, s);
    const rhs = switch (i.kind) {
        .inc, .dec => try b.imm(1),
        .not_ => try b.imm(ir.widthMask(i.size)),
        else => try read(b, i, i.src, i.size),
    };
    const rmw = ir.Atomic{ .size = i.size, .op = switch (i.kind) {
        .add, .inc, .adc, .xadd => .add,
        .sub, .dec, .sbb => .sub,
        .and_ => .and_,
        .or_ => .or_,
        .xor, .not_ => .xor,
        .xchg => .xchg,
        .cmpxchg => .cmpxchg,
        else => unreachable,
    } };
    const operand = if (i.kind == .adc or i.kind == .sbb) try b.binary(.add, rhs, b.state[ir.cf]) else rhs;
    const acc = if (i.kind == .cmpxchg) try b.mask(b.state[0], i.size) else ir.none;
    const old = try b.effect(.{ .op = .atomic, .imm = @bitCast(rmw), .a = host, .b = operand, .c = acc }, s);
    // The atomic itself is the only memory access. Derive flags from its
    // actual result even when another CPU has already changed the word.
    switch (i.kind) {
        .not_ => {},
        .xchg => try write(b, i, i.src.reg, old),
        .xadd => {
            var op = i;
            op.kind = .add;
            _ = try alu(b, op, old, rhs);
            try write(b, i, i.src.reg, old);
        },
        .cmpxchg => {
            var op = i;
            op.kind = .cmp;
            _ = try alu(b, op, acc, old);
            // A successful 32-bit comparison leaves the high half of RAX alone.
            const before = b.state[0];
            try write(b, i, 0, old);
            b.state[0] = try b.select(b.state[ir.zf], before, b.state[0]);
        },
        else => _ = try alu(b, i, old, rhs),
    }
}

fn destination(b: *Block, value: Ref, s: *const ir.Snapshot, link: ?u64) !void {
    if (link) |to| {
        // A linked destination has already passed the canonical check.
        // Check indirect calls before pushing the return address.
        const expected = try relative(b, to);
        if (value != expected) _ = try b.effect(.{ .op = .check_edge, .a = value, .b = expected }, s);
    } else {
        _ = try b.effect(.{ .op = .check_target, .a = value }, s);
        b.target = value;
    }
}

fn control(b: *Block, field: ir.Control) !Ref {
    return b.value(.{ .op = .control, .imm = @intFromEnum(field) });
}

fn flagsImage(b: *Block) !Ref {
    // Match kwemu's PUSHF mask. Reserved bit 1 is set, RF and VM are clear.
    var mask: u64 = 0x0024_7fd5;
    for (ir.flag_bits) |shift| mask &= ~(@as(u64, 1) << shift);
    const saved = try b.binary(.and_, try control(b, .flags), try b.imm(mask));
    var value = try b.binary(.or_, saved, try b.imm(2));
    for (ir.flag_bits, 16..) |shift, index| {
        const bit = try b.binary(.shl, b.state[index], try b.imm(shift));
        value = try b.binary(.or_, value, bit);
    }
    return value;
}

fn stack(b: *Block, i: x86.Insn, next: u64, link: ?u64) !void {
    const rsp = 4;
    const sp = b.state[rsp];
    const s = try b.snapshot(next - i.raw.len);
    const step = i.size / 8;
    if (i.kind == .push or i.kind == .push_flags or i.kind == .call or i.kind == .indirect) {
        // Even [rsp-8] and call rsp read the old operand before any push.
        const value = if (i.kind == .push_flags)
            try flagsImage(b)
        else if (i.src == .address)
            try load(b, try memoryAddress(b, i, next), i.size, s)
        else if (i.kind == .call and i.src == .imm)
            try relative(b, i.src.imm)
        else
            try read(b, i, i.src, i.size);
        if (i.kind == .call or i.kind == .indirect) {
            try destination(b, value, s, link);
            if (i.kind == .indirect) return;
        }
        const addr = try b.binary(.sub, sp, try b.imm(step));
        const host = try probe(b, addr, i.size, true, s);
        try store(b, host, i.size, if (i.kind == .call) try relative(b, next) else value);
        b.state[rsp] = addr;
        return;
    }
    const val = try load(b, sp, i.size, s);
    if (i.kind == .ret) {
        try destination(b, val, s, link);
        b.state[rsp] = try b.binary(.add, sp, try b.imm(step + i.raw.imm));
    } else {
        b.state[rsp] = try b.binary(.add, sp, try b.imm(step));
        if (i.dst == .address) {
            // POP [rsp + ...] forms the address after advancing RSP.
            // On a bad destination, the snapshot still has the old RSP.
            const host = try probe(b, try memoryAddress(b, i, next), i.size, true, s);
            try store(b, host, i.size, val);
        } else try write(b, i, i.dst.reg, val);
    }
}

// The decoder has proved every direct edge and fall-through. For a
// conditional or dynamic edge, a miss resumes at the original branch.
pub fn along(b: *Block, i: x86.Insn, next: u64, to: u64) !void {
    switch (i.kind) {
        .jump => {},
        .branch => {
            if (i.target == next) return;
            const pred = try condition(b, @truncate(i.raw.op));
            const taken = try b.imm(@intFromBool(to != next));
            // A caller argument or a prior flag-setting instruction can
            // prove this edge even when it crosses a function boundary.
            if (pred == taken) return;
            _ = try b.effect(.{ .op = .check_edge, .a = pred, .b = taken }, try b.snapshot(next - i.raw.len));
        },
        .ret, .call, .indirect => try stack(b, i, next, to),
        else => try instruction(b, i, next),
    }
}

pub fn instruction(b: *Block, i: x86.Insn, next: u64) !void {
    if (i.raw.p_lock or (i.kind == .xchg and i.dst == .address)) return locked(b, i, next);
    const cc: u4 = @truncate(i.raw.op);
    switch (i.kind) {
        .nop => {},
        .branch, .jump => {
            if (i.kind == .branch) {
                b.condition = try condition(b, cc);
                b.taken = i.target;
            } else b.next = i.target;
            if (i.external) {
                // Only the taken path can fault on a noncanonical target.
                const target = try relative(b, i.target);
                const checked = if (i.kind == .branch) try b.select(b.condition, target, try b.imm(0)) else target;
                _ = try b.effect(.{ .op = .check_target, .a = checked }, try b.snapshot(next - i.raw.len));
            }
        },
        .ret, .push, .push_flags, .pop, .call, .indirect => try stack(b, i, next, null),
        .read_control => {
            const field: ir.Control = if (i.raw.op == 0x8c) @enumFromInt((i.raw.modrm >> 3) & 7) else .mxcsr;
            const v = try control(b, field);
            if (i.dst == .address) {
                const s = try b.snapshot(next - i.raw.len);
                const host = try probe(b, try memoryAddress(b, i, next), i.size, true, s);
                try store(b, host, i.size, v);
            } else try write(b, i, i.dst.reg, v);
        },
        .lea => try write(b, i, i.dst.reg, try address(b, i, next)),
        .xmm_move, .xmm_scalar, .xmm_from_gpr, .xmm_to_gpr, .xmm_mask, .xmm_and, .xmm_andn, .xmm_or, .xmm_xor => {
            const va = if (i.raw.isReg()) ir.none else try memoryAddress(b, i, next);
            try xmm.lift(b, i, va, next - i.raw.len);
        },
        else => {
            var host: Ref = ir.none;
            var loaded: Ref = ir.none;
            if (i.dst == .address or i.src == .address) {
                const s = try b.snapshot(next - i.raw.len);
                const va = try memoryAddress(b, i, next);
                if (i.dst == .address and i.kind != .cmp and i.kind != .test_)
                    host = try probe(b, va, i.size, true, s);
                if (i.src == .address or (i.kind != .mov and i.kind != .set))
                    loaded = try load(b, va, if (i.src == .address) i.source_size else i.size, s);
            }
            const a = if (i.dst == .address) loaded else try read(b, i, i.dst, i.size);
            const v = if (i.src == .address) loaded else try read(b, i, i.src, i.source_size);
            const res = switch (i.kind) {
                .set => try condition(b, cc),
                .mov, .movzx => v,
                .movsx => try integer.extend(b, v, i.source_size),
                .bswap => blk: {
                    const reversed = try b.unary(.bswap, v);
                    break :blk if (i.size == 32) try b.binary(.shr, reversed, try b.imm(32)) else reversed;
                },
                .sign_high => try b.binary(.sub, try b.imm(0), try b.extract(v, i.size - 1)),
                .shift => try integer.shift(b, @truncate(i.raw.modrm >> 3), i.size, a, v),
                .imul => (try integer.multiply(b, i.size, if (i.factor) |k| try b.imm(k) else a, v, true)).lo,
                .wide_mul, .wide_imul => {
                    const product = try integer.multiply(b, i.size, a, v, i.kind == .wide_imul);
                    if (i.size == 8) {
                        var pair = i;
                        pair.size = 16;
                        try write(b, pair, 0, product.lo);
                    } else {
                        try write(b, i, 0, product.lo);
                        try write(b, i, 2, product.hi);
                    }
                    return;
                },
                .xchg => blk: {
                    try write(b, i, i.src.reg, a);
                    break :blk v;
                },
                .cmov => try b.select(try condition(b, cc), v, a),
                .not_ => try b.binary(.xor, a, try b.imm(ir.widthMask(i.size))),
                else => try alu(b, i, a, v),
            };
            if (i.kind == .test_ or i.kind == .cmp) return;
            if (i.dst == .address)
                try store(b, host, i.size, res)
            else
                try write(b, i, i.dst.reg, res);
        },
    }
}
