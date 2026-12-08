/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>

static uint64_t expected(uint64_t prior,unsigned type,unsigned condition)
{
    unsigned field=0;
    type&=255;
    if (!type) return prior;
    while (type>1) {type>>=1; ++field;}
    return prior | ((uint64_t)(condition%8)<<(field*3));
}

unsigned start(void)
{
    HMODULE module=GetModuleHandleW(L"kernelbase.dll");
    FARPROC by_name=module ? GetProcAddress(module,"VerSetConditionMask") : NULL;
    if (!by_name || by_name!=(FARPROC)VerSetConditionMask ||
        by_name!=GetProcAddress(module,(const char *)73)) return 174;
    SetLastError(0x1357);
    /* Zero and unrecognized types are unchanged. Unknown condition high
     * bits are truncated; a recognized slot is ORed, not overwritten. */
    if (VerSetConditionMask(UINT64_C(0xfedcba9876543210),0xffff0000,0xff)!=
          UINT64_C(0xfedcba9876543210) ||
        VerSetConditionMask(2,VER_MINORVERSION,5)!=7 ||
        VerSetConditionMask(7,VER_MINORVERSION,0)!=7 ||
        VerSetConditionMask(0,VER_MINORVERSION|VER_PRODUCT_TYPE,VER_OR)!=(UINT64_C(7)<<21))
        return 175;
    for (unsigned condition=0;condition<256;++condition) {
        for (unsigned type=0;type<256;++type) {
            const uint64_t prior=UINT64_C(0xfeda987600000000) |
                ((condition&1) ? UINT64_C(0x0000000000249249) : 0);
            const DWORD supplied=type | ((type&1) ? 0x80420100u : 0);
            if (VerSetConditionMask(prior,supplied,(BYTE)condition)!=expected(prior,type,condition))
                return 176;
        }
    }
    return GetLastError()==0x1357 ? 42 : 177;
}
