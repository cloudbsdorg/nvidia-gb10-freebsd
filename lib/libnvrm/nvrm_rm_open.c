/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_open.c - opening and closing the RM backend.
 */
#include <sys/ioctl.h>

#include <errno.h>
#include <fcntl.h>
#include <nvstatus.h>
#include <nvtypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <class/cla06c.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

int
nvrm_rm_open(nvrm_backend **bep, char *err, size_t errlen)
{
	nvrm_backend *be;
	nv_ioctl_rm_api_version_t v;
	NvHandle client = 0;
	char found[NVRM_STR_MAX * 2];
	NvU32 st;
	int rc;

	*bep = NULL;
	be = NVRM_CALLOC(1, sizeof(*be));
	if (be == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	nvrm_owner_set(&be->owner);
	be->fd = SYS->open(NVRM_CTL_PATH, O_RDWR | O_CLOEXEC);
	if (be->fd < 0) {
		snprintf(err, errlen, "cannot open %s: %s", NVRM_CTL_PATH,
		    strerror(errno));
		free(be);
		return (NVRM_E_OPEN);
	}
	nvrm_rm_read_sysctls(be);

	/* The kernel module must be exactly the RM this library speaks. */
	memset(&v, 0, sizeof(v));
	v.cmd = NV_RM_API_VERSION_CMD_STRICT;
	snprintf(v.versionString, sizeof(v.versionString), "%s",
	    NVRM_RM_VERSION);
	rc = SYS->ioctl(be->fd, IOC_CHECK_VERSION, &v);
	if (rc != 0 && errno != EINVAL) {
		/* the call itself failed: that is not a version mismatch */
		snprintf(err, errlen, "the version check of %s failed: %s",
		    NVRM_CTL_PATH, strerror(errno));
		SYS->close(be->fd);
		free(be);
		return (NVRM_E_IO);
	}
	if (rc != 0 || v.reply != NV_RM_API_VERSION_REPLY_RECOGNIZED) {
		if (be->running.reason == NVRM_R_NONE)
			snprintf(found, sizeof(found), "it reports \"%s\"",
			    be->running.value);
		else
			snprintf(found, sizeof(found), "its version is "
			    "unknown (hw.nvidia.version is not readable)");
		snprintf(err, errlen, "the kernel module does not match "
		    "libnvrm: %s; libnvrm was built for RM %s and refuses to "
		    "run (install the %s NVIDIA kernel module, or rebuild "
		    "libnvrm against the running one)", found,
		    NVRM_RM_VERSION, NVRM_RM_VERSION);
		SYS->close(be->fd);
		free(be);
		return (NVRM_E_VERSION);
	}
	nvrm_rm_read_rm_api_version(be);
	/* The RM client of this process: one per enumerate. */
	st = nvrm_rm_alloc(be, 0, &client, NV01_ROOT, NULL, 0);
	if (st != NV_OK) {
		snprintf(err, errlen, "cannot allocate the RM client "
		    "(status 0x%x)", (unsigned)st);
		SYS->close(be->fd);
		free(be);
		return (NVRM_E_IO);
	}
	be->client = client;
	*bep = be;
	return (NVRM_OK);
}

/*
 * The RM client belongs to the open file, which a forked child shares with
 * its parent.  Only the process that opened the descriptor may free the
 * client and the objects under it: a child that calls nvrm_close() only
 * releases its own copy of the descriptor and the memory.  The process id
 * alone is not enough (a grandchild can be given the id of a parent that has
 * exited), so every fork() of this process also counts a generation, in an
 * atfork handler of the child, and the owner must have both.
 */
int
nvrm_rm_owner(const nvrm_backend *be)
{
	return (nvrm_owner_is_me(&be->owner));
}

void
nvrm_rm_close(nvrm_backend *be)
{
	if (nvrm_rm_owner(be))
		nvrm_rm_free(be, 0, be->client);
	SYS->close(be->fd);
	free(be);
}

void
nvrm_rm_backend_running_version(nvrm_backend *be, nvrm_str *out)
{
	*out = be->running;
}

void
nvrm_rm_driver_version(nvrm_backend *be, nvrm_version *out)
{
	*out = be->driver;
}

void
nvrm_rm_backend_api_version(nvrm_backend *be, nvrm_version *out)
{
	*out = be->rm_api;
}
