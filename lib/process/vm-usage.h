#ifndef EXECUTE_VM_USAGE_H
#define EXECUTE_VM_USAGE_H

#include <stdint.h>

/* Guest-visible page residency and private commit, in bytes. */
struct vm_usage {
    uint64_t resident, peak_resident, private_commit, peak_private_commit;
};

#endif
