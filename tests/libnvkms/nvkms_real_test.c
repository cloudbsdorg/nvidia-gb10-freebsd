/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/ioccom.h>

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvkms/nvkms.h>
#include <nvkms/nvkms_json.h>
#include <nvkms-api.h>
#include <nvkms-ioctl.h>
#include <nvlimits.h>

#ifdef NDEBUG
#error "these tests run their setup inside assert(): build without NDEBUG"
#endif

#include "nvkms_backend.h"
#include "nvrm_internal.h"

/* Three RM identities in enumeration order, with instances in a different
 * order. The two Blackwell IDs are from the boot audit. */
enum {
	/* Positions in the enumeration, which the mapping[] rows follow. */
	GB206_INDEX = 0,
	GB10_INDEX = 1,
	OTHER_GPU_INDEX = 2,
	GB206_GPU_ID = 0xd0100,
	GB10_GPU_ID = 0xf0100,
	OTHER_GPU_ID = 0xa0100,
	GB206_INSTANCE = 2,
	GB10_INSTANCE = 0,
	OTHER_GPU_INSTANCE = 1,
};
static const struct {
	uint32_t id;
	uint32_t instance;
} mapping[] = {
	{ .id = GB206_GPU_ID, .instance = GB206_INSTANCE },
	{ .id = GB10_GPU_ID, .instance = GB10_INSTANCE },
	{ .id = OTHER_GPU_ID, .instance = OTHER_GPU_INSTANCE },
};
static nvrm_ctx mock_rm;
static bool enumerate_gpus, missing_instance, invalid_instance;
static bool top_instance, free_refused;
static unsigned alloc_calls, free_calls;
static uint32_t requested_instance;

static unsigned opens, rm_calls;
static bool close_on_exec, pinned_rm, wrong_fd, denied_open, denied_stat;
static bool missing_stat;
static const char blocked_path[] = "/blocked/nvidia-modeset";
static int opened_fd = -1, opened_flags = -1;

int __real_open(const char *, int, ...);
int __real_stat(const char *, struct stat *);

int
__wrap_stat(const char *path, struct stat *st)
{
	if (denied_stat) {
		assert(strcmp(path, blocked_path) == 0);
		errno = EACCES;
		return (-1);
	}
	assert(strcmp(path, "/dev/nvidia-modeset") == 0);
	if (missing_stat) {
		errno = ENOENT;
		return (-1);
	}
	return (__real_stat("/dev/null", st));
}

char *
__wrap_devname_r(dev_t dev, mode_t type, char *name, int len)
{
	(void)dev;
	assert(type == S_IFCHR);
	(void)snprintf(name, (size_t)len, "nvidia-modeset");
	return (name);
}

int
__wrap_open(const char *path, int flags, ...)
{
	(void)path;
	opens++;
	if (denied_open) {
		errno = EACCES;
		return (-1);
	}
	opened_flags = flags;
	opened_fd = __real_open("/dev/null", flags);
	assert(opened_fd >= 0);
	close_on_exec = (fcntl(opened_fd, F_GETFD) & FD_CLOEXEC) != 0;
	return (opened_fd);
}

char *
__wrap_fdevname_r(int fd, char *name, int len)
{
	assert(fd == opened_fd);
	(void)snprintf(name, (size_t)len, "%s", wrong_fd ? "null" : "nvidia-modeset");
	return (name);
}

bool
__wrap_nvrm_device_rm_instance(const nvrm_device *dev, uint32_t *instance)
{
	assert(dev->index < nitems(mapping));
	/* A failed lookup leaves the output untouched. */
	if (dev->index == GB206_INDEX && missing_instance)
		return (false);
	*instance = dev->index == GB206_INDEX && invalid_instance ?
	    NV_MAX_DEVICES : mapping[dev->index].instance;
	/* The last valid instance, the boundary of NVKMS's range. */
	if (dev->index == OTHER_GPU_INDEX && top_instance)
		*instance = NV_MAX_DEVICES - 1;
	return (true);
}

void
__wrap_nvrm_close(nvrm_ctx *ctx)
{
	assert(ctx == &mock_rm);
}

int
__wrap_ioctl(int fd, unsigned long request, ...)
{
	struct NvKmsIoctlParams *io;
	va_list args;

	assert(fd == opened_fd && request == NVKMS_IOCTL_IOWR);
	va_start(args, request);
	io = va_arg(args, struct NvKmsIoctlParams *);
	va_end(args);
	switch (io->cmd) {
	case NVKMS_IOCTL_ALLOC_DEVICE: {
		struct NvKmsAllocDeviceParams *p = (void *)(uintptr_t)io->address;

		assert(io->size == sizeof(*p));
		requested_instance = p->request.deviceId.rmDeviceId;
		p->reply.deviceHandle = 1;
		alloc_calls++;
		return (0);
	}
	case NVKMS_IOCTL_FREE_DEVICE:
		free_calls++;
		if (free_refused) {
			errno = EIO;
			return (-1);
		}
		return (0);
	default:
		abort();
	}
}

int
__wrap_nvrm_enumerate(nvrm_ctx **ctx, const nvrm_enum_opts *opts, char *err,
    size_t len)
{
	rm_calls++;
	pinned_rm = opts != NULL && strcmp(opts->backend, "rm") == 0;
	if (enumerate_gpus) {
		mock_rm.ndev = nitems(mapping);
		for (unsigned i = 0; i < mock_rm.ndev; i++) {
			mock_rm.dev[i].index = i;
			mock_rm.dev[i].info.rm_gpu_id = (nvrm_u64){
				.value = mapping[i].id, .reason = NVRM_R_NONE,
				.source = NVRM_S_RM,
			};
		}
		mock_rm.driver = *nvkms_built_for_version();
		*ctx = &mock_rm;
		return (NVRM_OK);
	}
	*ctx = NULL;
	(void)snprintf(err, len, "mock RM refused enumeration");
	return (NVRM_E_VERSION);
}

static unsigned
check_denied_open(const nvkms_open_opts *opts)
{
	nvkms_ctx *ctx;
	char err[128];
	int rc;

	denied_open = true;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, opts, err, sizeof(err));
	denied_open = false;
	if (rc != NVKMS_E_OPEN || ctx != NULL || opens != 1 || rm_calls != 0 ||
	    strstr(err, "check device permissions") == NULL) {
		puts("FAIL denied access must mention device permissions");
		return (1);
	}
	puts("ok denied access mentions device permissions");
	return (0);
}

static unsigned
check_denied_stat(nvkms_open_opts opts)
{
	nvkms_ctx *ctx;
	char err[128];
	int rc;

	opts.device_path = blocked_path;
	denied_stat = true;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	denied_stat = false;
	if (rc != NVKMS_E_OPEN || ctx != NULL || opens != 0 || rm_calls != 0 ||
	    strstr(err, blocked_path) == NULL ||
	    strstr(err, "parent directory search permissions") == NULL) {
		puts("FAIL denied path access must identify the path and parent directory permissions");
		return (1);
	}
	puts("ok denied path access identifies the path and parent directory permissions");
	return (0);
}

static unsigned
check_missing_stat(const nvkms_open_opts *opts)
{
	nvkms_ctx *ctx;
	char err[256];
	int rc;

	missing_stat = true;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, opts, err, sizeof(err));
	missing_stat = false;
	if (rc != NVKMS_E_OPEN || ctx != NULL || opens != 0 || rm_calls != 0 ||
	    strstr(err, "nvkms_open_opts.backend") == NULL) {
		puts("FAIL missing default node must name the API backend option");
		return (1);
	}
	puts("ok missing default node names the API backend option");
	return (0);
}

static bool
check_json_id(const nvkms_ctx *ctx, unsigned index, uint32_t id, bool allocated)
{
	char *json = NULL, expected[64];
	size_t len = 0;
	nvkms_gpu gpu;
	FILE *fp;
	bool match;

	if (nvkms_gpu_get(ctx, index, &gpu) != NVKMS_OK)
		return (false);
	fp = open_memstream(&json, &len);
	assert(fp != NULL);
	nvkms_json_gpu(fp, index, &gpu, allocated, "");
	assert(fclose(fp) == 0);
	snprintf(expected, sizeof(expected), "\"rm_gpu_id\": %u,", id);
	match = strstr(json, expected) != NULL;
	free(json);
	return (match);
}

static unsigned
check_instance_allocation(const nvkms_open_opts *opts)
{
	nvkms_ctx *ctx;
	char err[128];
	unsigned failures = 0;

	assert(nvkms_open(&ctx, opts, err, sizeof(err)) == NVKMS_OK);
	assert(nvkms_gpu_count(ctx) == nitems(mapping));
	for (unsigned i = 0; i < nitems(mapping); i++) {
		nvkms_device *dev = NULL;
		int rc;

		alloc_calls = free_calls = 0;
		rc = nvkms_device_alloc(ctx, i, &dev, err, sizeof(err));
		if (rc != NVKMS_OK || alloc_calls != 1 ||
		    requested_instance != mapping[i].instance) {
			printf("FAIL GPU %#x used instance %#x, expected %u\n",
			    mapping[i].id, requested_instance, mapping[i].instance);
			failures++;
		} else {
			printf("ok GPU %#x used RM instance %u\n",
			    mapping[i].id, requested_instance);
		}
		if (!check_json_id(ctx, i, mapping[i].id, rc == NVKMS_OK)) {
			printf("FAIL JSON lost RM GPU ID %#x\n", mapping[i].id);
			failures++;
		}
		if (dev != NULL) {
			assert(nvkms_device_free(dev) == NVKMS_OK);
			assert(free_calls == 1);
		}
	}
	nvkms_close(ctx);
	return (failures);
}

/* The driver refuses to release the device: the caller is told, and the object it held is gone either way. */
static unsigned
check_free_refused(const nvkms_open_opts *opts)
{
	nvkms_ctx *ctx;
	nvkms_device *dev = NULL;
	char err[128];
	unsigned failures = 0;
	int rc;

	assert(nvkms_open(&ctx, opts, err, sizeof(err)) == NVKMS_OK);
	assert(nvkms_device_alloc(ctx, OTHER_GPU_INDEX, &dev, err, sizeof(err)) ==
	    NVKMS_OK);
	free_calls = 0;
	free_refused = true;
	rc = nvkms_device_free(dev);
	free_refused = false;
	if (rc != NVKMS_E_IO || free_calls != 1) {
		printf("FAIL a refused FREE_DEVICE must be reported as NVKMS_E_IO (got %d after %u calls)\n",
		    rc, free_calls);
		failures++;
	} else {
		puts("ok a refused FREE_DEVICE is reported as NVKMS_E_IO");
	}
	nvkms_close(ctx);
	return (failures);
}

enum { SHORT_ERR_LEN = 96 };

static unsigned
check_top_instance(const nvkms_open_opts *opts)
{
	nvkms_ctx *ctx;
	nvkms_device *dev = NULL;
	char err[128];
	unsigned failures = 0;
	int rc;

	assert(nvkms_open(&ctx, opts, err, sizeof(err)) == NVKMS_OK);
	alloc_calls = 0;
	rc = nvkms_device_alloc(ctx, OTHER_GPU_INDEX, &dev, err, sizeof(err));
	if (rc != NVKMS_OK || alloc_calls != 1 ||
	    requested_instance != NV_MAX_DEVICES - 1) {
		puts("FAIL the last NVKMS instance, 31, must be allocated");
		failures++;
	} else {
		puts("ok the last NVKMS instance, 31, is allocated");
	}
	if (dev != NULL)
		assert(nvkms_device_free(dev) == NVKMS_OK);
	nvkms_close(ctx);
	return (failures);
}

/* The refusal names the GPU, the cause, the range and the next step. */
static bool
refusal_text_ok(const char *err, const char *gpu_id, const char *range,
    const char *rejected, bool out_of_range)
{
	if (strstr(err, gpu_id) == NULL ||
	    strstr(err, "display allocation was skipped for this GPU only") == NULL ||
	    strstr(err, "see nvkms(3)") == NULL)
		return (false);
	if (!out_of_range)
		return (strstr(err, "NVKMS range") == NULL &&
		    strstr(err, "reports none") != NULL);
	return (strstr(err, range) != NULL && strstr(err, rejected) != NULL);
}

/* No message buffer, then one of SHORT_ERR_LEN bytes: the refusal stands, and
 * what survives the short buffer still names the GPU and the instance. */
static bool
refuses_without_room(nvkms_ctx *ctx, const char *gpu_id)
{
	nvkms_device sentinel = {0};
	nvkms_device *dev = &sentinel;
	char err[SHORT_ERR_LEN];
	bool bare;
	int rc;

	alloc_calls = 0;
	rc = nvkms_device_alloc(ctx, GB206_INDEX, &dev, NULL, 0);
	bare = rc == NVKMS_E_BADINSTANCE && dev == NULL && alloc_calls == 0;
	dev = &sentinel;
	rc = nvkms_device_alloc(ctx, GB206_INDEX, &dev, err, sizeof(err));
	return (bare && rc == NVKMS_E_BADINSTANCE && dev == NULL &&
	    strstr(err, gpu_id) != NULL && strstr(err, "instance") != NULL &&
	    strlen(err) == sizeof(err) - 1);
}

static unsigned
check_instance_refusal(const nvkms_open_opts *opts, const char *scenario)
{
	nvkms_ctx *ctx;
	nvkms_device sentinel = {0};
	nvkms_device *dev = NULL;
	char err[192], gpu_id[48], rejected[16], range[32];
	bool refused, diagnostic, other_gpu_allocated, bare;
	int rc;

	assert(nvkms_open(&ctx, opts, err, sizeof(err)) == NVKMS_OK);
	alloc_calls = free_calls = 0;
	dev = &sentinel;
	rc = nvkms_device_alloc(ctx, GB206_INDEX, &dev, err, sizeof(err));
	refused = rc == NVKMS_E_BADINSTANCE && dev == NULL && alloc_calls == 0 &&
	    free_calls == 0 && check_json_id(ctx, GB206_INDEX, GB206_GPU_ID, false);
	snprintf(gpu_id, sizeof(gpu_id), "RM GPU ID 0x%08x (%u)", GB206_GPU_ID,
	    GB206_GPU_ID);
	snprintf(rejected, sizeof(rejected), "%u", NV_MAX_DEVICES);
	snprintf(range, sizeof(range), "NVKMS range 0-%u", NV_MAX_DEVICES - 1);
	diagnostic = refusal_text_ok(err, gpu_id, range, rejected,
	    invalid_instance);
	printf("%s %s names the GPU, range and action (%s)\n",
	    diagnostic ? "ok" : "FAIL", scenario, err);
	if (dev != NULL && dev != &sentinel)
		assert(nvkms_device_free(dev) == NVKMS_OK);

	bare = refuses_without_room(ctx, gpu_id);
	printf("%s %s refuses without a message buffer and with a short one\n",
	    bare ? "ok" : "FAIL", scenario);

	dev = NULL;
	alloc_calls = 0;
	rc = nvkms_device_alloc(ctx, GB10_INDEX, &dev, err, sizeof(err));
	other_gpu_allocated = rc == NVKMS_OK && alloc_calls == 1 &&
	    requested_instance == GB10_INSTANCE;
	if (dev != NULL)
		assert(nvkms_device_free(dev) == NVKMS_OK);
	nvkms_close(ctx);
	printf("%s %s refuses allocation before ioctl\n",
	    refused ? "ok" : "FAIL", scenario);
	printf("%s the other GPU still allocates after %s\n",
	    other_gpu_allocated ? "ok" : "FAIL", scenario);
	return (!refused + !diagnostic + !other_gpu_allocated + !bare);
}

int
main(void)
{
	nvkms_open_opts opts = { .backend = "nvkms", .flags = NVKMS_OPEN_READONLY };
	char path[PATH_MAX + 1], err[128];
	nvkms_ctx *ctx;
	unsigned failures = 0;
	int rc;

	assert(setenv("NVRM_BACKEND", "fake", 1) == 0);
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (rc != NVKMS_E_VERSION || ctx != NULL || opens != 1 ||
	    rm_calls != 1 || !pinned_rm || !close_on_exec ||
	    fcntl(opened_fd, F_GETFD) != -1) {
		puts("FAIL real open must use CLOEXEC, pin RM, and close after RM refusal");
		failures++;
	} else {
		puts("ok real open uses CLOEXEC, pins RM, and closes after RM refusal");
	}

	/* the flag is what the manual promises: read-only, unless the caller
	 * did not ask for it */
	if ((opened_flags & O_ACCMODE) != O_RDONLY) {
		puts("FAIL NVKMS_OPEN_READONLY must open the modeset node read-only");
		failures++;
	} else {
		puts("ok NVKMS_OPEN_READONLY opens the modeset node read-only");
	}
	opts.flags = 0;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (opens != 1 || (opened_flags & O_ACCMODE) != O_RDWR) {
		puts("FAIL a default open must open the modeset node read-write");
		failures++;
	} else {
		puts("ok a default open opens the modeset node read-write");
	}
	opts.flags = NVKMS_OPEN_READONLY;

	wrong_fd = true;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (rc != NVKMS_E_OPEN || ctx != NULL || opens != 1 || rm_calls != 0 ||
	    fcntl(opened_fd, F_GETFD) != -1) {
		puts("FAIL a replaced modeset node must close before RM discovery");
		failures++;
	} else {
		puts("ok a replaced modeset node closes before RM discovery");
	}

	wrong_fd = false;
	failures += check_denied_open(&opts);
	failures += check_denied_stat(opts);
	failures += check_missing_stat(&opts);

	memset(path, 'a', sizeof(path) - 1);
	path[sizeof(path) - 1] = '\0';
	opts.device_path = path;
	opens = rm_calls = 0;
	rc = nvkms_open(&ctx, &opts, err, sizeof(err));
	if (rc != NVKMS_E_OPEN || ctx != NULL || opens != 0 || rm_calls != 0) {
		puts("FAIL overlong modeset path must fail before open and RM discovery");
		failures++;
	} else {
		puts("ok overlong modeset path fails before open and RM discovery");
	}
	opts.device_path = NULL;
	enumerate_gpus = true;
	failures += check_instance_allocation(&opts);
	top_instance = true;
	failures += check_top_instance(&opts);
	top_instance = false;
	failures += check_free_refused(&opts);
	missing_instance = true;
	failures += check_instance_refusal(&opts, "RM device instance unavailable");
	missing_instance = false;
	invalid_instance = true;
	failures += check_instance_refusal(&opts, "RM device instance out of range");
	return (failures != 0);
}
