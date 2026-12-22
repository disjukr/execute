/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef EXECUTE_BULK_H
#define EXECUTE_BULK_H
#define EXECUTE_BULK_REQUEST 0xffff0103u
enum { BULK_MOVE=1, BULK_SET, BULK_COMPARE, BULK_FIND_BYTE, BULK_FIND_WORD };
struct bulk_request { uintptr_t first,second; size_t count; };

#ifdef __wasm__
/* Return zero to run the original Wine code. Compare returns 1,2,3 for
 * less, equal, greater so the guest can also distinguish a declined call. */
static unsigned bulk_memory(unsigned kind,uintptr_t address)
{
    struct bulk_request q;
    if (!guest_can_access(address,sizeof(q),READ)) return 0;
    guest_read(&q,address,sizeof(q));
    if (!q.count) return 0;
    // Return index+1, including count+1 for a miss. Zero requests Wine
    // fallback for fragmented ranges and searches ending before a guard.
    if (kind==BULK_FIND_BYTE || kind==BULK_FIND_WORD) {
        // Only searches encode the length in an unsigned return value.
        if (q.count>=UINT32_MAX) return 0;
        if (kind==BULK_FIND_WORD) {
            if (q.first&1) return 0;
            const uint16_t *p=guest_linear(q.first,2*q.count,READ);
            if (!p) return 0;
            for (unsigned i=0;i<q.count;i++) if (p[i]==(uint16_t)q.second) return i+1;
        } else {
            const unsigned char *p=guest_linear(q.first,q.count,READ);
            if (!p) return 0;
            for (unsigned i=0;i<q.count;i++) if (p[i]==(unsigned char)q.second) return i+1;
        }
        return q.count+1;
    }
    unsigned char *a=guest_linear(q.first,q.count,kind==BULK_COMPARE?READ:WRITE);
    if (!a) return 0;
    if (kind==BULK_SET) {
        __builtin_memset(a,(unsigned char)q.second,q.count);
        return 1;
    }
    const unsigned char *b=guest_linear(q.second,q.count,READ);
    if (!b) return 0;
    if (kind==BULK_MOVE) {
        __builtin_memmove(a,b,q.count);
        return 1;
    }
    if (kind!=BULK_COMPARE) return 0;
    size_t i=0;
    while (q.count-i>=sizeof(uint64_t)) {
        uint64_t x,y;
        __builtin_memcpy(&x,a+i,sizeof(x));
        __builtin_memcpy(&y,b+i,sizeof(y));
        if (x!=y) break;
        i+=sizeof(x);
    }
    // Compare the first differing byte in address order, including the tail.
    for (;i<q.count;i++)
        if (a[i]!=b[i]) return a[i]<b[i]?1:3;
    return 2;
}
#else
static unsigned bulk_memory(unsigned kind,const void *first,uintptr_t second,size_t count)
{
    struct bulk_request q={(uintptr_t)first,second,count};
    return GuiRequest(NULL,EXECUTE_BULK_REQUEST,kind,(unsigned *)&q);
}
#endif
#endif
