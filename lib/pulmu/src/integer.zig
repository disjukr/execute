// SPDX-License-Identifier: GPL-2.0-or-later
//! Keep values and individual flags separate. A following comparison can
//! make the high half of a product, the outgoing carry, or parity dead.
const ir = @import("ir.zig");
const Block = ir.Block;
const Ref = ir.Ref;

pub fn extend(b: *Block, v: Ref, width: u8) !Ref {
    if (width == 64) return v;
    return b.unary(switch (width) {
        8 => .extend8,
        16 => .extend16,
        32 => .extend32,
        else => unreachable,
    }, v);
}

pub fn resultFlags(b: *Block, v: Ref, width: u8) !void {
    b.state[ir.zf] = try b.binary(.eq, v, try b.imm(0));
    b.state[ir.sf] = try b.extract(v, width - 1);
    const pop = try b.unary(.popcnt, try b.mask(v, 8));
    b.state[ir.pf] = try b.binary(.xor, try b.extract(pop, 0), try b.imm(1));
}

// Only the high limbs carry a sign. Collect cross-product carries
// from their low halves before adding the upper halves.
fn highProduct(b: *Block, a: Ref, v: Ref, signed: bool) !Ref {
    const n = try b.imm(32);
    const right: ir.Op = if (signed) .sar else .shr;
    const ah = try b.binary(right, a, n);
    const al = try b.mask(a, 32);
    const vh = try b.binary(right, v, n);
    const vl = try b.mask(v, 32);
    const x = try b.binary(.mul, ah, vl);
    const y = try b.binary(.mul, vh, al);
    const lo = try b.binary(.shr, try b.binary(.mul, al, vl), n);
    const mid = try b.binary(.add, try b.mask(x, 32), try b.mask(y, 32));
    const carry = try b.binary(.shr, try b.binary(.add, mid, lo), n);
    const hi = try b.binary(.add, try b.binary(right, x, n), try b.binary(right, y, n));
    return b.binary(.add, try b.binary(.add, hi, carry), try b.binary(.mul, ah, vh));
}

const Product = struct { lo: Ref, hi: Ref };

pub fn multiply(b: *Block, width: u8, lhs: Ref, rhs: Ref, signed: bool) !Product {
    const a = if (signed) try extend(b, lhs, width) else lhs;
    const v = if (signed) try extend(b, rhs, width) else rhs;
    const lo = try b.binary(.mul, a, v);
    const hi = if (width == 64)
        try highProduct(b, a, v, signed)
    else
        try b.binary(.shr, lo, try b.imm(width));
    const fits = if (!signed)
        try b.binary(.eq, hi, try b.imm(0))
    else if (width == 64)
        try b.binary(.eq, hi, try b.binary(.sar, lo, try b.imm(63)))
    else
        try b.binary(.eq, try extend(b, lo, width), lo);
    b.state[ir.cf] = try b.binary(.xor, fits, try b.imm(1));
    b.state[ir.of] = b.state[ir.cf];
    return .{ .lo = lo, .hi = hi };
}

pub fn shift(b: *Block, kind: u3, width: u8, a: Ref, raw: Ref) !Ref {
    const count = try b.mask(raw, if (width == 64) 6 else 5);
    if (b.constant(count) == 0) return a;
    const old = b.state;
    const one = try b.imm(1);
    const zero = try b.imm(0);
    const bits = try b.imm(width);
    const top = width - 1;
    var v: Ref = undefined;
    var cf: Ref = undefined;
    var of: Ref = undefined;
    if (kind < 4) {
        const left = kind & 1 == 0;
        const forward: ir.Op = if (left) .shl else .shr;
        const backward: ir.Op = if (left) .shr else .shl;
        const carry = kind >= 2;
        // RCL/RCR rotate width+1 bits. A masked count never exceeds 31
        // for the byte and word forms, so at most three reductions suffice.
        var n = count;
        if (carry) {
            if (width < 32) {
                const period = try b.imm(width + 1);
                for (0..31 / (width + 1)) |_| {
                    n = try b.select(try b.binary(.lt, n, period), n, try b.binary(.sub, n, period));
                }
            }
        } else n = try b.binary(.and_, count, try b.imm(top));
        const inv = try b.binary(.sub, bits, n);
        const shifted = try b.binary(forward, a, n);
        const wrap = try b.binary(backward, a, inv);
        if (carry) {
            // Split the wrap shift in two to avoid a Wasm shift by 64.
            const insert = try b.binary(.shl, old[ir.cf], if (left) try b.binary(.sub, n, one) else inv);
            const combined = try b.binary(.or_, shifted, try b.binary(.or_, insert, try b.binary(backward, wrap, one)));
            v = try b.select(n, try b.mask(combined, width), a);
            cf = try b.select(n, try b.extract(wrap, if (left) 0 else top), old[ir.cf]);
        } else {
            v = try b.mask(try b.binary(.or_, shifted, wrap), width);
            cf = try b.extract(v, if (left) 0 else top);
        }
        of = try b.binary(.xor, try b.extract(v, top), if (left) cf else try b.extract(v, top - 1));
    } else {
        const prev = try b.binary(.sub, count, one);
        const op: ir.Op = switch (kind) {
            4, 6 => .shl,
            5 => .shr,
            7 => .sar,
            else => unreachable,
        };
        const x = if (op == .sar) try extend(b, a, width) else a;
        v = try b.mask(try b.binary(op, x, count), width);
        cf = try b.extract(try b.binary(op, x, prev), if (op == .shl) top else 0);
        of = switch (op) {
            .shl => try b.binary(.xor, try b.extract(v, top), cf),
            .shr => try b.extract(a, top),
            else => zero,
        };
        try resultFlags(b, v, width);
        b.state[ir.af] = zero;
        for ([_]usize{ ir.zf, ir.sf, ir.pf, ir.af }) |i|
            b.state[i] = try b.select(count, b.state[i], old[i]);
    }
    // Match kwemu's choice for undefined OF on counts greater than one.
    const overflow = try b.binary(.and_, try b.binary(.eq, count, one), of);
    b.state[ir.of] = try b.select(count, overflow, old[ir.of]);
    b.state[ir.cf] = try b.select(count, cf, old[ir.cf]);
    return v;
}
