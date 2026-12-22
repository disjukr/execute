// SPDX-License-Identifier: GPL-2.0-or-later
const std = @import("std");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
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

fn address(b: *Block, i: x86.Insn, next: u32) !Ref {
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
        const rip = try b.value(.{ .op = .rip });
        a = try b.binary(.add, rip, try b.binary(.add, a, try b.imm(next)));
    } else {
        a = try b.binary(.add, a, b.state[raw.rmField()]);
    }
    return b.mask(a, raw.addr_size);
}

fn condition(b: *Block, cc: u4) !Ref {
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

fn alu(b: *Block, i: x86.Insn, a: Ref, v: Ref) !Ref {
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
    s[ir.zf] = try b.binary(.eq, res, zero);
    s[ir.sf] = try b.extract(res, i.size - 1);
    const pop = try b.unary(.popcnt, try b.mask(res, 8));
    s[ir.pf] = try b.binary(.xor, try b.extract(pop, 0), try b.imm(1));
    return res;
}

pub fn instruction(b: *Block, i: x86.Insn, next: u32) !void {
    const cc: u4 = @truncate(i.raw.op);
    switch (i.kind) {
        .nop => {},
        .branch => {
            b.condition = try condition(b, cc);
            b.taken = i.target;
        },
        .jump => b.next = i.target,
        .lea => try write(b, i, i.dst.reg, try address(b, i, next)),
        .set => try write(b, i, i.dst.reg, try condition(b, cc)),
        else => {
            const a = try read(b, i, i.dst, i.size);
            const v = try read(b, i, i.src, i.source_size);
            const res = switch (i.kind) {
                .mov, .movzx => v,
                .movsx => try b.unary(switch (i.source_size) {
                    8 => .extend8,
                    16 => .extend16,
                    32 => .extend32,
                    else => unreachable,
                }, v),
                .xchg => blk: {
                    try write(b, i, i.src.reg, a);
                    break :blk v;
                },
                .cmov => try b.select(try condition(b, cc), v, a),
                .not_ => try b.binary(.xor, a, try b.imm(ir.widthMask(i.size))),
                else => try alu(b, i, a, v),
            };
            if (i.kind != .test_ and i.kind != .cmp) try write(b, i, i.dst.reg, res);
        },
    }
}
