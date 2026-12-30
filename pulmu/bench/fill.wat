;; SPDX-License-Identifier: MIT
;; One back edge per byte. The verifier checks the count, direction,
;; segment and every destination page before substituting its bias.
(func (export "f") (param i64 i64 i64 i64) (param $n i64) (result i64)
  (local $left i64) (local $di i32) (local $value i32) (local $chunk i64)
  (local.set $left (local.get $n))
  (local.set $di (i32.load (i64.const 56)))
  (local.set $value (i32.load8_u (i64.const 0)))
  (loop $page
    (local.set $chunk (i64.sub (i64.const 4096)
      (i64.extend_i32_u (i32.and (local.get $di) (i32.const 4095)))))
    (if (i64.lt_u (local.get $left) (local.get $chunk))
      (then (local.set $chunk (local.get $left))))
    (memory.fill (call $fillPage (i64.extend_i32_u (local.get $di)))
      (local.get $value) (local.get $chunk))
    (local.set $di (i32.add (local.get $di) (i32.wrap_i64 (local.get $chunk))))
    (br_if $page (i64.ne (local.tee $left
      (i64.sub (local.get $left) (local.get $chunk))) (i64.const 0))))
  (i64.store (i64.const 56) (i64.extend_i32_u (local.get $di)))
  (i64.store (i64.const 8)
    (i64.sub (i64.load32_u (i64.const 8)) (local.get $n)))
  (local.get $n))
