/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_fake_profiles.c - the fixtures of the fake backend: made-up examples
 * shaped like parts we have seen, with synthetic values; they are not
 * measurements.  They are test data: this file is linked into the test
 * builds of libnvkms and of its tool (make NVKMS_FAKE_FIXTURES=<this file>)
 * and into no installed library.
 *
 * The first GPU has a display: a disp with three connectors (two with a
 * display attached, one without), two heads and an EDID that names its
 * manufacturer and its product.  The second GPU has a disp without a
 * connector: a GPU that computes and does not display.
 */
#include <stdint.h>

#include "nvkms_fake_priv.h"

/* The EDID of the made-up display: 128 bytes, the checksum at the end.
 * It names the manufacturer "DEL" (bytes 8 and 9), the product code 0x1234
 * (bytes 10 and 11), the serial 0x00012345 (bytes 12 to 15), the week 12
 * and the year 2016 (bytes 16 and 17), the preferred timing of 1920x1080 at
 * 60 Hz (bytes 54 to 71), the name "DELL U2415" (bytes 72 to 89) and the
 * serial string "12345" (bytes 90 to 107). */
static const uint8_t edid_display[] =
	"\x00\xff\xff\xff\xff\xff\xff\x00\x10\xac\x34\x12\x45\x23\x01\x00"
	"\x0c\x1a\x01\x04\x80\x34\x1d\x78\x55\xa9\xbd\xa9\x12\x35\x40\x50"
	"\x27\x00\x1e\x78\x8a\x00\x71\x4f\x71\x4f\x71\x4f\x71\x4f\x71\x4f"
	"\x71\x4f\x71\x4f\x71\x4f\xc0\x43\x02\x80\x07\x18\x01\x58\x2c\x38"
	"\x04\x2d\x04\x09\x0f\x02\x28\x01\x00\x00\x00\xfc\x00\x44\x45\x4c"
	"\x4c\x20\x55\x32\x34\x31\x35\x0a\x00\x00\x00\x00\x00\xff\x00\x31"
	"\x32\x33\x34\x35\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xfd"
	"\x00\x32\x4f\x00\x0a\x20\x0a\x20\x0a\x20\x01\x01\x00\x00\x00\x68";

/* The modes of the made-up display: the preferred one and one more from the
 * EDID, and one from the built-in modes of the driver. */
static const nvkms_fake_mode modes_display[] = {
	{ .width = 1920, .height = 1080, .pixel_clock_hz = 148500000,
	  .refresh_mhz = 60000, .preferred = 1,
	  .source = NVKMS_MODE_SOURCE_EDID, .name = "1920x1080" },
	{ .width = 1920, .height = 1080, .pixel_clock_hz = 74250000,
	  .refresh_mhz = 50000, .preferred = 0,
	  .source = NVKMS_MODE_SOURCE_EDID, .name = "1920x1080" },
	{ .width = 1280, .height = 1024, .pixel_clock_hz = 108000000,
	  .refresh_mhz = 60000, .preferred = 0,
	  .source = NVKMS_MODE_SOURCE_VESA, .name = "1280x1024" },
};

/* The head mask of a connector: the bits of the heads of the disp it can
 * drive. */
#define NVKMS_FAKE_HEAD_0	0x1
#define NVKMS_FAKE_HEAD_1	0x2

/* The connectors of the first disp: the first one drives a display with an
 * EDID, the second one drives a display that reports no EDID, and the third
 * one drives nothing. */
static const nvkms_fake_connector connectors_display[] = {
	{ .handle = 1, .type = NVKMS_CONN_TYPE_DP,
	  .signal_format = NVKMS_SIG_FORMAT_DP, .connected = 1,
	  .dpy_id = 1, .head_mask = NVKMS_FAKE_HEAD_0,
	  .edid_size = sizeof(edid_display) - 1, .edid = edid_display,
	  .edid_valid = 1, .nmode = sizeof(modes_display) / sizeof(modes_display[0]),
	  .mode = modes_display },
	{ .handle = 2, .type = NVKMS_CONN_TYPE_DP,
	  .signal_format = NVKMS_SIG_FORMAT_DP, .connected = 1,
	  .dpy_id = 2, .head_mask = NVKMS_FAKE_HEAD_0 | NVKMS_FAKE_HEAD_1 },
	{ .handle = 3, .type = NVKMS_CONN_TYPE_HDMI,
	  .signal_format = NVKMS_SIG_FORMAT_TMDS, .connected = 0,
	  .dpy_id = 0, .head_mask = 0x0 },
};

static const nvkms_fake_disp disps_display[] = {
	{ .handle = 1, .gpu_string = "fake gpu 0", .nhead = 2,
	  .nconn = sizeof(connectors_display) / sizeof(connectors_display[0]),
	  .conn = connectors_display },
};

/* The second GPU: a disp with no connector at all. */
static const nvkms_fake_disp disps_compute[] = {
	{ .handle = 2, .gpu_string = "fake gpu 1", .nconn = 0, .conn = NULL },
};

static const nvkms_fake_gpu gpus[] = {
	/* The instances run against the listing order, as RM may report them. */
	{ .rm_gpu_id = 0, .rm_device_instance = 1,
	  .name = "made-up display adapter",
	  .uuid = "GPU-00000000-0000-4000-8000-0000000000a1",
	  .ndisp = sizeof(disps_display) / sizeof(disps_display[0]),
	  .disp = disps_display },
	{ .rm_gpu_id = 1, .rm_device_instance = 0,
	  .name = "made-up compute adapter",
	  .uuid = "GPU-00000000-0000-4000-8000-0000000000a2",
	  .ndisp = sizeof(disps_compute) / sizeof(disps_compute[0]),
	  .disp = disps_compute },
};

const nvkms_fake_gpu *const nvkms_fake_gpus = gpus;
const unsigned nvkms_fake_gpu_total = sizeof(gpus) / sizeof(gpus[0]);
/* The version the made-up driver speaks: the one this library is built
 * for, so the handshake succeeds. */
const char *const nvkms_fake_driver_version = NVKMS_BUILT_FOR_VERSION;
