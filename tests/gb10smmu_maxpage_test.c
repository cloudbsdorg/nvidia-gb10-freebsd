/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gb10smmu_maxpage_test.c - the writable page-size sysctl of the driver
 * patch, with fakes.
 *
 * hw.nvidia_gb10_max_page_size is the largest system-memory page size the
 * driver offers the resource manager.  It has to be a power of two from
 * PAGE_SIZE to 4 MiB; the sysctl refuses anything else with EINVAL and
 * keeps the value it had.  The code under test is the patch's own check
 * and handler, taken out of
 * patches/patch-zz-zgb10-zzzzmaxpage_nvidia_os.c into
 * gb10smmu_maxpage_case.inc beside this file.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#define	PAGE_SIZE	4096UL
#define	SYSCTL_HANDLER_ARGS	void *oidp, void *arg1, long arg2, struct sysctl_req *req

typedef uint64_t NvU64;

#define	__unused	__attribute__((unused))

/* The loader tunable: fake_tunable_set says whether the loader gave one,
 * and what. */
static int fake_tunable_set;
static uint64_t fake_tunable_value;

static int
fake_tunable_fetch(const char *name, uint64_t *data)
{
	(void)name;
	if (!fake_tunable_set)
		return (0);
	*data = fake_tunable_value;
	return (1);
}
#define	TUNABLE_UINT64_FETCH(path, var)	fake_tunable_fetch((path), (var))

struct sysctl_req {
	void		*newptr;
	int		 fake_error;	/* what the copy-in/copy-out returns */
	uint64_t	 newval;
};

static NvU64 os_max_page_size = PAGE_SIZE;

static int
sysctl_handle_64(void *oidp, void *arg1, int arg2, struct sysctl_req *req)
{
	uint64_t *p = arg1;

	(void)oidp;
	(void)arg2;
	if (req->fake_error != 0)
		return (req->fake_error);
	if (req->newptr != NULL)
		*p = req->newval;
	return (0);
}

#include "gb10smmu_maxpage_case.inc"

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

/* Write v through the handler; return its error. */
static int
set(uint64_t v)
{
	struct sysctl_req req = { &req, 0, v };

	return (nv_gb10_max_page_size_sysctl(NULL, NULL, 0, &req));
}

int
main(void)
{
	struct sysctl_req rd = { NULL, 0, 0 };
	int error;

	os_max_page_size = PAGE_SIZE;
	check(set(0) == EINVAL && os_max_page_size == PAGE_SIZE,
	    "zero is refused and the value is kept");
	check(set(1) == EINVAL, "1 byte is refused");
	check(set(PAGE_SIZE - 1) == EINVAL, "below PAGE_SIZE is refused");
	check(set(PAGE_SIZE + 1) == EINVAL, "not a multiple is refused");
	check(set(3 * PAGE_SIZE) == EINVAL, "not a power of two is refused");
	check(set(5UL << 20) == EINVAL, "5 MiB is refused");
	check(set(8UL << 20) == EINVAL, "above 4 MiB is refused");
	check(set(UINT64_MAX) == EINVAL, "UINT64_MAX is refused");
	check(set(1UL << 63) == EINVAL, "a huge power of two is refused");
	check(os_max_page_size == PAGE_SIZE,
	    "every refusal kept the old value");
	check(set(PAGE_SIZE) == 0 && os_max_page_size == PAGE_SIZE,
	    "PAGE_SIZE is accepted");
	check(set(64UL << 10) == 0 && os_max_page_size == (64UL << 10),
	    "64 KiB is accepted");
	check(set(4UL << 20) == 0 && os_max_page_size == (4UL << 20),
	    "4 MiB is accepted");

	/* A read changes nothing; a copy error comes back and changes
	 * nothing either. */
	error = nv_gb10_max_page_size_sysctl(NULL, NULL, 0, &rd);
	check(error == 0 && os_max_page_size == (4UL << 20),
	    "a read leaves the value");
	{
		struct sysctl_req bad = { &bad, 14, 8192 };

		error = nv_gb10_max_page_size_sysctl(NULL, NULL, 0, &bad);
		check(error == 14 && os_max_page_size == (4UL << 20),
		    "a copy error is returned and the value is kept");
	}

	/* The loader tunable: unset keeps the default; a good value is
	 * applied; a bad one is ignored and the default stays. */
	os_max_page_size = PAGE_SIZE;
	fake_tunable_set = 0;
	nv_gb10_max_page_size_init(NULL);
	check(os_max_page_size == PAGE_SIZE, "no tunable: the default stays");
	fake_tunable_set = 1;
	fake_tunable_value = 3;
	nv_gb10_max_page_size_init(NULL);
	check(os_max_page_size == PAGE_SIZE, "tunable 3 is ignored");
	fake_tunable_value = 0;
	nv_gb10_max_page_size_init(NULL);
	check(os_max_page_size == PAGE_SIZE, "tunable 0 is ignored");
	fake_tunable_value = 8UL << 20;
	nv_gb10_max_page_size_init(NULL);
	check(os_max_page_size == PAGE_SIZE, "tunable 8 MiB is ignored");
	fake_tunable_value = 4UL << 20;
	nv_gb10_max_page_size_init(NULL);
	check(os_max_page_size == (4UL << 20), "tunable 4 MiB is applied");

	if (failures != 0) {
		printf("failed: %d of %d\n", failures, checks);
		return (1);
	}
	printf("passed: %d\n", checks);
	return (0);
}
