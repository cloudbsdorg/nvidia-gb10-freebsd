/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The image of a module, read: PTX text, or a cuda-native cubin that ptxas
 * wrote (cncubin.h, version 2).  A cubin carries the PTX and, when the PTX
 * compiler accepted it, the code that compiler made for one architecture;
 * the loader takes the code when the chip is that architecture and compiles
 * the PTX otherwise.  A cubin whose header or digests do not match its bytes
 * is refused with the reason.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"
#include "cuda_internal.h"
#include "cuda_module_internal.h"

/* The refusal of a cubin: the reason the reader gives. */
static CUresult
cubin_refuse(enum cncubin_error err)
{
	char text[160];

	snprintf(text, sizeof(text), "the cuda-native cubin is refused: %s",
	    cncubin_strerror(err));
	return (cuda_module_refuse(CUDA_ERROR_INVALID_IMAGE, text));
}

/* Time: O(image bytes) for the digests.  Space: O(PTX bytes). */
static CUresult
cubin_read(const unsigned char *bytes, cuda_module_source *source)
{
	struct cncubin_info info;
	size_t total;
	enum cncubin_error err;

	err = cncubin_total_size(bytes, CNCUBIN_HEADER_MAX, &total);
	if (err == CNCUBIN_OK)
		err = cncubin_open(bytes, total, &info);
	if (err != CNCUBIN_OK)
		return (cubin_refuse(err));
	source->owned = malloc(info.ptx_bytes + 1);
	if (source->owned == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memcpy(source->owned, bytes + info.ptx_offset, info.ptx_bytes);
	source->owned[info.ptx_bytes] = '\0';
	source->ptx = source->owned;
	source->ptx_len = info.ptx_bytes;
	if (info.code_bytes > 0) {
		source->code = bytes + info.code_offset;
		source->code_len = info.code_bytes;
		source->code_sm = info.sm;
	}
	return (CUDA_SUCCESS);
}

/* Does the image start with the magic line of a cubin?  The image has no
 * length, so no byte is read after the first that differs: PTX text, which
 * ends at its NUL, never makes the comparison read past its end. */
static int
image_is_cubin(const unsigned char *bytes)
{
	static const char magic[] = CNCUBIN_MAGIC_LINE;
	size_t i;

	for (i = 0; i < sizeof(magic) - 1; i++)
		if (bytes[i] != (unsigned char)magic[i])
			return (0);
	return (1);
}

/* The same for the family of the magic, whatever the version. */
static int
image_is_cubin_family(const unsigned char *bytes)
{
	static const char family[] = "CUDA-NATIVE-CUBIN ";
	size_t i;

	for (i = 0; i < sizeof(family) - 1; i++)
		if (bytes[i] != (unsigned char)family[i])
			return (0);
	return (1);
}

CUresult
cuda_module_source_read(const void *image, cuda_module_source *source)
{
	const unsigned char *bytes = image;
	CUresult result;
	size_t len;

	memset(source, 0, sizeof(*source));
	if (image_is_cubin_family(bytes) && !image_is_cubin(bytes))
		return (cuda_module_refuse(CUDA_ERROR_NOT_SUPPORTED,
		    "a cuda-native cubin of another version is not supported: "
		    "this library loads version 2; build it again with ptxas"));
	if (image_is_cubin(bytes)) {
		result = cubin_read(bytes, source);
		if (result != CUDA_SUCCESS)
			cuda_module_source_free(source);
		return (result);
	}
	result = cuda_module_image_check(image, &len);
	if (result != CUDA_SUCCESS)
		return (result);
	source->ptx = image;
	source->ptx_len = len;
	return (CUDA_SUCCESS);
}

void
cuda_module_source_free(cuda_module_source *source)
{
	free(source->owned);
	memset(source, 0, sizeof(*source));
}
