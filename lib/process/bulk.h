/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef EXECUTE_BULK_H
#define EXECUTE_BULK_H
#define EXECUTE_BULK_REQUEST 0xffff0103u
enum { BULK_MOVE=1, BULK_SET, BULK_COMPARE };
struct bulk_request { uintptr_t first,second; size_t count; };

#ifdef __wasm__
/* Return zero to run the original Wine code. Compare returns 1,2,3 for
 * less, equal, greater so the guest can also distinguish a declined call. */
static unsigned bulk_memory(unsigned kind,uintptr_t address)
{
    struct bulk_request q;
    if (!guest_can_access(address,sizeof(q),READ)) return 0;
    guest_read(&q,address,sizeof(q));
    if (!q.count || q.count>16*1024*1024) return 0;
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
    for (size_t i=0;i<q.count;i++)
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
