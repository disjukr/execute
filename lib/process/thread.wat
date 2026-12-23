(module
  (global $state (export "threadState") (mut i64) (i64.const 0))
  (func (export "current") (result i64)
    global.get $state)
  (func (export "setCurrent") (param i64)
    local.get 0
    global.set $state)

  (type $jit (func (param i64 i64 i64 i64) (result i64)))
  ;; Each worker sizes its own table from the shared decoder.
  (table (export "jitTable") 0 funcref)
  ;; Standalone CPUs are local to this worker, with separate modes for
  ;; x64 and x86 and for each host threading guarantee.
  (table $chains (export "pulmuChains") 4 funcref)
  (func (export "chainPulmu") (param i32 i64 i64 i64 i64) (result i64)
    local.get 0
    table.get $chains
    ref.is_null
    if
      i64.const 0
      return
    end
    local.get 1
    local.get 2
    local.get 3
    local.get 4
    local.get 0
    call_indirect $chains (type $jit))
  ;; Function translations are indexed independently from decoded blocks.
  (type $pulmu (func (param i64 i64 i64 i64 i64 i64 i64) (result i64)))
  (table $functions (export "pulmuTable") 0 funcref)
  (func (export "callPulmu") (param i32 i64 i64 i64 i64 i64 i64 i64) (result i64)
    local.get 1
    local.get 2
    local.get 3
    local.get 4
    local.get 5
    local.get 6
    local.get 7
    local.get 0
    call_indirect $functions (type $pulmu))
  (func (export "callJit") (param i32 i64 i64 i64 i64) (result i64)
    local.get 1
    local.get 2
    local.get 3
    local.get 4
    local.get 0
    call_indirect (type $jit)))
