/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercise allocation failures with a local ioctl and allocator stub.
 */
#include <sys/types.h>
#include <sys/ioccom.h>

#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include <nvkms-api.h>
#include <nvkms-ioctl.h>

#include "nvkms_real_priv.h"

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

static unsigned fail_at, allocations, frees, live_allocations;
static NvBool console_hotplug;
static bool mismatched_connector;
static uint32_t fail_request, head_mask = SHARED_HEAD;
static unsigned head_count = HEAD_COUNT;
static unsigned disconnected_mode_queries;

enum allocation_reply {
	ALLOCATION_OK,
	ALLOCATION_VERSION_REFUSED,
	ALLOCATION_BAD_REQUEST,
	ALLOCATION_NO_REPLY,
};

static enum allocation_reply allocation_reply;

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
		p->reply.numDisps = 1;
		p->reply.numHeads = head_count;
		return (0);
	}
	case NVKMS_IOCTL_QUERY_DISP: {
		struct NvKmsQueryDispParams *p = request;

		p->reply.numConnectors = SECOND_CONNECTOR;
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

		p->reply.connected = nvDpyIdToNvU32(p->request.dpyId) == SECOND_DISPLAY;
		return (0);
	}
	case NVKMS_IOCTL_VALIDATE_MODE_INDEX: {
		struct NvKmsValidateModeIndexParams *p = request;

		if (nvDpyIdToNvU32(p->request.dpyId) == FIRST_DISPLAY)
			disconnected_mode_queries++;
		p->reply.end = p->request.modeIndex != 0;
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

static unsigned
check_refusal(struct nvkms_real *real, enum allocation_reply reply,
    int expected, const char *message, int system_error)
{
	nvkms_device dev = {0};
	char err[80];
	int rc;

	allocation_reply = reply;
	rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
	if (rc != expected || strstr(err, message) == NULL ||
	    (system_error != 0 && strstr(err, strerror(system_error)) == NULL) ||
	    dev.handle != 0) {
		printf("FAIL allocation refusal: %s (rc %d, %s)\n",
		    message, rc, err);
		return (1);
	}
	printf("ok allocation refusal: %s\n", message);
	return (0);
}

static unsigned
check_topology(struct nvkms_real *real)
{
	nvkms_device dev = {0};
	nvkms_disp *disp;
	char err[128];
	unsigned failures = 0;

	allocation_reply = ALLOCATION_OK;
	fail_at = 0;
	disconnected_mode_queries = 0;
	assert(nvkms_query_device(real, 0, &dev, err, sizeof(err)) == NVKMS_OK);
	disp = &dev.disp[0];
	if (disp->nhead != HEAD_COUNT || disp->head[0].dpy_id != 0 ||
	    disconnected_mode_queries != 0 || disp->conn[0].connected ||
	    !disp->conn[1].connected) {
		puts("FAIL head capability cannot imply a connected or active route");
		failures++;
	}
	if (disp->gpu_string[0] != '?' || disp->conn[1].nmode != 1 ||
	    disp->conn[1].mode[0].name[0] != '?') {
		puts("FAIL full-width driver fields must yield safe printable strings");
		failures++;
	}
	nvkms_query_free(real, &dev);
	if (failures == 0)
		puts("ok head inventory, disconnected modes and bounded driver text");
	return (failures);
}

static unsigned
check_head_bounds(struct nvkms_real *real)
{
	nvkms_device dev = {0};
	char err[128], counts[64];
	unsigned failures = 0;
	int rc;

	head_mask = SHARED_HEAD | (UINT32_C(1) << LAST_HEAD_INDEX);
	head_count = NVKMS_MAX_HEADS;
	rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
	if (rc != NVKMS_OK || dev.disp[0].nhead != NVKMS_MAX_HEADS) {
		puts("FAIL a full-width head mask must be accepted");
		failures++;
	}
	nvkms_query_free(real, &dev);
	memset(&dev, 0, sizeof(dev));
	head_count = LAST_HEAD_INDEX;
	rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
	nvkms_query_free(real, &dev);
	(void)snprintf(counts, sizeof(counts), "mask 0x%x for %u heads",
	    (unsigned)head_mask, head_count);
	if (rc != NVKMS_E_IO || strstr(err, "connector handle") == NULL ||
	    strstr(err, counts) == NULL || strstr(err, "retry") == NULL) {
		puts("FAIL invalid head mask must identify the connector, counts and recovery");
		failures++;
	}
	head_mask = SHARED_HEAD;
	head_count = NVKMS_MAX_HEADS + 1;
	memset(&dev, 0, sizeof(dev));
	frees = 0;
	rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
	nvkms_query_free(real, &dev);
	if (rc != NVKMS_E_IO || frees != 1) {
		puts("FAIL excessive head count must fail and release the device");
		failures++;
	}
	(void)snprintf(counts, sizeof(counts), "%u heads, limit %u",
	    head_count, (unsigned)NVKMS_MAX_HEADS);
	if (strstr(err, counts) == NULL || strstr(err, "upgrade libnvkms") == NULL) {
		puts("FAIL excessive head count must report both counts and recovery");
		failures++;
	}
	head_count = HEAD_COUNT;
	return (failures);
}

static unsigned
check_query_errors(struct nvkms_real *real)
{
	static const uint32_t commands[] = {
		NVKMS_IOCTL_QUERY_DISP, NVKMS_IOCTL_QUERY_CONNECTOR_STATIC_DATA,
		NVKMS_IOCTL_QUERY_DPY_STATIC_DATA, NVKMS_IOCTL_QUERY_DPY_DYNAMIC_DATA,
		NVKMS_IOCTL_VALIDATE_MODE_INDEX,
	};
	unsigned i, failures = 0;

	for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		nvkms_device dev = {0};
		char err[128];
		int rc;

		fail_request = commands[i];
		frees = 0;
		rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
		nvkms_query_free(real, &dev);
		if (rc != NVKMS_E_IO || frees != 1 ||
		    strstr(err, strerror(EIO)) == NULL) {
			puts("FAIL a rejected read request must unwind the device");
			failures++;
		}
	}
	if (failures == 0)
		puts("ok all rejected read requests unwind the device");
	return (failures);
}

static unsigned
check_connector_mismatch(struct nvkms_real *real)
{
	nvkms_device dev = {0};
	char err[128];
	int rc;

	mismatched_connector = true;
	fail_request = 0;
	frees = 0;
	rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
	nvkms_query_free(real, &dev);
	if (rc != NVKMS_E_IO || frees != 1 ||
	    strstr(err, "disagree") == NULL) {
		puts("FAIL inconsistent display and connector handles must unwind");
		return (1);
	}
	puts("ok inconsistent display and connector handles unwind");
	return (0);
}

static unsigned
check_fake_cleanup(void)
{
	nvkms_open_opts opts = { .backend = "fake" };
	nvkms_ctx *ctx;
	nvkms_device *dev;
	char err[128];
	unsigned baseline = live_allocations;
	int rc;

	assert(setenv("NVKMS_FAKE_FAIL", "connector", 1) == 0);
	assert(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_OK);
	rc = nvkms_device_alloc(ctx, 0, &dev, err, sizeof(err));
	nvkms_close(ctx);
	if (rc != NVKMS_E_IO || dev != NULL || live_allocations != baseline) {
		puts("FAIL fake connector refusal must free the partial device");
		return (1);
	}
	puts("ok fake connector refusal frees the partial device");
	return (0);
}

static unsigned
check_display_scope(void)
{
	const nvkms_disp disp = {0};
	const char *scope = nvkms_disp_display_scope(&disp);

	if (scope == NULL || strcmp(scope, "static") != 0) {
		puts("FAIL the slice must give every display a static inventory scope");
		return (1);
	}
	puts("ok the slice gives every display a static inventory scope");
	return (0);
}

int
main(void)
{
	struct nvkms_real real = { .fd = -1 };
	unsigned failures = 0;

	for (fail_at = FAIL_DISP_ALLOCATION;
	    fail_at <= FAIL_MODE_ALLOCATION; fail_at++) {
		nvkms_device dev = {0};
		char err[80];
		int rc;

		allocations = frees = 0;
		rc = nvkms_query_device(&real, 0, &dev, err, sizeof(err));
		if (rc != NVKMS_E_NOMEM ||
		    (fail_at == FAIL_DISP_ALLOCATION && dev.ndisp != 0) ||
		    (fail_at == FAIL_CONNECTOR_ALLOCATION && dev.disp[0].nconn != 0)) {
			printf("FAIL allocation %u leaves cleanup with an invalid count\n",
			    fail_at);
			failures++;
		} else {
			nvkms_query_free(&real, &dev);
			assert(frees == 1);
			printf("ok allocation %u leaves cleanup safe and frees the NVKMS handle\n",
			    fail_at);
		}
		if (console_hotplug != NV_FALSE) {
			puts("FAIL allocation changes console hotplug handling");
			failures++;
		} else {
			puts("ok allocation preserves console hotplug handling");
		}
	}
	failures += check_refusal(&real, ALLOCATION_VERSION_REFUSED,
	    NVKMS_E_VERSION, "version handshake", 0);
	failures += check_refusal(&real, ALLOCATION_BAD_REQUEST,
	    NVKMS_E_IO, "refused the request", 0);
	failures += check_refusal(&real, ALLOCATION_NO_REPLY,
	    NVKMS_E_IO, "device allocation failed", EPERM);
	failures += check_topology(&real);
	failures += check_display_scope();
	failures += check_head_bounds(&real);
	failures += check_query_errors(&real);
	failures += check_connector_mismatch(&real);
	failures += check_fake_cleanup();
	return (failures != 0);
}
