/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda-objdump-cubin.h - the cubin side of cuda-objdump: a file that is a
 * cuda-native cubin (what ptxas writes, or a member taken out of a
 * container with --extract) is listed by its header, and its PTX or its
 * code is written out.
 */
#ifndef CUDA_OBJDUMP_CUBIN_H
#define CUDA_OBJDUMP_CUBIN_H

#include <stddef.h>
#include <stdint.h>

/* How the listing is written. */
enum cubin_output {
	CUBIN_OUTPUT_TEXT,
	CUBIN_OUTPUT_JSON,
	CUBIN_OUTPUT_JSONL
};

/* Which part --extract-ptx and --extract-code write; none lists. */
enum cubin_part {
	CUBIN_PART_NONE,
	CUBIN_PART_PTX,
	CUBIN_PART_CODE
};

/*
 * Read the cubin in the size bytes at data and list it, or write one part
 * of it to extract_path.  A cubin that fails a check is refused with the
 * reason, exit status 1.
 */
void cubin_dump(const char *path, const uint8_t *data, size_t size,
    enum cubin_output mode, enum cubin_part part, const char *extract_path);

#endif /* CUDA_OBJDUMP_CUBIN_H */
