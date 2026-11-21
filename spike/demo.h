/* SPDX-License-Identifier: Apache-2.0 */
/* M0 spike: devctl commands of the demo device (spike/demo_dev.c). */
#ifndef SPIKE_DEMO_H
#define SPIKE_DEMO_H

#include <stdint.h>
#include <devctl.h>

struct demo_stats {
    uint32_t reads;
    uint32_t devctls;
    uint32_t rate_hz;
    uint32_t last_value;
};

struct demo_echo {
    char text[64];
};

#define DCMD_DEMO_SET_RATE  __DIOT(_DCMD_MISC, 0x51, uint32_t)
#define DCMD_DEMO_GET_STATS __DIOF(_DCMD_MISC, 0x52, struct demo_stats)
#define DCMD_DEMO_ECHO      __DIOTF(_DCMD_MISC, 0x53, struct demo_echo) /* returns text upper-cased */

#endif
