/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercise allocation failures with a local ioctl and allocator stub.
 */
#include <sys/types.h>
#include <sys/ioccom.h>

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include <nvkms-api.h>
#include <nvkms-ioctl.h>

#include "nvkms_real_priv.h"

enum {
	FAIL_DISP_ALLOCATION = 1,
	FAIL_CONNECTOR_ALLOCATION,
};

static unsigned fail_at, allocations, frees;
static NvBool console_hotplug;

void *__real_calloc(size_t, size_t);
void *
__wrap_calloc(size_t n, size_t width)
{
	if (++allocations == fail_at)
		return (NULL);
	return (__real_calloc(n, width));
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
	switch (io->cmd) {
	case NVKMS_IOCTL_ALLOC_DEVICE: {
		struct NvKmsAllocDeviceParams *p = request;

		console_hotplug = p->request.enableConsoleHotplugHandling;
		p->reply.status = NVKMS_ALLOC_DEVICE_STATUS_SUCCESS;
		p->reply.deviceHandle = 1;
		p->reply.numDisps = 1;
		return (0);
	}
	case NVKMS_IOCTL_QUERY_DISP: {
		struct NvKmsQueryDispParams *p = request;

		p->reply.numConnectors = 1;
		return (0);
	}
	case NVKMS_IOCTL_FREE_DEVICE:
		frees++;
		return (0);
	}
	abort();
}

void
nvkms_set_err(char *buf, size_t len, const char *msg)
{
	(void)snprintf(buf, len, "%s", msg);
}

void
nvkms_set_err_errno(char *buf, size_t len, const char *msg, int error)
{
	(void)error;
	nvkms_set_err(buf, len, msg);
}

int
main(void)
{
	struct nvkms_real real = { .fd = -1 };
	unsigned failures = 0;

	for (fail_at = FAIL_DISP_ALLOCATION;
	    fail_at <= FAIL_CONNECTOR_ALLOCATION; fail_at++) {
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
	return (failures != 0);
}

void
nvkms_add_heads(nvkms_disp *disp, uint32_t dpy_id, uint32_t mask, unsigned index)
{
	(void)disp;
	(void)dpy_id;
	(void)mask;
	(void)index;
	abort();
}
