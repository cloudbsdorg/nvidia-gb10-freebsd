/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvkms_query_stub.c - the local ioctl and allocator stub of nvkms_query_test.c:
 * calloc, free and ioctl are wrapped (the test links with --wrap), so an
 * allocation can fail at a chosen place and the device answers as scripted.
 */
#include <sys/param.h>
#include <sys/ioccom.h>

#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <nvrm/nvrm_device.h>

#include "nvkms_query_stub.h"

unsigned fail_at, allocations, frees, live_allocations;
NvBool console_hotplug;
bool mismatched_connector;
uint32_t fail_request, head_mask = SHARED_HEAD;
enum excess_kind excess;
unsigned head_count = HEAD_COUNT;
unsigned disconnected_mode_queries;

enum allocation_reply allocation_reply;

void *__real_calloc(size_t, size_t);
void __real_free(void *);

void *
__wrap_calloc(size_t n, size_t width)
{
	void *mem;

	if (++allocations == fail_at)
		return (NULL);
	mem = __real_calloc(n, width);
	if (mem != NULL)
		live_allocations++;
	return (mem);
}

void
__wrap_free(void *mem)
{
	if (mem != NULL) {
		assert(live_allocations > 0);
		live_allocations--;
	}
	__real_free(mem);
}

int
__wrap_ioctl(int fd, unsigned long cmd, ...)
{
	struct NvKmsIoctlParams *io;
	void *request;
	va_list ap;

	assert(fd == -1);
	assert(cmd == NVKMS_IOCTL_IOWR);
	va_start(ap, cmd);
	io = va_arg(ap, struct NvKmsIoctlParams *);
	va_end(ap);
	request = (void *)(uintptr_t)io->address;
	if (fail_request != 0 && io->cmd == fail_request) {
		errno = EIO;
		return (-1);
	}
	switch (io->cmd) {
	case NVKMS_IOCTL_ALLOC_DEVICE: {
		struct NvKmsAllocDeviceParams *p = request;

		console_hotplug = p->request.enableConsoleHotplugHandling;
		if (allocation_reply != ALLOCATION_OK) {
			if (allocation_reply == ALLOCATION_VERSION_REFUSED)
				p->reply.status = NVKMS_ALLOC_DEVICE_STATUS_VERSION_MISMATCH;
			if (allocation_reply == ALLOCATION_BAD_REQUEST)
				p->reply.status = NVKMS_ALLOC_DEVICE_STATUS_BAD_REQUEST;
			errno = EPERM;
			return (-1);
		}
		p->reply.status = NVKMS_ALLOC_DEVICE_STATUS_SUCCESS;
		p->reply.deviceHandle = 1;
		p->reply.numDisps = excess == DISPS ? NVKMS_MAX_DISPS_PER_GPU + 1 : 1;
		p->reply.numHeads = head_count;
		return (0);
	}
	case NVKMS_IOCTL_QUERY_DISP: {
		struct NvKmsQueryDispParams *p = request;

		p->reply.numConnectors = excess == CONNECTORS ? NVKMS_MAX_CONNS_PER_DISP + 1 : SECOND_CONNECTOR;
		p->reply.connectorHandles[0] = FIRST_DISPLAY;
		p->reply.connectorHandles[1] = SECOND_CONNECTOR;
		p->reply.validDpys = nvNvU32ToDpyIdList(FIRST_DISPLAY | SECOND_DISPLAY);
		memset(p->reply.gpuString, 'g', sizeof(p->reply.gpuString));
		p->reply.gpuString[0] = DRIVER_CONTROL_BYTE;
		return (0);
	}
	case NVKMS_IOCTL_QUERY_CONNECTOR_STATIC_DATA: {
		struct NvKmsQueryConnectorStaticDataParams *p = request;

		p->reply.dpyId = nvNvU32ToDpyId(p->request.connectorHandle);
		return (0);
	}
	case NVKMS_IOCTL_QUERY_DPY_STATIC_DATA: {
		struct NvKmsQueryDpyStaticDataParams *p = request;

		p->reply.connectorHandle = nvDpyIdToNvU32(p->request.dpyId);
		if (mismatched_connector)
			p->reply.connectorHandle = SECOND_CONNECTOR;
		p->reply.headMask = head_mask;
		return (0);
	}
	case NVKMS_IOCTL_QUERY_DPY_DYNAMIC_DATA: {
		struct NvKmsQueryDpyDynamicDataParams *p = request;

		if (excess == EDID_SIZE)
			p->reply.edid.bufferSize = NVKMS_EDID_MAX + 1;
		p->reply.connected = nvDpyIdToNvU32(p->request.dpyId) == SECOND_DISPLAY;
		return (0);
	}
	case NVKMS_IOCTL_VALIDATE_MODE_INDEX: {
		struct NvKmsValidateModeIndexParams *p = request;

		if (nvDpyIdToNvU32(p->request.dpyId) == FIRST_DISPLAY)
			disconnected_mode_queries++;
		p->reply.end = excess != MODES && p->request.modeIndex != 0;
		p->reply.valid = !p->reply.end;
		memset(p->reply.mode.name, 'm', sizeof(p->reply.mode.name));
		p->reply.mode.name[0] = DRIVER_CONTROL_BYTE;
		return (0);
	}
	case NVKMS_IOCTL_FREE_DEVICE:
		frees++;
		return (0);
	}
	abort();
}
