;; SPDX-License-Identifier: MIT
;; Encode one finite normal or signed zero in a popped x87 cell.
(func $extended (param $slot i64) (param $value f32)
  (local $bits i64) (local $nonzero i32)
  (local.set $bits (i64.reinterpret_f64 (f64.promote_f32 (local.get $value))))
  (local.set $nonzero (f32.ne (local.get $value) (f32.const 0)))
  (i64.store (local.get $slot)
    (select (i64.or (i64.shl (local.get $bits) (i64.const 11)) (i64.const 0x8000000000000000))
            (i64.const 0) (local.get $nonzero)))
  (i64.store offset=8 (local.get $slot) (i64.or
    (i64.and (i64.shr_u (local.get $bits) (i64.const 48)) (i64.const 0x8000))
    (select (i64.add (i64.and (i64.shr_u (local.get $bits) (i64.const 52)) (i64.const 2047))
                     (i64.const 15360)) (i64.const 0) (local.get $nonzero)))))
