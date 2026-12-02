/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The pieces nvrm-info and gpu-smi share: the output modes and their
 * options, the check that the modes fit together, and the opening of the
 * GPUs followed by capability mode.
 */
#ifndef NVRM_TOOL_H
#define NVRM_TOOL_H

#include <stddef.h>

#include <nvrm/nvrm.h>

enum nvrm_tool_mode {
	NVRM_TOOL_TEXT, NVRM_TOOL_JSON, NVRM_TOOL_JSONL, NVRM_TOOL_SCHEMA
};

/*
 * Handle one of the options both tools have: --json, --jsonl, --schema and
 * --backend (ch is 'j', 'l', 's' or 'b').  Returns 1 when ch was one of
 * them, else 0 and nothing changes.
 */
int	nvrm_tool_option(int ch, const char *arg, enum nvrm_tool_mode *mode,
	    int *nmodes, nvrm_enum_opts *opts);

/*
 * Check that the modes fit together: at most one of them, and --schema
 * takes no --backend.  Prints the reason on stderr, prefixed with tool.
 * Returns 0 when they fit, -1 when not.
 */
int	nvrm_tool_modes_fit(const char *tool, enum nvrm_tool_mode mode,
	    int nmodes, const nvrm_enum_opts *opts);

/*
 * Open the GPUs, enter capability mode and read every GPU again through
 * its open descriptors.  Returns 0 (ctx is set), or 1 with a machine
 * id in *code and a message in msg.  The context is closed on failure.
 */
int	nvrm_tool_open(nvrm_ctx **ctx, const nvrm_enum_opts *opts,
	    const char *tool, const char **code, char *msg, size_t len);

#endif
