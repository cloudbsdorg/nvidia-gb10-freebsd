/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercise allocation failures with a local ioctl and allocator stub.
 */
#include <sys/param.h>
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
#include <nvrm/nvrm_device.h>

#ifdef NDEBUG
#error "these tests run their setup inside assert(): build without NDEBUG"
#endif

#include "nvkms_fake_priv.h"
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
static enum { NORMAL, DISPS, CONNECTORS, EDID_SIZE, MODES } excess;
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
	for (excess = DISPS; excess <= MODES; excess++) {
		memset(&dev, 0, sizeof(dev));
		frees = 0;
		rc = nvkms_query_device(real, 0, &dev, err, sizeof(err));
		nvkms_query_free(real, &dev);
		if (rc != NVKMS_E_IO || frees != 1 || !strstr(err, "upgrade libnvkms")) {
			printf("FAIL inventory overflow %d\n", excess);
			failures++;
		}
	}
	excess = NORMAL;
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

/* A null device pointer with a good context is refused and says so. */
static unsigned
check_null_device_pointer(void)
{
	nvkms_open_opts opts = { .backend = "fake" };
	nvkms_ctx *ctx;
	char err[64] = "an old message";
	unsigned failures = 0;

	assert(unsetenv("NVKMS_FAKE_FAIL") == 0);
	assert(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_OK);
	(void)snprintf(err, sizeof(err), "an old message");
	if (nvkms_device_alloc(ctx, 0, NULL, err, sizeof(err)) != NVKMS_E_INVAL ||
	    strstr(err, "old") != NULL || strstr(err, "device output pointer") == NULL) {
		puts("FAIL a null device pointer must be refused with its own message");
		failures++;
	} else {
		puts("ok a null device pointer is refused with its own message");
	}
	nvkms_close(ctx);
	return (failures);
}

/* A refused allocation leaves no stale device and no stale message. */
static unsigned
check_alloc_arguments(void)
{
	nvkms_device sentinel = {0};
	nvkms_device *dev = &sentinel;
	char err[64] = "an old message";
	int rc = nvkms_device_alloc(NULL, 0, &dev, err, sizeof(err));
	unsigned failures = 0;

	if (rc != NVKMS_E_INVAL || dev != NULL || strstr(err, "old") != NULL ||
	    err[0] == '\0') {
		puts("FAIL a null context must clear the device and say why");
		failures++;
	} else {
		puts("ok a null context clears the device and says why");
	}
	failures += check_null_device_pointer();
	return (failures);
}

/* The public error values already shipped must keep their numbers. */
_Static_assert(NVKMS_OK == 0 && NVKMS_E_NOBACKEND == 1 && NVKMS_E_OPEN == 2 &&
    NVKMS_E_VERSION == 3 && NVKMS_E_IO == 4 && NVKMS_E_NOMEM == 5 &&
    NVKMS_E_INVAL == 6 && NVKMS_E_NODEV == 7 && NVKMS_E_NOSUP == 8 &&
    NVKMS_E_NOENT == 9, "existing nvkms_error values must not renumber");
_Static_assert(NVKMS_E_BADINSTANCE == NVKMS_E_NOENT + 1 &&
    NVKMS_E__COUNT == NVKMS_E_BADINSTANCE + 1,
    "a new error code is appended after the existing ones");

static unsigned
check_fake_instance_validation_order(void)
{
	const nvkms_backend_ops *ops = nvkms_backend_select("fake");
	nvkms_ctx ctx = { .ops = ops, .ngpu = 1 };
	nvkms_device sentinel = {0};
	nvkms_device *dev = &sentinel;
	unsigned count;
	char err[192];
	int rc;

	assert(ops != NULL);
	assert(unsetenv("NVKMS_FAKE_FAIL") == 0);
	assert(ops->list_gpus(NULL, ctx.gpu, 1, &count, err, sizeof(err)) ==
	    NVKMS_OK);
	ctx.gpu[0].rm_device_instance = NVRM_RM_DEVICE_INSTANCE_COUNT;
	assert(setenv("NVKMS_FAKE_FAIL", "alloc", 1) == 0);
	rc = nvkms_device_alloc(&ctx, 0, &dev, err, sizeof(err));
	assert(unsetenv("NVKMS_FAKE_FAIL") == 0);
	if (rc != NVKMS_E_BADINSTANCE || dev != NULL) {
		puts("FAIL an invalid instance is refused before any backend fault");
		return (1);
	}
	puts("ok an invalid instance is refused before any backend fault");
	return (0);
}

/* The widest values fit a 256-byte buffer with the whole text intact. */
static unsigned
check_widest_refusal(void)
{
	const nvkms_backend_ops *ops = nvkms_backend_select("fake");
	nvkms_ctx ctx = { .ops = ops, .ngpu = 1 };
	nvkms_device *dev = NULL;
	unsigned count;
	char err[256];
	bool intact;
	int rc;

	assert(ops != NULL);
	assert(unsetenv("NVKMS_FAKE_FAIL") == 0);
	assert(ops->list_gpus(NULL, ctx.gpu, 1, &count, err, sizeof(err)) ==
	    NVKMS_OK);
	ctx.gpu[0].identity.rm_gpu_id = UINT32_MAX;
	ctx.gpu[0].rm_device_instance = UINT32_MAX;
	rc = nvkms_device_alloc(&ctx, 0, &dev, err, sizeof(err));
	intact = strlen(err) < sizeof(err) - 1 &&
	    strstr(err, "for this GPU only") != NULL &&
	    strstr(err, "4294967295") != NULL;
	printf("%s the widest refusal text fits 256 bytes whole\n",
	    rc == NVKMS_E_BADINSTANCE && dev == NULL && intact ? "ok" : "FAIL");
	return (rc != NVKMS_E_BADINSTANCE || dev != NULL || !intact);
}

static unsigned
check_fake_instances(void)
{
	const nvkms_backend_ops *ops = nvkms_backend_select("fake");
	nvkms_gpu_entry capped[1], full_list[NVKMS_MAX_GPUS];
	nvkms_device sentinel = {0};
	nvkms_device *dev = NULL;
	unsigned count, failures = 0;
	char err[192];
	int rc;

	assert(ops != NULL);
	assert(unsetenv("NVKMS_FAKE_FAIL") == 0);
	assert(nvkms_fake_gpu_total >= 2 && nvkms_fake_gpu_total <= nitems(full_list));
	/* A list capacity below the fixture's GPU count truncates the list. */
	memset(capped, 0, sizeof(capped));
	assert(ops->list_gpus(NULL, capped, nitems(capped), &count,
	    err, sizeof(err)) == NVKMS_OK);
	assert(count == nitems(capped));
	assert(ops->list_gpus(NULL, full_list, nitems(full_list), &count,
	    err, sizeof(err)) == NVKMS_OK);
	assert(count == nvkms_fake_gpu_total);
	for (unsigned i = 0; i < count; i++) {
		if (!full_list[i].have_rm_device_instance ||
		    full_list[i].rm_device_instance !=
		    nvkms_fake_gpus[i].rm_device_instance)
			failures++;
	}
	/* The fixture's instances run against the listing order, and no two
	 * GPUs share one: allocation takes the first match. */
	assert(full_list[0].rm_device_instance != 0);
	for (unsigned i = 0; i < count; i++)
		for (unsigned j = i + 1; j < count; j++)
			assert(full_list[i].rm_device_instance !=
			    full_list[j].rm_device_instance);
	printf("%s fake GPUs publish their instances\n", failures ? "FAIL" : "ok");

	/* Keep the second GPU's instance (0) but give it the first GPU's ID. The
	 * fixture GPUs differ in shape (a display adapter with connectors, a
	 * compute adapter with none), so the shape tells which one was used. */
	assert(nvkms_fake_gpus[0].disp[0].nconn != 0 &&
	    nvkms_fake_gpus[1].disp[0].nconn == 0);
	full_list[1].identity.rm_gpu_id = full_list[0].identity.rm_gpu_id;
	rc = ops->alloc_device(NULL, &full_list[1], &dev, err, sizeof(err));
	if (rc != NVKMS_OK || dev == NULL || dev->ndisp != 1 ||
	    dev->disp[0].nconn != 0) {
		puts("FAIL fake allocation follows the instance");
		failures++;
	} else {
		puts("ok fake allocation follows the instance");
	}
	if (dev != NULL)
		ops->free_device(NULL, dev);

	full_list[1].rm_device_instance = 0;
	for (unsigned i = 0; i < nvkms_fake_gpu_total; i++)
		if (nvkms_fake_gpus[i].rm_device_instance >=
		    full_list[1].rm_device_instance)
			full_list[1].rm_device_instance =
			    nvkms_fake_gpus[i].rm_device_instance + 1;
	dev = &sentinel;
	assert(ops->alloc_device(NULL, &full_list[1], &dev, err,
	    sizeof(err)) == NVKMS_E_NODEV);
	assert(dev == NULL && strstr(err, "no GPU with RM device instance"));

	return (failures);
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
	failures += check_alloc_arguments();
	failures += check_fake_instances();
	failures += check_fake_instance_validation_order();
	failures += check_widest_refusal();
	return (failures != 0);
}
