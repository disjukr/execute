/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef EXECUTE_WARP_KMT_ABI_H
#define EXECUTE_WARP_KMT_ABI_H

#include <stdint.h>

enum {
    EXECUTE_WARP_LUID=0x57415250,
    EXECUTE_WARP_VENDOR_ID=0x1414,
    EXECUTE_WARP_DEVICE_ID=0x8c,
};

struct execute_warp_open_adapter {
    uint32_t luid_low,luid_high,handle;
};

#endif
