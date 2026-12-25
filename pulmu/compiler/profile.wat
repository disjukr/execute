;; SPDX-License-Identifier: MIT
;; One read-only callback with the same representation on both MoonBit
;; targets. This table belongs to the compiler. It never contains CPU
;; entries. Background and AOT compilers leave it empty.
(module
  (type $query (func (param i64 i64 i32) (result i64)))
  (table $reader 1 1 funcref)
  (func (export "connectProfile") (param $read funcref)
    (table.set $reader (i32.const 0) (local.get $read)))
  (func (export "readProfile") (param $root i64) (param $pc i64) (param $field i32) (result i64)
    (call_indirect $reader (type $query) (local.get $root) (local.get $pc)
      (local.get $field) (i32.const 0))))
