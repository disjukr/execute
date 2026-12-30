;; SPDX-License-Identifier: MIT
;; Starting at the outer function's prologue. The incoming return word
;; at s+112 belongs to the previous caller and is never overwritten.
(local.set $n (i64.const 47))
(local.set $sp (i64.sub (i64.load (i64.const 32)) (i64.const 64)))
(local.set $s (call $stack (i64.sub (local.get $sp) (i64.const 48))))
(local.set $bp (i64.add (local.get $sp) (i64.const 40)))
(local.set $obj (i64.load (i64.const 8)))
(local.set $stream (i64.load (i64.const 16)))
(i64.store offset=104 (local.get $s) (i64.load (i64.const 40)))
(i64.store offset=120 (local.get $s) (i64.load (i64.const 24)))
(i64.store offset=128 (local.get $s) (i64.load (i64.const 48)))
(i64.store offset=136 (local.get $s) (i64.load (i64.const 56)))
(i64.store offset=144 (local.get $s) (i64.load (i64.const 112)))
