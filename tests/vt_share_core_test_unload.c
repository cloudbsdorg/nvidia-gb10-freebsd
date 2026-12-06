/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

/*
 * The unload gives the vt backend back before it frees anything: a fake
 * release that fails (EBUSY) must be passed on, one that is not asked for
 * must not run.
 */
struct release_fake {
	int calls;
	int result;
	void *seen;
};

static int
release_fake_fn(void *arg)
{
	struct release_fake *fake;

	fake = arg;
	fake->calls++;
	fake->seen = arg;
	return (fake->result);
}

void
test_backend_release(void)
{
	struct release_fake fake;
	unsigned int before;

	before = failures;
	memset(&fake, 0, sizeof(fake));
	CHECK(vsc_backend_release(1, release_fake_fn, &fake) == 0 &&
	    fake.calls == 1 && fake.seen == &fake,
	    "a held backend is released with the caller's argument");
	fake.calls = 0;
	fake.result = EBUSY;
	CHECK(vsc_backend_release(1, release_fake_fn, &fake) == EBUSY &&
	    fake.calls == 1, "a release that fails refuses the unload (EBUSY)");
	fake.calls = 0;
	CHECK(vsc_backend_release(0, release_fake_fn, &fake) == 0 &&
	    fake.calls == 0, "a backend that is not held is not released");
	CHECK(vsc_backend_release(1, NULL, &fake) == 0, "no release function is a no-op");
	group_ok(before, "unload gives the vt backend back before freeing");
}
