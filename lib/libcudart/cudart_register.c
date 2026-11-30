/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registration contract of clang's CUDA mode.  The generated code of a
 * CUDA module registers its fat binary, registers every kernel of it with
 * the host stub that stands for the kernel on the host, and then launches
 * the kernel through that stub.  The runtime keeps the registrations, copies
 * the PTX image of each fat binary, and loads it as a driver module on the
 * first launch on a device, so a launch is answered by the driver function
 * of its kernel.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cnfatbin.h"
#include "cudart_internal.h"

/* The wrapper clang's generated code hands to the registration. */
struct cudart_fatbin_wrapper {
	int magic;
	int version;
	const void *data;
	void *unused;
};

#define CUDART_FATBIN_WRAPPER_MAGIC 0x466243b1
#define CUDART_FATBIN_MAGIC "CUDA-NATIVE-STUB-FATBIN 1\n"
#define CUDART_FATBIN_TERMINATOR "---\n"
/* The header of a fat binary is bounded; the scan of it stops there. */
#define CUDART_FATBIN_HEADER_LIMIT (64 * 1024)
/* The longest header line and the largest PTX image the runtime accepts; the
 * image limit is the one the driver holds. */
#define CUDART_FATBIN_LINE_LIMIT 256
#define CUDART_FATBIN_PTX_DEFAULT_LIMIT (256UL * 1024 * 1024)
#ifdef CUDA_NATIVE_TESTING
/* A test lowers the cap to reach the oversized-image path without an image
 * of that size; zero is a cap of zero, and the reset restores the default.
 * Declared in cudart_internal.h under the same macro. */
static unsigned long ptx_limit = CUDART_FATBIN_PTX_DEFAULT_LIMIT;
#define CUDART_FATBIN_PTX_LIMIT ptx_limit
void
cudart_test_set_ptx_limit(unsigned long limit)
{
	ptx_limit = limit;
}

void
cudart_test_reset_ptx_limit(void)
{
	ptx_limit = CUDART_FATBIN_PTX_DEFAULT_LIMIT;
}
#else
#define CUDART_FATBIN_PTX_LIMIT CUDART_FATBIN_PTX_DEFAULT_LIMIT
#endif

/* One registered kernel.  The list is in registration order. */
struct cudart_kernel {
	struct cudart_kernel *next;
	struct cudart_fatbin *fatbin;
	const void *host_stub;
	char *name;
	char *device_func;
	/* The driver function of the kernel on each device, resolved on the
	 * first launch there. */
	CUfunction functions[CUDART_MAX_DEVICES];
};

/* One registered fat binary.  The handle is the first member, so the
 * handle the registration hands out is the address of the record and the
 * registration takes it back. */
struct cudart_fatbin {
	void *handle;
	unsigned members;
	/* The PTX member of the container, copied at the registration and
	 * ended with a NUL: it is the module image the driver loads. */
	char *ptx;
	size_t ptx_length;
	/* The module of the fat binary on each device, loaded on the first
	 * launch there. */
	CUmodule modules[CUDART_MAX_DEVICES];
	struct cudart_kernel **kernels;
	size_t kernel_count;
	size_t kernel_capacity;
};

_Static_assert(offsetof(struct cudart_fatbin, handle) == 0,
    "the handle must be first: the record is cast back from the handle");

static struct cudart_kernel *kernel_list;
static unsigned kernel_total;
static struct cudart_fatbin *fatbins[CUDART_MAX_FATBINS];
static size_t fatbin_count;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;

/* The configuration of the launch that follows.  It is per thread: two
 * threads that launch at the same time have their own configuration. */
struct cudart_launch_config {
	dim3 grid;
	dim3 block;
	size_t shared_mem;
	void *stream;
	int pushed;
};

static _Thread_local struct cudart_launch_config launch_config;

/* The record of a fat binary, from the handle it was given. */
static struct cudart_fatbin *
fatbin_from_handle(void **handle)
{
	return ((struct cudart_fatbin *)handle);
}

/*
 * The members of the container of this SDK: a magic line, one line per
 * member ("member kind=K sm=N size=B sha256=H"), and a terminator line; the
 * images follow, one after the other, each as long as its line says.  The
 * runtime counts the members of the header and finds the first PTX image: it
 * is the one the driver can load.  The images are never read here beyond
 * the PTX one, and that one is copied by the caller.
 */
static int
container_parse(const char *data, size_t bound, unsigned *members,
    size_t *ptx_offset, size_t *ptx_length)
{
	size_t used = sizeof(CUDART_FATBIN_MAGIC) - 1;
	const char *line = data + used;
	size_t payload = 0;
	unsigned count = 0;
	int have_ptx = 0;

	*ptx_offset = 0;
	*ptx_length = 0;
	for (;;) {
		size_t limit = CUDART_FATBIN_HEADER_LIMIT - used;
		const char *newline;
		size_t length, offset;
		int nul = 0;

		/* Where the object that holds the container ends, the scan
		 * ends. */
		if (limit > (used < bound ? bound - used : 0))
			limit = used < bound ? bound - used : 0;
		if (limit == 0)
			return (-1);
		newline = memchr(line, '\n', limit);
		if (newline == NULL)
			return (-1);
		length = (size_t)(newline - line) + 1;
		for (offset = 0; offset < length; offset++)
			if (line[offset] == '\0') {
				nul = 1;
				break;
			}
		if (nul)
			return (-1);
		if (length == sizeof(CUDART_FATBIN_TERMINATOR) - 1 &&
		    memcmp(line, CUDART_FATBIN_TERMINATOR, length) == 0) {
			*members = count;
			if (have_ptx)
				*ptx_offset += used + length;
			return (0);
		}
		{
			char text[CUDART_FATBIN_LINE_LIMIT];
			char kind[16];
			unsigned long long size;

			if (length >= sizeof(text))
				return (-1);
			memcpy(text, line, length - 1);
			text[length - 1] = '\0';
			if (sscanf(text, "member kind=%15s sm=%*u size=%llu",
			    kind, &size) != 2)
				return (-1);
			if (size > CUDART_FATBIN_PTX_LIMIT)
				return (-1);
			if (!have_ptx && strcmp(kind, "ptx") == 0 && size > 0) {
				have_ptx = 1;
				*ptx_offset = payload;
				*ptx_length = (size_t)size;
			}
			payload += (size_t)size;
		}
		count++;
		used += length;
		line = newline + 1;
	}
}


/* Keep the reason a member was skipped, the first of the strongest kind: a
 * member that is not PTX at all is the weakest reason, and the reason of a
 * PTX member that was refused replaces it.  The text of a member is data of
 * the container, so it is cut to printable characters. */
static void
skip(struct cudart_container_info *info, uint64_t index, const char *what,
    const char *detail, int weak)
{
	size_t at;

	info->skipped++;
	/* A member that is not PTX at all is the weakest reason: a PTX member
	 * that was refused explains more and takes its place. */
	if (info->skip_reason[0] != '\0' && (weak || !info->skip_weak))
		return;
	info->skip_weak = weak;
	snprintf(info->skip_reason, sizeof(info->skip_reason),
	    "member %u %s %.48s", (unsigned)index, what, detail);
	for (at = 0; info->skip_reason[at] != '\0'; at++)
		if ((unsigned char)info->skip_reason[at] < 0x20 ||
		    (unsigned char)info->skip_reason[at] > 0x7e)
			info->skip_reason[at] = '?';
}

/*
 * The OffloadBinary container (LLVM's layout, version 2) that clang's CUDA
 * driver builds with this SDK's fatbinary: the reader of the SDK checks the
 * header, the entries table, every string and every image against the size
 * given, and the digest of every member that has one.  The runtime then
 * takes the first PTX member of the nvptx64 triple; the driver loads PTX
 * only.  A member of another triple, or of an offload kind that is not
 * CUDA is refused by the reader.
 */
int
cudart_offload_scan(const void *data, size_t size,
    struct cudart_container_info *info)
{
	struct cnfatbin_container container;
	enum cnfatbin_error err;
	uint64_t i;

	memset(info, 0, sizeof(*info));
	if (data == NULL) {
		snprintf(info->error, sizeof(info->error),
		    "the fat binary carries no data");
		return (-1);
	}
	err = cnfatbin_open(data, size, &container);
	if (err != CNFATBIN_OK) {
		snprintf(info->error, sizeof(info->error),
		    "the OffloadBinary container is refused: %s",
		    cnfatbin_strerror(err));
		return (-1);
	}
	if (container.entries_count == 0) {
		cnfatbin_close(&container);
		snprintf(info->error, sizeof(info->error),
		    "the OffloadBinary container holds no members");
		return (-1);
	}
	info->members = (unsigned)container.entries_count;
	for (i = 0; i < container.entries_count; i++) {
		const struct cnfatbin_member *member = &container.members[i];
		int is_ptx;

		if (strcmp(member->triple, CNFATBIN_TRIPLE) != 0) {
			skip(info, i, "is for the triple", member->triple, 0);
			continue;
		}
		is_ptx = member->image_kind == CNFATBIN_IMG_PTX ||
		    (member->image_kind == CNFATBIN_IMG_NONE &&
		    member->has_format &&
		    strcmp(member->format, CNFATBIN_FORMAT_PTX) == 0);
		if (!is_ptx) {
			skip(info, i, "is not PTX, its kind is",
			    cnfatbin_image_kind_name(member->image_kind), 1);
			continue;
		}
		if (member->image_size == 0) {
			skip(info, i, "is PTX with", "no bytes", 0);
			continue;
		}
		/* The reader checked the range; the limit of the driver is
		 * the runtime's own, and a member over it is passed by. */
		if (member->image_size > CUDART_FATBIN_PTX_LIMIT) {
			char detail[48];

			snprintf(detail, sizeof(detail), "%llu bytes, over %lu",
			    (unsigned long long)member->image_size,
			    CUDART_FATBIN_PTX_LIMIT);
			skip(info, i, "is PTX of", detail, 0);
			continue;
		}
		if (member->image_offset > size ||
		    member->image_size > size - member->image_offset) {
			cnfatbin_close(&container);
			snprintf(info->error, sizeof(info->error),
			    "the PTX image of member %u is outside the "
			    "container; regenerate the fat binary",
			    (unsigned)i);
			return (-1);
		}
		info->ptx_offset = (size_t)member->image_offset;
		info->ptx_length = (size_t)member->image_size;
		break;
	}
	cnfatbin_close(&container);
	return (0);
}

static void **
fatbin_refused(const char *reason)
{
	fprintf(stderr, "libcudart: %s; the fat binary was not registered\n",
	    reason);
	return (NULL);
}
/* The magic line of the legacy container; the caller has checked that the
 * object holds all of it. */
static int
legacy_magic(const void *data)
{
	const unsigned char *p = data;
	size_t i;

	for (i = 0; i < sizeof(CUDART_FATBIN_MAGIC) - 1; i++)
		if (p[i] != (unsigned char)CUDART_FATBIN_MAGIC[i])
			return (0);
	return (1);
}

/*
 * Read the container the wrapper points at, whichever of the two formats it
 * is in: the members, and where the PTX image is.  The reason of a refusal
 * is written to reason.  Time: O(members).  Space: O(1).
 */
static int
container_read(const void *data, unsigned *members_out, size_t *ptx_offset_out,
    size_t *ptx_length_out, char *reason, size_t reason_size)
{
	unsigned members = 0;
	size_t ptx_offset = 0, ptx_length = 0, bound;

	bound = cnfatbin_bound(data);
	/* Nothing says where memory of no loaded object and no registered
	 * mapping ends: no byte of it is read. */
	if (bound == 0) {
		snprintf(reason, reason_size, "%s", "the fat binary is not in "
		    "a loaded object and its memory was not registered with "
		    "cnfatbin_register_mapping()");
		return (-1);
	}
	if (bound >= CNFATBIN_HEADER_SIZE &&
	    cnfatbin_has_magic(data, bound)) {
		struct cudart_container_info info;
		uint64_t claimed = 0;

		/* The container names its own length, but a length is not a
		 * bound: the bytes the pointer names end where the object
		 * that holds it ends. */
		enum cnfatbin_error peek = cnfatbin_peek_size(data, bound,
		    &claimed);

		if (peek != CNFATBIN_OK) {
			snprintf(reason, reason_size, "the OffloadBinary "
			    "container is refused: %s", cnfatbin_strerror(peek));
			return (-1);
		}
		if (claimed > bound) {
			snprintf(reason, reason_size, "the OffloadBinary "
			    "container claims more bytes than its object holds");
			return (-1);
		}
		if (cudart_offload_scan(data, (size_t)claimed, &info) != 0) {
			snprintf(reason, reason_size, "%s", info.error);
			return (-1);
		}
		if (info.ptx_length == 0)
			fprintf(stderr, "libcudart: no PTX member for "
			    "nvptx64-nvidia-cuda: %s; the fat binary needs "
			    "PTX for that triple, within the size the "
			    "runtime takes\n", info.skipped > 0 ?
			    info.skip_reason : "the container holds none");
		members = info.members;
		ptx_offset = info.ptx_offset;
		ptx_length = info.ptx_length;
	} else if (bound < sizeof(CUDART_FATBIN_MAGIC) - 1 ||
	    !legacy_magic(data)) {
		snprintf(reason, reason_size, "%s", "the fat binary data is not "
		    "a container of this SDK; rebuild it with fatbinary");
		return (-1);
	} else if (container_parse(data, bound, &members, &ptx_offset,
	    &ptx_length) != 0 || ptx_offset > bound ||
	    ptx_length > bound - ptx_offset) {
		snprintf(reason, reason_size, "%s",
		    "the fat binary header does not end where it must");
		return (-1);
	}

	*members_out = members;
	*ptx_offset_out = ptx_offset;
	*ptx_length_out = ptx_length;
	return (0);
}

void **
__cudaRegisterFatBinary(void *wrapper_pointer)
{
	struct cudart_fatbin_wrapper *wrapper = wrapper_pointer;
	struct cudart_fatbin *record;
	unsigned members = 0;
	size_t ptx_offset = 0, ptx_length = 0;
	char reason[128];

	if (wrapper == NULL || wrapper->magic != CUDART_FATBIN_WRAPPER_MAGIC)
		return (fatbin_refused("the fat binary wrapper is not one of ours"));
	if (wrapper->data == NULL)
		return (fatbin_refused("the fat binary carries no data"));
	if (container_read(wrapper->data, &members, &ptx_offset, &ptx_length,
	    reason, sizeof(reason)) != 0)
		return (fatbin_refused(reason));

	pthread_mutex_lock(&registry_lock);
	if (fatbin_count >= CUDART_MAX_FATBINS) {
		pthread_mutex_unlock(&registry_lock);
		return (fatbin_refused("the runtime holds as many fat binaries "
		    "as it can"));
	}
	record = calloc(1, sizeof(*record));
	if (record == NULL) {
		pthread_mutex_unlock(&registry_lock);
		return (fatbin_refused("host memory is exhausted"));
	}
	record->members = members;
	if (ptx_length > 0) {
		record->ptx = malloc(ptx_length + 1);
		if (record->ptx == NULL) {
			free(record);
			pthread_mutex_unlock(&registry_lock);
			return (fatbin_refused("host memory is exhausted"));
		}
		memcpy(record->ptx, (const char *)wrapper->data + ptx_offset,
		    ptx_length);
		record->ptx[ptx_length] = '\0';
		record->ptx_length = ptx_length;
	}
	fatbins[fatbin_count++] = record;
	pthread_mutex_unlock(&registry_lock);
	return (&record->handle);
}

void
__cudaRegisterFatBinaryEnd(void **handle)
{
	/* Every kernel of the fat binary is registered by the time the
	 * registration ends; the runtime keeps the registration as it is. */
	(void)handle;
}

void
__cudaUnregisterFatBinary(void **handle)
{
	struct cudart_fatbin *record;
	size_t index, i;

	if (handle == NULL)
		return;
	pthread_mutex_lock(&registry_lock);
	for (index = 0; index < fatbin_count; index++)
		if (fatbins[index] == fatbin_from_handle(handle))
			break;
	if (index == fatbin_count) {
		pthread_mutex_unlock(&registry_lock);
		return;
	}
	record = fatbins[index];
	for (i = index + 1; i < fatbin_count; i++)
		fatbins[i - 1] = fatbins[i];
	fatbin_count--;
	for (i = 0; i < record->kernel_count; i++) {
		struct cudart_kernel *previous = NULL;
		struct cudart_kernel *current = kernel_list;

		while (current != NULL) {
			if (current == record->kernels[i]) {
				if (previous == NULL)
					kernel_list = current->next;
				else
					previous->next = current->next;
				free(current->name);
				free(current->device_func);
				free(current);
				kernel_total--;
				break;
			}
			previous = current;
			current = current->next;
		}
	}
	for (i = 0; i < CUDART_MAX_DEVICES; i++)
		if (record->modules[i] != NULL)
			(void)cuModuleUnload(record->modules[i]);
	free(record->kernels);
	free(record->ptx);
	free(record);
	pthread_mutex_unlock(&registry_lock);
}

/* #lizard forgives -- clang's CUDA registration ABI passes exactly ten arguments */
int
__cudaRegisterFunction(void **handle, const void *host_func,
    const char *device_func, const char *device_name, int thread_limit,
    void *tid, void *bid, void *block_dim, void *grid_dim, void *word_size)
{
	struct cudart_fatbin *record = NULL;
	struct cudart_kernel *kernel;
	const char *name;
	size_t i, capacity;

	(void)thread_limit;
	(void)tid;
	(void)bid;
	(void)block_dim;
	(void)grid_dim;
	(void)word_size;
	if (handle == NULL)
		return (1);

	pthread_mutex_lock(&registry_lock);
	for (i = 0; i < fatbin_count; i++)
		if (fatbins[i] == fatbin_from_handle(handle)) {
			record = fatbins[i];
			break;
		}
	if (record == NULL || kernel_total >= CUDART_MAX_KERNELS) {
		pthread_mutex_unlock(&registry_lock);
		return (1);
	}
	/* The room for the kernel is made before the kernel is made, so a
	 * failure leaves the registration as it was. */
	if (record->kernel_count == record->kernel_capacity) {
		struct cudart_kernel **kernels;

		capacity = record->kernel_capacity == 0 ? 4 :
		    record->kernel_capacity * 2;
		kernels = realloc(record->kernels, capacity * sizeof(*kernels));
		if (kernels == NULL) {
			pthread_mutex_unlock(&registry_lock);
			return (1);
		}
		record->kernels = kernels;
		record->kernel_capacity = capacity;
	}
	kernel = calloc(1, sizeof(*kernel));
	if (kernel == NULL) {
		pthread_mutex_unlock(&registry_lock);
		return (1);
	}
	/* The name of the kernel is the one the fat binary gives it; the
	 * device function name is the same name in the form the driver
	 * uses. */
	name = device_name != NULL ? device_name : device_func;
	if (name == NULL)
		name = "";
	kernel->name = strdup(name);
	if (kernel->name == NULL) {
		free(kernel);
		pthread_mutex_unlock(&registry_lock);
		return (1);
	}
	kernel->device_func = device_func != NULL ? strdup(device_func) : NULL;
	if (device_func != NULL && kernel->device_func == NULL) {
		free(kernel->name);
		free(kernel);
		pthread_mutex_unlock(&registry_lock);
		return (1);
	}
	kernel->fatbin = record;
	kernel->host_stub = host_func;
	/* The list keeps the order of the registration. */
	if (kernel_list == NULL) {
		kernel_list = kernel;
	} else {
		struct cudart_kernel *last = kernel_list;

		while (last->next != NULL)
			last = last->next;
		last->next = kernel;
	}
	kernel_total++;
	record->kernels[record->kernel_count++] = kernel;
	pthread_mutex_unlock(&registry_lock);
	return (0);
}

void
__cudaRegisterVar(void **handle, void *host_var, const char *device_address,
    const char *device_name, int external, size_t size, int constant,
    int global)
{
	/* The runtime holds no variable of a device: the driver cannot
	 * read one yet. */
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)external;
	(void)size;
	(void)constant;
	(void)global;
}

void
__cudaRegisterManagedVar(void **handle, void *host_var,
    const char *device_address, const char *device_name, size_t size,
    int flags)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)size;
	(void)flags;
}

void
__cudaRegisterSurface(void **handle, void *host_var,
    const char *device_address, const char *device_name, int external,
    int dim)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)external;
	(void)dim;
}

void
__cudaRegisterTexture(void **handle, void *host_var,
    const char *device_address, const char *device_name, int normalized,
    int external, int dim)
{
	(void)handle;
	(void)host_var;
	(void)device_address;
	(void)device_name;
	(void)normalized;
	(void)external;
	(void)dim;
}

unsigned int
__cudaPushCallConfiguration(dim3 gridDim, dim3 blockDim, size_t sharedMem,
    void *stream)
{
	launch_config.grid = gridDim;
	launch_config.block = blockDim;
	launch_config.shared_mem = sharedMem;
	launch_config.stream = stream;
	launch_config.pushed = 1;
	return (0);
}

int
__cudaPopCallConfiguration(dim3 *gridDim, dim3 *blockDim, size_t *sharedMem,
    void **stream)
{
	/* A configuration is popped once, by the launch it was pushed for.
	 * A pop with none pushed is a launch without a configuration. */
	if (!launch_config.pushed)
		return ((int)cudart_fail(cudaErrorInvalidConfiguration,
		    "no launch configuration was pushed for this launch"));
	launch_config.pushed = 0;
	if (gridDim != NULL)
		*gridDim = launch_config.grid;
	if (blockDim != NULL)
		*blockDim = launch_config.block;
	if (sharedMem != NULL)
		*sharedMem = launch_config.shared_mem;
	if (stream != NULL)
		*stream = launch_config.stream;
	return (0);
}

const char *
cudart_kernel_lookup(const void *host_stub)
{
	/* The name is copied out under the lock: the registration of a
	 * kernel can be taken away by another thread, and the caller must
	 * not read a name that is gone. */
	static _Thread_local char buffer[256];
	struct cudart_kernel *kernel;
	int found = 0;

	pthread_mutex_lock(&registry_lock);
	for (kernel = kernel_list; kernel != NULL; kernel = kernel->next)
		if (kernel->host_stub == host_stub) {
			if (strlen(kernel->name) < sizeof(buffer)) {
				memcpy(buffer, kernel->name,
				    strlen(kernel->name) + 1);
				found = 1;
			}
			break;
		}
	pthread_mutex_unlock(&registry_lock);
	return (found ? buffer : NULL);
}

cudaError_t
cudart_kernel_function(const void *host_stub, int device, CUfunction *function)
{
	struct cudart_kernel *kernel;
	cudaError_t status = cudaSuccess;
	CUresult result;

	if (device < 0 || device >= CUDART_MAX_DEVICES)
		return (cudart_fail(cudaErrorInvalidDevice,
		    "the device ordinal is outside the devices the runtime "
		    "holds"));
	pthread_mutex_lock(&registry_lock);
	for (kernel = kernel_list; kernel != NULL; kernel = kernel->next)
		if (kernel->host_stub == host_stub)
			break;
	if (kernel == NULL) {
		pthread_mutex_unlock(&registry_lock);
		return (cudart_fail(cudaErrorInvalidDeviceFunction,
		    "the host stub names no registered kernel; the runtime "
		    "cannot launch it"));
	}
	if (kernel->functions[device] != NULL) {
		*function = kernel->functions[device];
		pthread_mutex_unlock(&registry_lock);
		return (cudaSuccess);
	}
	if (kernel->fatbin->ptx == NULL) {
		pthread_mutex_unlock(&registry_lock);
		return (cudart_fail(cudaErrorNoKernelImageForDevice,
		    "the fat binary of the kernel holds no PTX image and the "
		    "driver loads PTX only; compile with "
		    "--cuda-include-ptx=sm_120 (or your arch)"));
	}
	if (kernel->fatbin->modules[device] == NULL) {
		CUmodule module = NULL;

		result = cuModuleLoadData(&module, kernel->fatbin->ptx);
		if (result != CUDA_SUCCESS) {
			pthread_mutex_unlock(&registry_lock);
			return (cudart_driver_fail(result,
			    "the driver did not load the module of the fat "
			    "binary"));
		}
		kernel->fatbin->modules[device] = module;
	}
	result = cuModuleGetFunction(function, kernel->fatbin->modules[device],
	    kernel->name);
	if (result == CUDA_ERROR_NOT_FOUND && kernel->device_func != NULL &&
	    strcmp(kernel->device_func, kernel->name) != 0)
		result = cuModuleGetFunction(function,
		    kernel->fatbin->modules[device], kernel->device_func);
	if (result != CUDA_SUCCESS)
		status = cudart_driver_fail(result,
		    "the module holds no function of the name of the kernel");
	else
		kernel->functions[device] = *function;
	pthread_mutex_unlock(&registry_lock);
	return (status);
}

void
cudart_modules_drop_device(int device)
{
	struct cudart_kernel *kernel;
	size_t i;

	if (device < 0 || device >= CUDART_MAX_DEVICES)
		return;
	pthread_mutex_lock(&registry_lock);
	for (kernel = kernel_list; kernel != NULL; kernel = kernel->next)
		kernel->functions[device] = NULL;
	for (i = 0; i < fatbin_count; i++)
		if (fatbins[i]->modules[device] != NULL) {
			(void)cuModuleUnload(fatbins[i]->modules[device]);
			fatbins[i]->modules[device] = NULL;
		}
	pthread_mutex_unlock(&registry_lock);
}

unsigned
cudart_kernel_count(void)
{
	unsigned count;

	pthread_mutex_lock(&registry_lock);
	count = kernel_total;
	pthread_mutex_unlock(&registry_lock);
	return (count);
}

int
cudart_kernel_name_at(unsigned index, char *buffer, size_t size)
{
	struct cudart_kernel *kernel;
	unsigned position = 0;
	int found = 0;

	if (buffer == NULL || size == 0)
		return (0);
	pthread_mutex_lock(&registry_lock);
	for (kernel = kernel_list; kernel != NULL; kernel = kernel->next) {
		if (position == index) {
			/* The name is written whole or not at all. */
			if (strlen(kernel->name) < size) {
				memcpy(buffer, kernel->name,
				    strlen(kernel->name) + 1);
				found = 1;
			}
			break;
		}
		position++;
	}
	pthread_mutex_unlock(&registry_lock);
	return (found);
}

unsigned
cudaNativeKernelCount(void)
{
	return (cudart_kernel_count());
}

int
cudaNativeKernelName(unsigned index, char *buffer, size_t size)
{
	return (cudart_kernel_name_at(index, buffer, size));
}

int
cudaNativeKernelHostStub(const void *hostStub, char *buffer, size_t size)
{
	const char *name;

	if (buffer == NULL || size == 0)
		return (0);
	name = cudart_kernel_lookup(hostStub);
	if (name == NULL)
		return (0);
	if (strlen(name) >= size)
		return (0);
	memcpy(buffer, name, strlen(name) + 1);
	return (1);
}

unsigned
cudaNativeFatBinaryCount(void)
{
	unsigned count;

	pthread_mutex_lock(&registry_lock);
	count = (unsigned)fatbin_count;
	pthread_mutex_unlock(&registry_lock);
	return (count);
}

int
cudaNativeFatBinaryMembers(unsigned index, unsigned *members)
{
	int found = 0;

	if (members == NULL)
		return (0);
	pthread_mutex_lock(&registry_lock);
	if (index < fatbin_count) {
		*members = fatbins[index]->members;
		found = 1;
	}
	pthread_mutex_unlock(&registry_lock);
	return (found);
}
