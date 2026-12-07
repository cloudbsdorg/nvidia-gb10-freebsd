/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_harness.c - user-space harness for the seat policy glue of
 * nvidia-modeset.ko (Track #2375).
 *
 * The real glue (driver/core/seat/nv_seat_glue.h, which includes the pure
 * policy driver/core/seat/nv_seat_policy.h) is compiled here against fakes of
 * the kernel (tests/seat_policy/), and driven through the three states of a
 * seat: before a session, during one, and after it.  The fakes record every
 * sysctl leaf the glue registers with the pointer it was given, so the
 * harness reads the value a leaf would report at that moment.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nv_seat_glue.h"

/* The group that owns the RM nodes by default (hw.nvidia.gpu_gid). */
#define NV_SEAT_VIDEO_GID	44u

/* ------------------------------------------------------------------ */
/* the fakes							      */
/* ------------------------------------------------------------------ */

struct sysctl_oid fake_hw = { .name = "hw" };

struct fake_sysctl_leaf fake_sysctl_leaves[FAKE_SYSCTL_MAX_LEAVES];
int fake_sysctl_leaf_count;
int fake_sysctl_ctx_frees;

static struct sysctl_oid fake_node;

struct sysctl_oid *
fake_sysctl_add_node(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, const char *descr)
{
	(void)parent;
	(void)flags;
	(void)descr;
	fake_node.name = name;
	fake_node.ctx = ctx;
	ctx->entries++;
	return &fake_node;
}

struct sysctl_oid *
fake_sysctl_add_string(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, char *arg, size_t len, const char *descr)
{
	(void)parent;
	(void)flags;
	(void)len;
	(void)descr;
	if (fake_sysctl_leaf_count >= FAKE_SYSCTL_MAX_LEAVES)
		return NULL;
	fake_sysctl_leaves[fake_sysctl_leaf_count].name = name;
	fake_sysctl_leaves[fake_sysctl_leaf_count].sarg = arg;
	fake_sysctl_leaves[fake_sysctl_leaf_count].arg = NULL;
	fake_sysctl_leaf_count++;
	ctx->entries++;
	return &fake_node;
}

struct sysctl_oid *
fake_sysctl_add_int(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, int *arg, const char *descr)
{
	(void)parent;
	(void)flags;
	(void)descr;
	if (fake_sysctl_leaf_count >= FAKE_SYSCTL_MAX_LEAVES)
		return NULL;
	fake_sysctl_leaves[fake_sysctl_leaf_count].name = name;
	fake_sysctl_leaves[fake_sysctl_leaf_count].arg = arg;
	fake_sysctl_leaves[fake_sysctl_leaf_count].sarg = NULL;
	fake_sysctl_leaf_count++;
	ctx->entries++;
	return &fake_node;
}

void
fake_sysctl_ctx_free(struct sysctl_ctx_list *ctx)
{
	ctx->freed = 1;
	fake_sysctl_ctx_frees++;
}

void
fake_mtx_init(struct mtx *m, const char *name, int flags)
{
	m->flags = flags;
	m->destroyed = 0;
	m->locked = 0;
	m->depth = 0;
	m->name = name;
}

void
fake_mtx_lock(struct mtx *m)
{
	/* The sleep-mutex API on a spin mutex panics on a debug kernel. */
	if ((m->flags & MTX_SPIN) != 0 || m->destroyed) {
		printf("FAIL mtx_lock on a spin or destroyed mutex\n");
		exit(1);
	}
	m->locked = 1;
	m->depth++;
}

void
fake_mtx_destroy(struct mtx *m)
{
	m->destroyed = 1;
}

void
fake_mtx_unlock(struct mtx *m)
{
	m->depth--;
	if (m->depth <= 0) {
		m->depth = 0;
		m->locked = 0;
	}
}

/* The version sysctl module owns the hw.nvidiamodeset node; the fake hands
 * the seat glue a context and a node of its own.
 */
static struct sysctl_ctx_list fake_version_ctx;
static struct sysctl_oid fake_version_node = { .name = "nvidiamodeset" };

struct sysctl_ctx_list *
nv_version_sysctl_modeset_ctx(void)
{
	return &fake_version_ctx;
}

struct sysctl_oid *
nv_version_sysctl_modeset_node(void)
{
	return &fake_version_node;
}

/* ------------------------------------------------------------------ */
/* the checks							      */
/* ------------------------------------------------------------------ */

static int failures;
static int checks;

#define CHECK(cond, msg) do {						\
	checks++;							\
	if (!(cond)) {							\
		printf("FAIL %s\n", (msg));				\
		failures++;						\
	}								\
} while (0)

/* The value the named leaf would report, or NULL when there is no such leaf. */
static const struct fake_sysctl_leaf *
leaf(const char *name)
{
	int i;

	for (i = 0; i < fake_sysctl_leaf_count; i++) {
		if (strcmp(fake_sysctl_leaves[i].name, name) == 0)
			return &fake_sysctl_leaves[i];
	}
	return NULL;
}

static int
leaf_int(const char *name)
{
	const struct fake_sysctl_leaf *l = leaf(name);

	if (l == NULL || l->arg == NULL)
		return 0x7fffffff;	/* no such leaf: never equal to a value */
	return *l->arg;
}

static const char *
leaf_string(const char *name)
{
	const struct fake_sysctl_leaf *l = leaf(name);

	if (l == NULL)
		return NULL;
	return l->sarg;
}

static int
may_grab(int is_kernel_client, unsigned int uid, unsigned int gid)
{
	return nv_seat_grab_allowed(is_kernel_client, uid, gid);
}

/* A grant with an id outside the range is refused and not recorded. */
static void
check_malformed_grants(struct NvKmsCbsdSeatParams *p)
{
	{
		unsigned int before = nv_seat_epoch_get();

		p->uid = NV_SEAT_ID_MAX + 1;
		CHECK(nv_seat_ioctl(p, 0) == EINVAL,
		    "a user id above the largest id is granted");
		CHECK(nv_seat_epoch_get() == before, "a refused grant leaves the epoch alone");
	}
	p->uid = 1001;
	p->flags = NVKMS_CBSD_SEAT_HAS_GID;
	p->gid = NV_SEAT_UID_NONE;
	CHECK(nv_seat_ioctl(p, 0) == EINVAL,
	    "a group id of nobody is granted");
	p->gid = NV_SEAT_ID_MAX + 1;
	CHECK(nv_seat_ioctl(p, 0) == EINVAL,
	    "a group id above the largest id is granted");
	CHECK(leaf_int("seat_granted") == 0,
	    "a refused grant was recorded");
}

/* A grant may name a group; a revoke ends a grant, with or without one. */
static void
check_group_grant_and_revoke(struct NvKmsCbsdSeatParams *p)
{
	/* A grant may name a group instead of a user. */
	memset(p, 0, sizeof(*p));
	p->op = NVKMS_CBSD_SEAT_GRANT;
	p->uid = 1001;
	p->gid = 2002;
	p->flags = NVKMS_CBSD_SEAT_HAS_GID;
	{
		unsigned int before = nv_seat_epoch_get();

		CHECK(nv_seat_ioctl(p, 0) == 0, "the seat daemon may not grant a group");
		CHECK(nv_seat_epoch_get() == before + 1, "a grant moves the epoch by one");
	}
	CHECK(leaf_int("seat_grant_gid") == 2002,
	    "the granted gid is not reported");
	CHECK(may_grab(0, 1003, 2002) != 0,
	    "a user whose primary group is the granted group may not take the display");
	CHECK(may_grab(0, 1004, 2003) == 0,
	    "a stranger in another group may take the display");
	CHECK(may_grab(0, NV_SEAT_UID_NONE, 2002) == 0,
	    "a jailed caller in the granted group may take the display");

	/* The revoke: the display belongs to the seat daemon again. */
	memset(p, 0, sizeof(*p));
	p->op = NVKMS_CBSD_SEAT_REVOKE;
	{
		unsigned int before = nv_seat_epoch_get();

		CHECK(nv_seat_ioctl(p, 0) == 0, "the seat daemon may not revoke");
		CHECK(nv_seat_epoch_get() == before + 1, "a revoke moves the epoch by one");
	}
	CHECK(leaf_int("seat_granted") == 0, "the revoke is not reported");
	CHECK(leaf_int("seat_grant_uid") == -1,
	    "the revoked uid is still reported");
	CHECK(leaf_int("seat_grant_gid") == -1,
	    "the revoked gid is still reported");
	CHECK(may_grab(0, 1001, 1001) == 0,
	    "the session user may take the display after the session");
	CHECK(may_grab(0, 1003, 2002) == 0,
	    "a user whose primary group is the granted group may take the display after the "
	    "session");
	CHECK(may_grab(0, 1002, NV_SEAT_VIDEO_GID) == 0,
	    "a video-group user may take the display after the session");
	CHECK(may_grab(0, 0, 0) != 0,
	    "the seat daemon may not take the display after the session");
	CHECK(may_grab(1, 1001, 1001) != 0,
	    "a kernel client may not take the display after the session");

	/* A revoke with no grant in force is not an error. */
	CHECK(nv_seat_ioctl(p, 0) == 0, "a second revoke is refused");
}

int
main(void)
{
	struct NvKmsCbsdSeatParams p;

	nv_seat_init();
	nv_seat_sysctl_init();

	/* The policy is reported by the sysctls. */
	CHECK(leaf("seat_policy") != NULL, "the seat policy leaf is missing");
	CHECK(leaf("seat_granted") != NULL, "the seat_granted leaf is missing");
	CHECK(leaf("seat_grant_uid") != NULL,
	    "the seat_grant_uid leaf is missing");
	CHECK(leaf("seat_grant_gid") != NULL,
	    "the seat_grant_gid leaf is missing");
	if (leaf_string("seat_policy") != NULL)
		CHECK(strcmp(leaf_string("seat_policy"), "seat-daemon") == 0,
		    "the seat policy is not named seat-daemon");

	/* Before a session: nobody but the seat daemon and the kernel
	 * clients may take the display.
	 */
	CHECK(leaf_int("seat_granted") == 0, "a grant is reported before any");
	CHECK(leaf_int("seat_grant_uid") == -1,
	    "a uid is reported before any grant");
	CHECK(leaf_int("seat_grant_gid") == -1,
	    "a gid is reported before any grant");
	CHECK(may_grab(0, 1001, 1001) == 0,
	    "an ordinary user may take the display before a session");
	CHECK(may_grab(0, 1002, 1002) == 0,
	    "a stranger may take the display before a session");
	/* The node is 0660 video: a video-group user may open it, and still
	 * may not take the display without the seat daemon's grant. */
	CHECK(may_grab(0, 1002, NV_SEAT_VIDEO_GID) == 0,
	    "a video-group user without a grant may take the display");
	CHECK(may_grab(0, 0, 0) != 0,
	    "the seat daemon may not take the display");
	CHECK(may_grab(1, 1001, 1001) != 0,
	    "a kernel client may not take the display");

	/* The grant: only the seat daemon may make one. */
	memset(&p, 0, sizeof(p));
	p.op = NVKMS_CBSD_SEAT_GRANT;
	p.uid = 1001;
	CHECK(nv_seat_ioctl(&p, 1002) == EPERM,
	    "an ordinary user may grant the display");
	CHECK(leaf_int("seat_granted") == 0,
	    "a refused grant was recorded");
	p.uid = NV_SEAT_UID_NONE;
	CHECK(nv_seat_ioctl(&p, 0) == EINVAL,
	    "the seat daemon may grant the display to nobody");
	check_malformed_grants(&p);
	p.flags = 0;
	p.gid = 0;
	p.op = 0x5a5a;
	CHECK(nv_seat_ioctl(&p, 0) == EINVAL,
	    "an unknown seat operation is accepted");

	/* The seat daemon grants the display to the session user. */
	memset(&p, 0, sizeof(p));
	p.op = NVKMS_CBSD_SEAT_GRANT;
	p.uid = 1001;
	CHECK(nv_seat_ioctl(&p, 0) == 0, "the seat daemon may not grant");
	CHECK(leaf_int("seat_granted") == 1, "the grant is not reported");
	CHECK(leaf_int("seat_grant_uid") == 1001,
	    "the granted uid is not reported");
	CHECK(may_grab(0, 1001, 1001) != 0,
	    "the session user may not take the display during a session");
	CHECK(may_grab(0, 1002, 1002) == 0,
	    "a stranger may take the display during a session");
	CHECK(may_grab(0, 1002, NV_SEAT_VIDEO_GID) == 0,
	    "a video-group user without the grant may take the display during a session");
	CHECK(may_grab(0, 0, 0) != 0,
	    "the seat daemon may not take the display during a session");
	CHECK(may_grab(1, 1001, 1001) != 0,
	    "a kernel client may not take the display during a session");

	check_group_grant_and_revoke(&p);

	/* The lock is not held after the calls. */
	CHECK(nv_seat_lock.locked == 0, "the seat lock is still held");

	nv_seat_exit();
	CHECK(nv_seat_lock.destroyed == 1, "the seat lock is not destroyed");

	if (failures != 0) {
		printf("nvidia_seat_harness: %d of %d checks failed\n",
		    failures, checks);
		return (1);
	}
	printf("nvidia_seat_harness: %d checks passed\n", checks);
	return (0);
}
