#include <stdint.h>
static volatile uintptr_t relocation = (uintptr_t)&relocation;
#ifndef LEAF
__declspec(dllimport) unsigned HelperValue(void);
static unsigned visits, payload;
unsigned Entry(void *module,unsigned reason,void *reserved)
{
    if (reason == 1)
    {
        ++visits;
        payload = IMAGE_VALUE + HelperValue();
    }
    return relocation == (uintptr_t)&relocation;
}
unsigned Observe(void) { return visits * 10000 + payload; }
#else
unsigned Entry(void *module,unsigned reason,void *reserved)
{
    return relocation == (uintptr_t)&relocation;
}
unsigned HelperValue(void) { return relocation == (uintptr_t)&relocation ? IMAGE_VALUE : 0; }
#endif
