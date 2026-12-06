/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The pieces nvrm-info and gpu-smi share; see nvrm_tool.h.
 */
#include <sys/types.h>
#include <sys/capsicum.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_tool.h"

int
nvrm_tool_option(int ch, const char *arg, enum nvrm_tool_mode *mode,
    int *nmodes, nvrm_enum_opts *opts)
{
	switch (ch) {
	case 'j':
		*mode = NVRM_TOOL_JSON;
		(*nmodes)++;
		return (1);
	case 'l':
		*mode = NVRM_TOOL_JSONL;
		(*nmodes)++;
		return (1);
	case 's':
		*mode = NVRM_TOOL_SCHEMA;
		(*nmodes)++;
		return (1);
	case 'b':
		opts->backend = arg;
		return (1);
	default:
		return (0);
	}
}

int
nvrm_tool_modes_fit(const char *tool, enum nvrm_tool_mode mode, int nmodes,
    const nvrm_enum_opts *opts)
{
	if (nmodes > 1) {
		fprintf(stderr, "%s: --json, --jsonl and --schema exclude "
		    "each other\n", tool);
		return (-1);
	}
	if (mode == NVRM_TOOL_SCHEMA && opts->backend != NULL) {
		fprintf(stderr, "%s: --schema takes no --backend\n", tool);
		return (-1);
	}
	return (0);
}

int
nvrm_tool_open(nvrm_ctx **ctx, const nvrm_enum_opts *opts, const char *tool,
    const char **code, char *msg, size_t len)
{
	unsigned i;
	int rc;

	rc = nvrm_enumerate(ctx, opts, msg, len);
	if (rc != NVRM_OK) {
		if (rc == NVRM_E_NOBACKEND && opts->backend == NULL) {
			strlcat(msg, " (for ", len);
			strlcat(msg, tool, len);
			strlcat(msg, ": --backend fake)", len);
		}
		*code = nvrm_error_id(rc);
		return (1);
	}
	/* Capability mode: from here on only the open descriptors work.  A
	 * kernel without it is a failure, not a silent unsandboxed run. */
	if (cap_enter() != 0) {
		snprintf(msg, len, "cannot enter capability mode: %s%s",
		    strerror(errno), errno == ENOSYS ? " (this kernel lacks "
		    "Capsicum: build it with options CAPABILITY_MODE)" : "");
		nvrm_close(*ctx);
		*code = nvrm_error_id(NVRM_E_CAPSICUM);
		return (1);
	}
	for (i = 0; i < nvrm_device_count(*ctx); i++)
		if (nvrm_device_refresh(nvrm_device_get(*ctx, i)) != NVRM_OK) {
			snprintf(msg, len, "GPU %u: a system call to "
			    "the driver failed while reading it in capability "
			    "mode; check that the nvidia module is still "
			    "loaded (kldstat, dmesg)", i);
			nvrm_close(*ctx);
			*code = nvrm_error_id(NVRM_E_IO);
			return (1);
		}
	return (0);
}
