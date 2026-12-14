/* DirectWrite compares many short names. Compare Wine's primary bytes
 * directly when each input unit yields a normal two-byte weight. An equal
 * primary prefix is conclusive only if all secondary weights match too. */
static int simple_ignorecase_order(const struct sortguid *sortid,
        const WCHAR *left,int n,const WCHAR *right,int m)
{
    if (sortid->except || sortid->compr!=~0u || (sortid->flags & FLAG_HAS_3_BYTE_WEIGHTS)) return 0;
    unsigned differences=0;
    int len=n<m?n:m;
    for (int i=0;i<len;i++) {
        union char_weights a=get_char_weights(left[i],0), b=get_char_weights(right[i],0);
        /* Nonspacing marks, expansions, punctuation, Jamo and the other
         * exceptional scripts need append_weights. PUA has a third byte. */
        if (a.script<SCRIPT_SYMBOL_1 || b.script<SCRIPT_SYMBOL_1 ||
            a.script>=SCRIPT_PUA_FIRST || b.script>=SCRIPT_PUA_FIRST) return 0;
        if (a.script!=b.script) return a.script<b.script?CSTR_LESS_THAN:CSTR_GREATER_THAN;
        if (a.primary!=b.primary) return a.primary<b.primary?CSTR_LESS_THAN:CSTR_GREATER_THAN;
        differences |= a.val^b.val;
    }
    if (n!=m) {
        union char_weights next=get_char_weights(n>m?left[len]:right[len],0);
        if (next.script<SCRIPT_SYMBOL_1) return 0;
        return n<m?CSTR_LESS_THAN:CSTR_GREATER_THAN;
    }
    return (differences & ~((unsigned)(CASE_UPPER|CASE_SUBSCRIPT|CASE_COMPR_6)<<24)) ? 0 : CSTR_EQUAL;
}
