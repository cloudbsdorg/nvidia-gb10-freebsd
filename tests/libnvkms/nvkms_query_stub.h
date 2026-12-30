/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvkms_query_stub.h - the state of the ioctl and allocator stub that
 * nvkms_query_test.c steers: where an allocation fails, what the device
 * allocation answers, how many displays, heads and modes it reports.
 */
#ifndef NVKMS_QUERY_STUB_H
#define NVKMS_QUERY_STUB_H

#include <stdbool.h>
#include <stdint.h>

#include <nvkms-api.h>
#include <nvkms-ioctl.h>
#include <nvkms/nvkms_info.h>

enum {
	FAIL_DISP_ALLOCATION = 1,
	FAIL_CONNECTOR_ALLOCATION,
	FAIL_HEAD_ALLOCATION,
	FAIL_MODE_ALLOCATION,
};

enum {
	FIRST_DISPLAY = 1U << 0,
	SECOND_DISPLAY = 1U << 1,
	HEAD_COUNT = 3,
	SHARED_HEAD = 1U << 0,
	SECOND_CONNECTOR = 2,
	DRIVER_CONTROL_BYTE = 0x1b,
	LAST_HEAD_INDEX = NVKMS_MAX_HEADS - 1,
};

enum allocation_reply {
	ALLOCATION_OK,
	ALLOCATION_VERSION_REFUSED,
	ALLOCATION_BAD_REQUEST,
	ALLOCATION_NO_REPLY,
};

extern unsigned fail_at, allocations, frees, live_allocations;
extern NvBool console_hotplug;
extern bool mismatched_connector;
extern uint32_t fail_request;
extern uint32_t head_mask;
enum excess_kind { NORMAL, DISPS, CONNECTORS, EDID_SIZE, MODES };
extern enum excess_kind excess;
extern enum allocation_reply allocation_reply;
extern unsigned head_count;
extern unsigned disconnected_mode_queries;

#endif
