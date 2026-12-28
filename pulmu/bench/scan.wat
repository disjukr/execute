;; SPDX-License-Identifier: MIT
;; Scan fixed-width records. Both exits from the recorded repeating
;; branch must stay cold for the entire input, including the last read.
(func (export "f") (param i64 i64 i64 i64) (param $budget i64) (result i64)
  (local $key i64) (local $end i64) (local $at i64) (local $found i64) (local $used i64)
  (local $r i64) (local $x i64)
  (local.set $key (i64.load (i64.const 24)))
  (local.set $end (i64.load (i64.const 48)))
  (local.set $at (i64.load (i64.const 88)))
  (loop $more
    (local.set $found (i64.load (call $record (i64.add (local.get $at) (i64.const 24)))))
    (if (i64.eq (local.get $found) (local.get $key)) (then unreachable))
    (local.set $at (i64.add (local.get $at) (i64.const 40)))
    (if (i64.eq (local.get $at) (local.get $end)) (then unreachable))
    (local.set $used (i64.add (local.get $used) (i64.const 7)))
    (br_if $more (i64.lt_u (local.get $used) (local.get $budget))))
  (i64.store (i64.const 72) (i64.sub (local.get $at) (i64.const 32)))
  (i64.store (i64.const 80) (local.get $found))
  (i64.store (i64.const 88) (local.get $at))
  (local.set $r (i64.sub (local.get $at) (local.get $end)))
  (local.set $x (i64.xor (local.get $at) (local.get $end)))
  (i64.store (i64.const 136) (i64.extend_i32_u (i64.lt_u (local.get $at) (local.get $end))))
  (i64.store (i64.const 144) (i64.extend_i32_u
    (i64.eqz (i64.and (i64.popcnt (i64.and (local.get $r) (i64.const 255))) (i64.const 1)))))
  (i64.store (i64.const 152)
    (i64.and (i64.shr_u (i64.xor (local.get $x) (local.get $r)) (i64.const 4)) (i64.const 1)))
  (i64.store (i64.const 160) (i64.extend_i32_u (i64.eqz (local.get $r))))
  (i64.store (i64.const 168) (i64.shr_u (local.get $r) (i64.const 63)))
  (i64.store (i64.const 176) (i64.shr_u
    (i64.and (local.get $x) (i64.xor (local.get $r) (local.get $at))) (i64.const 63)))
  (local.get $used))
