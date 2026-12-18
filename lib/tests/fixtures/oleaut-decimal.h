/* The CLR imports VarDecFromR8 by ordinal. Exercise the live ABI, including
 * a by-value double on the PE32 stack, and the Wine arithmetic it feeds. */
static void check_automation_decimal(HMODULE ole)
{
    __typeof__(&VarDecFromR8) from=(void *)GetProcAddress(ole,MAKEINTRESOURCEA(194));
    __typeof__(&VarR8FromDec) to=(void *)GetProcAddress(ole,"VarR8FromDec");
    __typeof__(&VarDecFromI4) integer=(void *)GetProcAddress(ole,"VarDecFromI4");
    __typeof__(&VarDecMul) mul=(void *)GetProcAddress(ole,"VarDecMul");
    __typeof__(&VarDecRound) round_dec=(void *)GetProcAddress(ole,"VarDecRound");
    if (!from || !to || !integer || !mul || !round_dec ||
        (FARPROC)from!=GetProcAddress(ole,"VarDecFromR8")) ExitProcess(171);
    DECIMAL left={0}, right={0}, result={0};
    double value;
    if (from(-12.375,&left)!=S_OK || left.sign!=DECIMAL_NEG ||
        to(&left,&value)!=S_OK || value!=-12.375) ExitProcess(172);
    if (integer(8,&right)!=S_OK || mul(&left,&right,&result)!=S_OK ||
        to(&result,&value)!=S_OK || value!=-99) ExitProcess(173);
    if (from(12.875,&left)!=S_OK || round_dec(&left,0,&result)!=S_OK ||
        to(&result,&value)!=S_OK || value!=13) ExitProcess(174);
    if (from(1.0e40,&left)!=DISP_E_OVERFLOW) ExitProcess(175);
    left.scale=29;
    if (to(&left,&value)!=E_INVALIDARG) ExitProcess(176);
}
