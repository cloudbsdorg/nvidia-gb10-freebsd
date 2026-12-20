/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <sys/stat.h>

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvkms/nvkms.h>

static unsigned opens, rm_calls;
static bool close_on_exec, pinned_rm, wrong_fd, denied_open, denied_stat;
static bool missing_stat;
static const char blocked_path[] = "/blocked/nvidia-modeset";
static int opened_fd = -1;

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

int
__wrap_nvrm_enumerate(nvrm_ctx **ctx, const nvrm_enum_opts *opts, char *err,
    size_t len)
{
	rm_calls++;
	pinned_rm = opts != NULL && strcmp(opts->backend, "rm") == 0;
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
	return (failures != 0);
}
