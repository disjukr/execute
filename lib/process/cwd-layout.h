#ifndef EXECUTE_CWD_LAYOUT_H
#define EXECUTE_CWD_LAYOUT_H
/* AMD64 PEB/RTL_USER_PROCESS_PARAMETERS fields used by both guest PE code
 * and the emulated process host. Validated against our pinned Wine structs. */
#define GUEST_CWD_CAPACITY 260
#define GUEST_PEB_PROCESS_PARAMETERS 0x20
#define GUEST_PEB_FAST_LOCK 0x38
#define GUEST_PARAMETERS_CURRENT_DIRECTORY 0x38
#endif
