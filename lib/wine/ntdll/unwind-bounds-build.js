// Wine's x64 RtlVirtualUnwind2 accepts stack limits but currently ignores
// them. Its private walker entry checks every stack operand, not just the
// original RSP or final establisher frame. Public RtlVirtualUnwind passes
// no limits and retains the pinned Wine behavior.
function replaceExact(source, old, next, count = 1) {
  if (source.split(old).length !== count + 1)
    throw Error("Unexpected Wine unwind operation: " + old);
  return source.replaceAll(old, next);
}

export function guardStackOperands(helpers, unwind) {
  helpers = replaceExact(helpers,
    'static void interpret_epilog( BYTE *pc, CONTEXT *context, KNONVOLATILE_CONTEXT_POINTERS *ctx_ptr )',
    `static BOOL interpret_epilog( BYTE *pc, CONTEXT *context, KNONVOLATILE_CONTEXT_POINTERS *ctx_ptr,
                              const ULONG_PTR *low, const ULONG_PTR *high )`);
  const start = helpers.indexOf("static BOOL interpret_epilog(");
  let epilog = helpers.slice(start);
  epilog = replaceExact(epilog, "            set_int_reg( context, ctx_ptr, *pc",
    `            if (!readable_stack(low, high, context->Rsp, sizeof(ULONG64))) return FALSE;
            set_int_reg( context, ctx_ptr, *pc`);
  epilog = replaceExact(epilog, "            context->Rip = *(ULONG64 *)context->Rsp;",
    `            if (!readable_stack(low, high, context->Rsp, sizeof(ULONG64))) return FALSE;
            context->Rip = *(ULONG64 *)context->Rsp;`, 2);
  epilog = replaceExact(epilog, "            return;", "            return TRUE;", 2);
  epilog = replaceExact(epilog, "        return;", "        return FALSE;");
  helpers = helpers.slice(0, start) + epilog;

  unwind = replaceExact(unwind,
    '    if (limit_low || limit_high) FIXME( "limits not supported\\n" );',
    `    if (!readable_stack(limit_low, limit_high, context->Rsp, sizeof(ULONG64)))
        return STATUS_BAD_STACK;`);
  unwind = replaceExact(unwind, "                interpret_epilog( (BYTE *)pc, context, ctx_ptr );",
    `                if (!interpret_epilog( (BYTE *)pc, context, ctx_ptr, limit_low, limit_high ))
                    return STATUS_BAD_STACK;`);
  unwind = replaceExact(unwind, "                set_int_reg( context, ctx_ptr, info->opcodes[i].info, (ULONG64 *)context->Rsp );",
    `                if (!readable_stack(limit_low, limit_high, context->Rsp, sizeof(ULONG64)))
                    return STATUS_BAD_STACK;
                set_int_reg( context, ctx_ptr, info->opcodes[i].info, (ULONG64 *)context->Rsp );`);
  unwind = replaceExact(unwind, "                set_int_reg( context, ctx_ptr, info->opcodes[i].info, (ULONG64 *)off );",
    `                if (!readable_stack(limit_low, limit_high, off, sizeof(ULONG64))) return STATUS_BAD_STACK;
                set_int_reg( context, ctx_ptr, info->opcodes[i].info, (ULONG64 *)off );`, 2);
  unwind = replaceExact(unwind, "                set_float_reg( context, ctx_ptr, info->opcodes[i].info, (M128A *)off );",
    `                if (!readable_stack(limit_low, limit_high, off, sizeof(M128A))) return STATUS_BAD_STACK;
                set_float_reg( context, ctx_ptr, info->opcodes[i].info, (M128A *)off );`, 2);
  unwind = replaceExact(unwind, "                context->Rsp = *(ULONG64 *)(context->Rsp + 24);",
    `                if (!readable_stack(limit_low, limit_high, context->Rsp + 24, sizeof(ULONG64)))
                    return STATUS_BAD_STACK;
                context->Rsp = *(ULONG64 *)(context->Rsp + 24);`);
  // The original RSP check covers the leaf's return load; check the two
  // sites whose stack pointer can have moved (machine frame and final pop).
  for (const indent of [16, 8]) {
    const spaces = " ".repeat(indent);
    const old = `\n${spaces}context->Rip = *(ULONG64 *)context->Rsp;`;
    const next = `\n${spaces}if (!readable_stack(limit_low, limit_high, context->Rsp, sizeof(ULONG64)))
${spaces}    return STATUS_BAD_STACK;${old}`;
    unwind = replaceExact(unwind, old, next, indent === 8 ? 2 : 1);
  }
  return { helpers, unwind };
}

export const boundedUnwindHelpers = `
extern BOOL guestCanRead(ULONG_PTR, SIZE_T);
static BOOL readable_stack(const ULONG_PTR *low, const ULONG_PTR *high, ULONG_PTR address, SIZE_T size)
{
    if (!low && !high) return TRUE;
    return low && high && address >= *low && address <= *high &&
           size <= *high - address && guestCanRead(address, size);
}
`;

export const boundedUnwindEntry = `
NTSTATUS WINAPI execute_walk_unwind(ULONG_PTR base, ULONG_PTR pc, RUNTIME_FUNCTION *function,
                                    CONTEXT *context, ULONG_PTR *frame)
{
    ULONG_PTR low = (ULONG_PTR)NtCurrentTeb()->Tib.StackLimit;
    ULONG_PTR high = (ULONG_PTR)NtCurrentTeb()->Tib.StackBase;
    return RtlVirtualUnwind2(UNW_FLAG_NHANDLER, base, pc, function, context, NULL, NULL,
                             frame, NULL, &low, &high, NULL, 0);
}
`;
