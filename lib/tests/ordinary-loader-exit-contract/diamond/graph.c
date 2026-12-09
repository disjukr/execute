/* SPDX-License-Identifier: GPL-2.0-or-later */
typedef unsigned long DWORD;
#define EXPORT __declspec(dllexport)
#define IMPORT __declspec(dllimport)

static int ready;

#if defined(LEAF)
static int attach_count;
static int sequence;
EXPORT int DiamondDReady(void) { return ready; }
EXPORT int DiamondDAttachCount(void) { return attach_count; }
EXPORT int DiamondDTicket(void) { return ready ? ++sequence : 0; }
#elif defined(ROOT)
IMPORT int DiamondBReady(void);
IMPORT int DiamondCReady(void);
IMPORT int DiamondBTicket(void);
IMPORT int DiamondCTicket(void);
EXPORT int DiamondRootStep(void)
{
    if (!ready) return 0;
    /* Use statements: argument evaluation order must not matter. */
    int b = DiamondBTicket();
    int c = DiamondCTicket();
    return b * 100 + c;
}
#else
IMPORT int DiamondDReady(void);
IMPORT int DiamondDTicket(void);
#if defined(BRANCH_B)
EXPORT int DiamondBReady(void) { return ready; }
EXPORT int DiamondBTicket(void) { return ready ? DiamondDTicket() : 0; }
#elif defined(BRANCH_C)
EXPORT int DiamondCReady(void) { return ready; }
EXPORT int DiamondCTicket(void) { return ready ? DiamondDTicket() : 0; }
#else
#error Specify a diamond node
#endif
#endif

int Entry(void *module, DWORD reason, void *reserved)
{
    (void)module;
    (void)reserved;
    if (reason != 1) return 1;
    if (ready) return 0;
#if defined(ROOT)
    if (!DiamondBReady() || !DiamondCReady()) return 0;
#elif defined(LEAF)
    ++attach_count;
#else
    if (!DiamondDReady()) return 0;
#endif
    ready = 1;
    return 1;
}
