/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cncubin.h"
#include "cuda_internal.h"
#include "cuda_module_internal.h"

/* The largest native image has a header, compiled code and PTX. */
#define MODULE_FILE_MAX (CNCUBIN_HEADER_MAX + CNCUBIN_CODE_MAX + CNCUBIN_PTX_MAX)

static CUresult
load_bytes(CUmodule *module, unsigned char *data, size_t size)
{
	static const char magic[] = CNCUBIN_MAGIC_LINE;
	size_t total;

	/* cuModuleLoadData receives no length. Check a native header against
	 * the actual file before that interface can trust the declared size. */
	data[size] = '\0';
	if (size >= sizeof(magic) - 1 &&
	    memcmp(data, magic, sizeof(magic) - 1) == 0) {
		if (cncubin_total_size(data, size, &total) != CNCUBIN_OK ||
		    total != size)
			return (CUDA_ERROR_INVALID_IMAGE);
	} else if (memchr(data, '\0', size - 1) != NULL)
		return (CUDA_ERROR_INVALID_IMAGE);
	return (cuModuleLoadData(module, data));
}

/* The whole file from offset zero, wherever the descriptor stands: the
 * descriptor's own offset is neither used nor moved. */
static int
read_whole(int fd, unsigned char *data, size_t size)
{
	size_t done = 0;
	ssize_t got;

	while (done < size) {
		got = pread(fd, data + done, size - done, (off_t)done);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return (-1);
		done += (size_t)got;
	}
	return (0);
}

CUresult
cuda_module_load_fd(CUmodule *module, int fd, void *(*allocate)(size_t))
{
	struct stat st;
	unsigned char *data;
	size_t size;
	CUresult result;

	if (fstat(fd, &st) != 0)
		return (CUDA_ERROR_OPERATING_SYSTEM);
	if (!S_ISREG(st.st_mode) || st.st_size <= 0 ||
	    st.st_size > MODULE_FILE_MAX)
		return (CUDA_ERROR_INVALID_IMAGE);
	size = (size_t)st.st_size;
	data = allocate(size + 1);
	if (data == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (read_whole(fd, data, size) != 0)
		result = CUDA_ERROR_OPERATING_SYSTEM;
	else
		result = load_bytes(module, data, size);
	free(data);
	return (result);
}

CUresult
cuModuleLoad(CUmodule *module, const char *fname)
{
	CUresult result;
	int fd;

	if (module == NULL || fname == NULL || *fname == '\0')
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_current_context() == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	fd = open(fname, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return (errno == ENOENT || errno == ENOTDIR ?
		    CUDA_ERROR_FILE_NOT_FOUND : CUDA_ERROR_OPERATING_SYSTEM);
	result = cuda_module_load_fd(module, fd, malloc);
	(void)close(fd);
	return (result);
}
