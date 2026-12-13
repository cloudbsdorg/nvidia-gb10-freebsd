/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cudadevrt.c - libcudadevrt.a: the host-side archive the link line of a
 * CUDA program names (-lcudadevrt).  It holds the version of the device
 * runtime, the list of its device entry points with what each requires of
 * the architecture, and the size of the barrier word of a cooperative
 * launch.  The device half lives in libdevice.10.bc.  Device-side dynamic
 * parallelism (cudaLaunchDevice) is not in it: see libcudadevrt(3).
 */
#include <stddef.h>

#include "cuda_native_devrt.h"

#define DEVRT_STRINGIZE_(x) #x
#define DEVRT_STRINGIZE(x) DEVRT_STRINGIZE_(x)
/* The multipliers of the single-number form of a release. */
#define DEVRT_MAJOR_UNIT 10000
#define DEVRT_MINOR_UNIT 100

/* The architectures an entry needs: the memory model that acquire and
 * release at device scope rely on starts at sm_70; programmatic dependent
 * launch starts at sm_90. */
#define DEVRT_SM_MEMORY_MODEL 70
#define DEVRT_SM_DEPENDENT_LAUNCH 90

struct devrt_entry {
	const char *name;
	int min_sm;
	int provided;
};

/* The entry points of the device runtime, in the order the manual lists
 * them.  provided says whether libdevice.10.bc defines the entry. */
static const struct devrt_entry entries[] = {
	{ "__cuda_native_grid_sync", DEVRT_SM_MEMORY_MODEL, 0 },
	{ "__cuda_native_griddepcontrol_wait", DEVRT_SM_DEPENDENT_LAUNCH, 0 },
	{ "__cuda_native_griddepcontrol_launch_dependents",
	    DEVRT_SM_DEPENDENT_LAUNCH, 0 },
};
#define DEVRT_ENTRY_COUNT (sizeof(entries) / sizeof(entries[0]))

int
cudaNativeDevrtVersion(void)
{
	return (CUDA_NATIVE_DEVRT_VERSION_MAJOR * DEVRT_MAJOR_UNIT +
	    CUDA_NATIVE_DEVRT_VERSION_MINOR * DEVRT_MINOR_UNIT +
	    CUDA_NATIVE_DEVRT_VERSION_PATCH);
}

const char *
cudaNativeDevrtVersionString(void)
{
	return (DEVRT_STRINGIZE(CUDA_NATIVE_DEVRT_VERSION_MAJOR) "."
	    DEVRT_STRINGIZE(CUDA_NATIVE_DEVRT_VERSION_MINOR) "."
	    DEVRT_STRINGIZE(CUDA_NATIVE_DEVRT_VERSION_PATCH));
}

void
cudaNativeDevrtVersionParts(int *major, int *minor, int *patch)
{
	if (major != NULL)
		*major = CUDA_NATIVE_DEVRT_VERSION_MAJOR;
	if (minor != NULL)
		*minor = CUDA_NATIVE_DEVRT_VERSION_MINOR;
	if (patch != NULL)
		*patch = CUDA_NATIVE_DEVRT_VERSION_PATCH;
}

size_t
cudaNativeDevrtBarrierBytes(void)
{
	return (CUDA_NATIVE_DEVRT_BARRIER_BYTES);
}

unsigned
cudaNativeDevrtEntryCount(void)
{
	return ((unsigned)DEVRT_ENTRY_COUNT);
}

const char *
cudaNativeDevrtEntryName(unsigned index)
{
	return (index < DEVRT_ENTRY_COUNT ? entries[index].name : NULL);
}

int
cudaNativeDevrtEntryMinSm(unsigned index)
{
	return (index < DEVRT_ENTRY_COUNT ? entries[index].min_sm : 0);
}

int
cudaNativeDevrtEntryProvided(unsigned index)
{
	return (index < DEVRT_ENTRY_COUNT ? entries[index].provided : 0);
}
