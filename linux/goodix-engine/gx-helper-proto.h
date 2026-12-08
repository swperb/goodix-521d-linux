/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Protocol between libfprint's goodixtls52xd driver and goodix-engine-helper.
 * See gx-helper.c for the message layout. Shared by both sides. */
#pragma once

enum {
    GX_CMD_INIT = 1,
    GX_CMD_ENROLL_START = 2,
    GX_CMD_ENROLL_ADD = 3,
    GX_CMD_ENROLL_FINISH = 4,
    GX_CMD_IDENTIFY = 5,
};

enum {
    GX_ST_OK = 0,
    GX_ST_ERROR = -1,
    GX_ST_RETRY_BAD = 1,       /* no usable image: press again */
    GX_ST_RETRY_COVERAGE = 2,  /* finger not covering the sensor */
    GX_ST_RETRY_QUALITY = 3,   /* image too poor */
    GX_ST_RETRY_SIMILAR = 4,   /* enrol: same spot as before, move the finger */
};

#define GX_FRAME_PIXELS (64 * 80)