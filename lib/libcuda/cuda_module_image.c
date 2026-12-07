/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The image of a module and the JIT options of a load.  The image must be
 * NUL-terminated PTX text: not a cubin, not a fat binary.  The JIT options
 * that the CUDA driver API defines for a load name the buffers the error
 * and the information log of the compile are written to; the options that
 * tune the compiler of CUDA have no use here and are accepted.
 */
#include <stdint.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_module_internal.h"

#define JIT_OPTIONS_MAX 64
#define PTX_TEXT_MAX (256UL * 1024 * 1024)

void
cuda_module_log_write(char *buffer, size_t size, const char *text)
{
	size_t n;

	if (buffer == NULL || size == 0)
		return;
	n = strlen(text);
	if (n >= size)
		n = size - 1;
	memcpy(buffer, text, n);
	buffer[n] = '\0';
}

static void
jit_option(cuda_jit_logs *logs, CUjit_option option, void *value)
{
	switch (option) {
	case CU_JIT_ERROR_LOG_BUFFER:
		logs->error = value;
		break;
	case CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES:
		logs->error_size = (size_t)(uintptr_t)value;
		break;
	case CU_JIT_INFO_LOG_BUFFER:
		logs->info = value;
		break;
	case CU_JIT_INFO_LOG_BUFFER_SIZE_BYTES:
		logs->info_size = (size_t)(uintptr_t)value;
		break;
	default:
		/* The other options tune the compiler of CUDA; this one has
		 * no use for them and accepts them. */
		break;
	}
}

CUresult
cuda_module_jit_options(unsigned count, CUjit_option *options, void **values,
    cuda_jit_logs *logs)
{
	unsigned i;

	memset(logs, 0, sizeof(*logs));
	if (count == 0)
		return (CUDA_SUCCESS);
	if (options == NULL || values == NULL || count > JIT_OPTIONS_MAX) {
		cuda_reason_set("the JIT option list is absent or too long");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	for (i = 0; i < count; i++)
		jit_option(logs, options[i], values[i]);
	return (CUDA_SUCCESS);
}

/* The image must be NUL-terminated PTX text: not a cubin, not a fat binary.
 * *len is the length of the text.  The image has no size of its own, so no
 * byte is read before the bytes in front of it are known to be no NUL: each
 * magic is compared with && left to right, and none of its bytes is NUL. */
/* The first four bytes of an ELF file (a cubin) and of a fat binary (the
 * little-endian bytes of 0xba55ed50). */
#define ELF_MAGIC0	0x7f
#define ELF_MAGIC1	'E'
#define ELF_MAGIC2	'L'
#define ELF_MAGIC3	'F'
#define FATBIN_MAGIC0	0x50
#define FATBIN_MAGIC1	0xed
#define FATBIN_MAGIC2	0x55
#define FATBIN_MAGIC3	0xba

CUresult
cuda_module_image_check(const void *image, size_t *len)
{
	const unsigned char *b = image;

	if (b[0] == ELF_MAGIC0 && b[1] == ELF_MAGIC1 && b[2] == ELF_MAGIC2 &&
	    b[3] == ELF_MAGIC3) {
		cuda_reason_set("a cubin is not supported: a module is PTX "
		    "text");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	if (b[0] == FATBIN_MAGIC0 && b[1] == FATBIN_MAGIC1 &&
	    b[2] == FATBIN_MAGIC2 && b[3] == FATBIN_MAGIC3) {
		cuda_reason_set("a fat binary is not supported: a module is "
		    "PTX text");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	for (*len = 0; *len < PTX_TEXT_MAX && b[*len] != '\0'; (*len)++)
		;
	if (*len >= PTX_TEXT_MAX) {
		cuda_reason_set("the module image is not NUL-terminated PTX "
		    "text");
		return (CUDA_ERROR_INVALID_IMAGE);
	}
	return (CUDA_SUCCESS);
}
