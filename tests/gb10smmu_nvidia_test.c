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
 * driver/platform/nvidia/gb10/smmu/gb10smmu_*.c into gb10smmu_nvidia_case.inc beside this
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

/* A device the nvidia driver has claimed, in the tree: the name of a
 * device is the name of its driver, without the unit; the driver is
 * registered as DRIVER_MODULE(nvidia, vgapci, ...) in NVIDIA's
 * nvidia_pci.c. */
static struct fake_device fake_nvidia0 = { "nvidia", { NULL },
    { NULL }, 0 };

/* Devices whose names merely start with "nvidia". */
static struct fake_device fake_nvidiafb = { "nvidiafb", { NULL },
    { NULL }, 0 };
static struct fake_device fake_nvidia_modeset = { "nvidia-modeset",
    { NULL }, { NULL }, 0 };
static struct fake_device fake_gpu_nvidiafb = { "pci0", { "nvidiafb" },
    { NULL }, 0 };

/* The root of the tree, with that device under it. */
static struct fake_device fake_root = { "pci0", { NULL },
    { &fake_nvidia0 }, 1 };

/* The module's own names. */
static struct {
	device_t gpu_dev;
} sc;

static device_t root_bus = &fake_root;
static int fake_device_get_children_error;

/* The malloc types differ, and fake_free() records the ones it is given:
 * the list of children is the kernel's M_TEMP allocation, and freeing it
 * with another type is a bug the test must see. */
#define	M_TEMP		1
#define	M_DEVBUF	2
static int free_calls;
static int free_wrong_type;

static void
fake_free(void *p, int type)
{
	(void)p;
	free_calls++;
	if (type != M_TEMP)
		free_wrong_type++;
}

/* The module's free() is the kernel's free(ptr, type). */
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
	if (fake_device_get_children_error)
		return (12);
	*listp = dev->children;
	*countp = dev->nchildren;
	return (0);
}

/* The module's own nvidia_dev_attached() and nvidia_attached(). */
#include "gb10smmu_nvidia_case.inc"

static int failures;
static int checks;

static void
check(int ok, const char *what)
{
	checks++;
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
	check(free_calls > 0 && free_wrong_type == 0,
	    "the list of children is freed with M_TEMP");

	/* A name that only starts with "nvidia" is not the nvidia driver. */
	fake_root.children[0] = &fake_nvidiafb;
	check(nvidia_attached() == 0,
	    "a device named nvidiafb is not the nvidia driver");
	fake_root.children[0] = &fake_nvidia_modeset;
	check(nvidia_attached() == 0,
	    "a device named nvidia-modeset is not the nvidia driver");
	sc.gpu_dev = &fake_gpu_nvidiafb;
	check(nvidia_attached() == 0,
	    "a driver named nvidiafb on the GPU is not the nvidia driver");
	fake_root.children[0] = &fake_nvidia0;
	sc.gpu_dev = NULL;

	/* No children at all, and the walk failing: nothing found. */
	fake_root.nchildren = 0;
	check(nvidia_attached() == 0, "an empty tree has no nvidia driver");
	fake_root.nchildren = 1;
	fake_device_get_children_error = 1;
	check(nvidia_attached() == 0,
	    "a tree that cannot be walked is not taken for the nvidia driver");
	fake_device_get_children_error = 0;

	if (failures != 0) {
		printf("failed: %d of %d\n", failures, checks);
		return (1);
	}
	printf("passed: %d\n", checks);
	return (0);
}
