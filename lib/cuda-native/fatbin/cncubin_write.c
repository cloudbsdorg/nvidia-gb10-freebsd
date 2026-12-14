/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cncubin_write.c - the writer of the cuda-native cubin, version 2.  What
 * the reader (cncubin.c) would refuse is not written.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"

/* What the reader would refuse is not written: every value that goes into
 * the header is checked here, the answer by its framing. */
static enum cncubin_error
write_check(struct cncubin_info *info, const uint8_t *code, size_t code_bytes,
    size_t ptx_bytes)
{
	size_t i;

	if (cncubin_parse_arch(info->arch, &info->sm, &info->suffix) != 0)
		return CNCUBIN_E_ARCH;
	if (code_bytes > CNCUBIN_CODE_MAX || ptx_bytes > CNCUBIN_PTX_MAX ||
	    ptx_bytes == 0 || info->opt_level > CNCUBIN_OPT_LEVEL_MAX ||
	    info->compiler[0] == '\0')
		return CNCUBIN_E_LIMIT;
	if (info->ptx_major > CNCUBIN_PTX_VERSION_PART_MAX ||
	    info->ptx_minor > CNCUBIN_PTX_VERSION_PART_MAX)
		return CNCUBIN_E_PTX_VERSION;
	for (i = 0; info->compiler[i] != '\0'; i++)
		if (cncubin_is_control((unsigned char)info->compiler[i]))
			return CNCUBIN_E_HEADER;
	if (code_bytes > 0 && cncubin_answer_entries(code, code_bytes, NULL,
	    NULL) != CNCUBIN_OK)
		return CNCUBIN_E_ANSWER;
	return CNCUBIN_OK;
}

/* Time: O(bytes).  Space: O(bytes of the output). */
enum cncubin_error
cncubin_write(struct cncubin_info *info, const uint8_t *code,
    size_t code_bytes, const uint8_t *ptx, size_t ptx_bytes, uint8_t **out,
    size_t *out_size)
{
	char head[CNCUBIN_HEADER_MAX];
	int n;
	uint8_t *buffer;
	enum cncubin_error err;

	err = write_check(info, code, code_bytes, ptx_bytes);
	if (err != CNCUBIN_OK)
		return err;
	if (cnfatbin_sha256_hex(ptx, ptx_bytes, info->ptx_sha256) != 0 ||
	    cnfatbin_sha256_hex(code, code_bytes, info->code_sha256) != 0)
		return CNCUBIN_E_NOMEM;
	n = snprintf(head, sizeof(head),
	    CNCUBIN_MAGIC_LINE
	    CNCUBIN_KEY_ARCH "=%s\n"
	    CNCUBIN_KEY_PTX_VERSION "=%u.%u\n"
	    CNCUBIN_KEY_PTX_SHA256 "=%s\n"
	    CNCUBIN_KEY_CODE_SHA256 "=%s\n"
	    CNCUBIN_KEY_COMPILER "=%s\n"
	    CNCUBIN_KEY_OPT_LEVEL "=%u\n"
	    CNCUBIN_KEY_DEBUG "=%d\n"
	    CNCUBIN_KEY_LINEINFO "=%d\n"
	    CNCUBIN_KEY_PTX_BYTES "=%zu\n"
	    CNCUBIN_KEY_CODE_BYTES "=%zu\n"
	    CNCUBIN_SEPARATOR_LINE,
	    info->arch, info->ptx_major, info->ptx_minor, info->ptx_sha256,
	    info->code_sha256, info->compiler, info->opt_level,
	    info->debug ? 1 : 0, info->lineinfo ? 1 : 0, ptx_bytes, code_bytes);
	if (n < 0 || (size_t)n >= sizeof(head))
		return CNCUBIN_E_LIMIT;
	buffer = malloc((size_t)n + code_bytes + ptx_bytes);
	if (buffer == NULL)
		return CNCUBIN_E_NOMEM;
	memcpy(buffer, head, (size_t)n);
	if (code_bytes > 0)
		memcpy(buffer + n, code, code_bytes);
	memcpy(buffer + n + code_bytes, ptx, ptx_bytes);
	info->code_offset = (size_t)n;
	info->code_bytes = code_bytes;
	info->ptx_offset = (size_t)n + code_bytes;
	info->ptx_bytes = ptx_bytes;
	*out = buffer;
	*out_size = (size_t)n + code_bytes + ptx_bytes;
	return CNCUBIN_OK;
}
