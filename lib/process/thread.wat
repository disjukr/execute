(module
  (global $state (export "threadState") (mut i64) (i64.const 0))
  (func (export "current") (result i64)
    global.get $state)
  (func (export "setCurrent") (param i64)
    local.get 0
    global.set $state)

  (type $jit (func (param i64 i64 i64 i64) (result i64)))
  ;; Worker-local chains for x86 and x64 in single- and multi-threaded mode.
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
    call_indirect $chains (type $jit)))
