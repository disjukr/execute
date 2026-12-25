;; SPDX-License-Identifier: MIT
;; A single synthetic instruction records its incoming ABI, then jumps to
;; the PC in slot 5. No decoder or compiler is involved in link tests.
(module
  (import "env" "memory" (memory i64 0 262144 shared))
  (func (export "f") (param $frame i64) (param $origin i64) (param $epoch i64)
      (param $arg i64) (param $budget i64) (result i64)
    (i64.store (local.get $frame) (i64.add (i64.load (local.get $frame)) (i64.const 1)))
    (i64.store offset=8 (local.get $frame) (local.get $origin))
    (i64.store offset=16 (local.get $frame) (local.get $epoch))
    (i64.store offset=24 (local.get $frame) (local.get $arg))
    (i64.store offset=32 (local.get $frame) (local.get $budget))
    (i64.store offset=128 (local.get $frame) (i64.load offset=40 (local.get $frame)))
    (i64.store offset=992 (local.get $frame)
      (select (i64.const 0) (i64.const 1) (i64.eq (local.get $budget) (i64.const 1))))
    (i64.const 1))
  (func (export "stop") (param $frame i64) (param i64 i64 i64 i64) (result i64)
    (i64.store offset=992 (local.get $frame) (i64.const 25))
    (i64.const 0))
  (func (export "all") (param $frame i64) (param i64 i64 i64) (param $budget i64) (result i64)
    (i64.store offset=992 (local.get $frame) (i64.const 0))
    (local.get $budget)))
