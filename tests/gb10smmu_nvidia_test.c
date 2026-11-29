/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gb10smmu_nvidia_test.c - the check for the nvidia driver, with fakes.
 *
 * The module refuses to attach while the nvidia driver is attached to the
 * GPU, and refuses to unload while it is.  The driver that is attached has
 * to be the nvidia driver: any other driver is none of the module's
 * business, and the message the module prints names the nvidia driver.
 *
 * The code under test is the module's own nvidia_attached() and
 * nvidia_dev_attached(): the shell test takes them out of
 * src/gb10-smmu/gb10smmu.c into gb10smmu_nvidia_case.inc beside this
 * file, so this test runs the code the module builds and not a copy of it.
 */
#include <stdio.h>
#include <string.h>

/* The fakes the module's check needs. */
typedef struct fake_device *device_t;
typedef struct fake_driver driver_t;

struct fake_driver {
	const char	*name;
};

struct fake_device {
	const char	*name;
	driver_t	 driver;
	struct fake_device *children[4];
	int		nchildren;
};

/* The GPU, with a driver that is not the nvidia driver. */
static struct fake_device fake_gpu_other = { "pci0", { "other" },
    { NULL }, 0 };

/* The GPU, with the nvidia driver on it. */
static struct fake_device fake_gpu_nvidia = { "pci0", { "nvidia" },
    { NULL }, 0 };

/* A device the nvidia driver has claimed, in the tree. */
static struct fake_device fake_nvidia0 = { "nvidia0", { NULL },
    { NULL }, 0 };

/* The root of the tree, with that device under it. */
static struct fake_device fake_root = { "pci0", { NULL },
    { &fake_nvidia0 }, 1 };

/* The module's own names. */
static struct {
	device_t gpu_dev;
} sc;

static device_t root_bus = &fake_root;

static void
fake_free(void *p, int type)
{
	(void)p;
	(void)type;
}

/* The module's free() is the kernel's free(ptr, type). */
#define	M_TEMP		0
#define	M_DEVBUF	0
#define	free(p, t)	fake_free((p), (t))

static const char *
device_get_name(device_t dev)
{
	return (dev->name);
}

static driver_t *
device_get_driver(device_t dev)
{
	return (dev->driver.name != NULL ? &dev->driver : NULL);
}

static int
device_get_children(device_t dev, device_t **listp, int *countp)
{
	*listp = dev->children;
	*countp = dev->nchildren;
	return (0);
}

/* The module's own nvidia_dev_attached() and nvidia_attached(). */
#include "gb10smmu_nvidia_case.inc"

static int failures;

static void
check(int ok, const char *what)
{
	if (ok) {
		printf("ok   %s\n", what);
		return;
	}
	failures++;
	printf("FAIL %s\n", what);
}

int
main(void)
{
	/* Another driver on the GPU: the module's business is not it. */
	fake_root.nchildren = 0;
	sc.gpu_dev = &fake_gpu_other;
	check(nvidia_attached() == 0,
	    "another driver on the GPU is not the nvidia driver");

	/* The nvidia driver on the GPU: the module has to see it. */
	sc.gpu_dev = &fake_gpu_nvidia;
	check(nvidia_attached() == 1,
	    "the nvidia driver on the GPU is found");

	/* The driver on the GPU says nothing, but the tree has a device
	 * the nvidia driver has claimed: that is still the nvidia driver. */
	sc.gpu_dev = NULL;
	fake_root.nchildren = 1;
	check(nvidia_attached() == 1,
	    "a device the nvidia driver has claimed is found in the tree");

	if (failures != 0) {
		printf("failed: %d\n", failures);
		return (1);
	}
	printf("passed: 3\n");
	return (0);
}
