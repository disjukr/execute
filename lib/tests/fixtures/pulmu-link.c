/* SPDX-License-Identifier: MIT */
// KernelBase's SID accessors call SetLastError before returning a field
// address. Check both parts of that contract on every iteration.
#define IMPORT __declspec(dllimport)
IMPORT void SetLastError(unsigned);
IMPORT unsigned GetLastError(void);
IMPORT void *GetSidIdentifierAuthority(void *);
IMPORT unsigned char *GetSidSubAuthorityCount(void *);
IMPORT unsigned *GetSidSubAuthority(void *, unsigned);

static _Alignas(4) unsigned char sid[16] = {1,2,0,0,0,0,0,5,32,0,0,0,33,0,0,0};

int start(void) {
    for (unsigned i = 0; i < 100000; ++i) {
        SetLastError(i+1);
        if (GetSidIdentifierAuthority(sid) != sid+2 || GetLastError()) return 1;
        SetLastError(i+1);
        if (GetSidSubAuthorityCount(sid) != sid+1 || GetLastError()) return 2;
        SetLastError(i+1);
        if ((unsigned char *)GetSidSubAuthority(sid,i&1) != sid+8+4*(i&1) || GetLastError()) return 3;
    }
    return 42;
}
