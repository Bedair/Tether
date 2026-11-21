/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Demo sensor (/dev/demo_sensor): devctl commands and their data. Portable header: the values are
 * written out so the policy parser can resolve the names on any host; demo_sensor.c checks at compile
 * time that they equal the QNX __DIOT/__DIOF/__DION encodings.
 */
#ifndef TETHER_DEMO_SENSOR_H
#define TETHER_DEMO_SENSOR_H

#include <stdint.h>

struct demo_sensor_stats {
    uint32_t reads;        /* read() calls served */
    uint32_t devctls;      /* devctl() calls served */
    uint32_t rate_hz;      /* simulated sample rate */
    int32_t  last_milli_c; /* last reading, milli-degrees Celsius */
};

/* class _DCMD_MISC (0x05) */
#define DCMD_DEMO_SET_RATE  0x80040561u /* __DIOT(_DCMD_MISC, 0x61, uint32_t): 1..1000 Hz */
#define DCMD_DEMO_GET_STATS 0x40100562u /* __DIOF(_DCMD_MISC, 0x62, struct demo_sensor_stats) */
#define DCMD_DEMO_RESET     0x00000563u /* __DION(_DCMD_MISC, 0x63): zero the counters */
#define DCMD_DEMO_CALIBRATE 0x80040564u /* __DIOT(_DCMD_MISC, 0x64, int32_t): offset in milli-C */

#endif
