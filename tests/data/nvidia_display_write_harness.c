/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_display_write_harness.c - user-space harness for the display write
 * hook of nvidia-modeset.ko (Track #2375).
 *
 * The real seat glue (driver/core/seat/nv_seat_glue.h) and the real OS layer
 * code that answers nvkms_cbsd_display_write_allowed() (cut out of the
 * patched nvidia-modeset-freebsd.c by tests/seat_display_write_test.sh into
 * modeset_hooks.inc) are compiled here against fakes of the kernel, and
 * the hook is asked for every kind of caller: a user with no grant, the
 * granted uid, the granted gid, root, a kernel client and a jailed root.
 * It must also answer exactly as the grab hook does for the same caller.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "nv_seat_glue.h"

typedef int NvBool;
typedef unsigned int NvU32;
#define NV_TRUE		1
#define NV_FALSE	0

/* ------------------------------------------------------------------ */
/* the fakes of the kernel the hooks read				      */
/* ------------------------------------------------------------------ */

struct ucred {
	unsigned int	cr_uid;
	unsigned int	cr_gid;
	int		cr_jailed;
};

struct thread {
	struct ucred	*td_ucred;
};

static struct thread fake_thread;
#define curthread	(&fake_thread)
#define jailed(cred)	((cred)->cr_jailed)

static int fake_log_lines;

/*
 * The rate limit of the kernel: at most maxpps lines in one second.  The
 * clock is ours, so the harness can let a second pass.
 */
static long fake_now;
static int fake_maxpps;

static int
ppsratecheck(struct timeval *last, int *curpps, int maxpps)
{
	fake_maxpps = maxpps;
	if (last->tv_sec != fake_now) {
		last->tv_sec = fake_now;
		*curpps = 0;
	}
	if (*curpps < maxpps) {
		(*curpps)++;
		return 1;
	}
	return 0;
}

static char fake_log_text[256];

static int
fake_log(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(fake_log_text, sizeof(fake_log_text), fmt, ap);
	va_end(ap);
	fake_log_lines++;
	return 0;
}

#define printf	fake_log

/* the code under test */
#include "seat_ops.inc"
#include "modeset_hooks.inc"

#undef printf

/* ------------------------------------------------------------------ */
/* the fakes the glue links against					      */
/* ------------------------------------------------------------------ */

struct sysctl_oid fake_hw = { .name = "hw" };

void
fake_mtx_init(struct mtx *m, const char *name, int flags)
{
	m->name = name;
	m->flags = flags;
	m->locked = 0;
	m->destroyed = 0;
}

void
fake_mtx_lock(struct mtx *m)
{
	m->locked = 1;
}

void
fake_mtx_unlock(struct mtx *m)
{
	m->locked = 0;
}

void
fake_mtx_destroy(struct mtx *m)
{
	m->destroyed = 1;
}

struct sysctl_ctx_list *
nv_version_sysctl_modeset_ctx(void)
{
	return NULL;
}

struct sysctl_oid *
nv_version_sysctl_modeset_node(void)
{
	return NULL;
}

struct sysctl_oid *
fake_sysctl_add_node(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, const char *descr)
{
	(void)ctx; (void)parent; (void)name; (void)flags; (void)descr;
	return NULL;
}

struct sysctl_oid *
fake_sysctl_add_string(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, char *arg, size_t len, const char *descr)
{
	(void)ctx; (void)parent; (void)name; (void)flags; (void)arg;
	(void)len; (void)descr;
	return NULL;
}

struct sysctl_oid *
fake_sysctl_add_int(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent,
    const char *name, int flags, int *arg, const char *descr)
{
	(void)ctx; (void)parent; (void)name; (void)flags; (void)arg;
	(void)descr;
	return NULL;
}

void
fake_sysctl_ctx_free(struct sysctl_ctx_list *ctx)
{
	(void)ctx;
}

/* ------------------------------------------------------------------ */
/* the scenarios							      */
/* ------------------------------------------------------------------ */

/* The manual says the refusal is logged at most once a second. */
#define DOCUMENTED_LOGS_PER_SECOND	1

#define VIDEO_GID	44u	/* the group that owns the RM nodes by default */
#define OTHER_GID	45u
#define SESSION_UID	1001u
#define STRANGER_UID	1002u

static int failures;
static int checks;

static void
report_failure(const char *msg, int line)
{
	fprintf(stderr, "FAIL line %d: %s\n", line, msg);
}

#define CHECK(cond, msg) do {						\
	checks++;							\
	if (!(cond)) {							\
		report_failure(msg, __LINE__);				\
		failures++;						\
	}								\
} while (0)

static struct ucred cred;

static void
as(unsigned int uid, unsigned int gid, int in_jail)
{
	cred.cr_uid = uid;
	cred.cr_gid = gid;
	cred.cr_jailed = in_jail;
	fake_thread.td_ucred = &cred;
}

static int
seat_op(unsigned int op, unsigned int uid, unsigned int gid, unsigned int flags)
{
	struct NvKmsCbsdSeatParams p = { .op = op, .uid = uid, .gid = gid,
	    .flags = flags };

	return nv_seat_ioctl(&p, 0);
}

/* The display write hook and the grab hook must say the same. */
static int
agree(NvBool is_kernel)
{
	return nvkms_cbsd_display_write_allowed(is_kernel) ==
	    nvkms_cbsd_modeset_grab_allowed(is_kernel);
}

/*
 * The DRM seat hook, for every operation: no grant refused, the granted
 * uid, the granted gid and root allowed, a jailed root refused, an unknown
 * operation refused for everybody, a word in the log table for each.
 */
/* what each operation logs: its word, and whether it came through DRM */
static const struct {
	const char	*word;
	int		through_drm;
} expected[NV_SEAT_OP_COUNT] = {
	[NV_SEAT_OP_GRAB] = { "grab", 0 },
	[NV_SEAT_OP_DISPLAY_WRITE] = { "write", 0 },
	[NV_SEAT_OP_DRM_MASTER] = { "grab", 1 },
	[NV_SEAT_OP_DRM_DISPLAY_WRITE] = { "write", 1 },
	[NV_SEAT_OP_DRM_DELEGATE] = { "delegation", 1 },
	[NV_SEAT_OP_DRM_SCANOUT_READ] = { "scanout read", 1 },
};

static void
drm_ops(void)
{
	unsigned int op;
	static const unsigned int unknown[] = { NV_SEAT_OP_COUNT,
	    NV_SEAT_OP_COUNT + 1, 0xffffu, 0xffffffffu };
	unsigned int u;

	seat_op(NVKMS_CBSD_SEAT_REVOKE, 0, 0, 0);
	/* the log names each operation by its own word, a DRM one as such */
	for (op = 0; op < NV_SEAT_OP_COUNT; op++) {
		char want[128];

		as(SESSION_UID, VIDEO_GID, 0);
		fake_now++;
		fake_log_text[0] = '\0';
		(void)nvkms_cbsd_seat_allowed(op);
		snprintf(want, sizeof(want), "nvidia-modeset: display %s refused for uid %u%s:",
		    expected[op].word, SESSION_UID,
		    expected[op].through_drm ? " through DRM" : "");
		CHECK(strncmp(fake_log_text, want, strlen(want)) == 0,
		    "the refusal line of an operation names another word or lacks the DRM suffix");
	}
	/* two operations refused in one second each log: one bucket each */
	fake_now++;
	{
		int before = fake_log_lines;

		(void)nvkms_cbsd_seat_allowed(NV_SEAT_OP_GRAB);
		(void)nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_DELEGATE);
		CHECK(fake_log_lines == before + 2,
		    "two operations share one log bucket");
	}
	for (op = 0; op < NV_SEAT_OP_COUNT; op++) {
		CHECK(nv_seat_op_word[op] != NULL, "an operation has no word for the log");
		as(SESSION_UID, VIDEO_GID, 0);
		CHECK(!nvkms_cbsd_seat_allowed(op), "a user with no grant passes the DRM seat check");
		as(0, 0, 0);
		CHECK(nvkms_cbsd_seat_allowed(op), "root fails the DRM seat check");
		as(0, 0, 1);
		CHECK(!nvkms_cbsd_seat_allowed(op), "a root in a jail passes the DRM seat check");
		CHECK(seat_op(NVKMS_CBSD_SEAT_GRANT, SESSION_UID, VIDEO_GID, NVKMS_CBSD_SEAT_HAS_GID) == 0, "the grant fails");
		as(SESSION_UID, OTHER_GID, 0);
		CHECK(nvkms_cbsd_seat_allowed(op), "the granted uid fails the DRM seat check");
		as(STRANGER_UID, VIDEO_GID, 0);
		CHECK(nvkms_cbsd_seat_allowed(op), "the granted gid fails the DRM seat check");
		as(STRANGER_UID, OTHER_GID, 0);
		CHECK(!nvkms_cbsd_seat_allowed(op), "a stranger passes the DRM seat check");
		as(SESSION_UID, VIDEO_GID, 1);
		CHECK(!nvkms_cbsd_seat_allowed(op), "the granted uid in a jail passes the DRM seat check");
		seat_op(NVKMS_CBSD_SEAT_REVOKE, 0, 0, 0);
		as(SESSION_UID, VIDEO_GID, 0);
		CHECK(!nvkms_cbsd_seat_allowed(op), "the old session passes the DRM seat check after the revoke");
	}
	/* the hook judges the thread behind the module, never a kernel client */
	fake_thread.td_ucred = NULL;
	CHECK(!nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_DISPLAY_WRITE), "a caller with no credential passes the DRM seat check");
	for (u = 0; u < sizeof(unknown) / sizeof(unknown[0]); u++) {
		as(0, 0, 0);
		CHECK(!nvkms_cbsd_seat_allowed(unknown[u]), "root passes with an unknown operation");
		as(SESSION_UID, VIDEO_GID, 0);
		CHECK(!nvkms_cbsd_seat_allowed(unknown[u]), "a user passes with an unknown operation");
	}
}

int
main(void)
{
	int i;

	nv_seat_init();

	/* no grant: only root and the kernel clients may write the display */
	as(SESSION_UID, VIDEO_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a video-group user with no grant may change the display");
	CHECK(fake_log_lines == 1, "the first refusal is not logged");
	CHECK(fake_maxpps == DOCUMENTED_LOGS_PER_SECOND,
	    "the log limit is not the one the manual documents");
	for (i = 0; i < fake_maxpps + 2; i++)
		(void)nvkms_cbsd_display_write_allowed(NV_FALSE);
	CHECK(fake_log_lines == fake_maxpps,
	    "the refusals of one second log more lines than the limit");
	fake_now++;
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE) &&
	    fake_log_lines == fake_maxpps + 1,
	    "a refusal in the next second is not logged");
	CHECK(agree(NV_FALSE), "the hooks disagree for a user with no grant");
	as(0, 0, 0);
	CHECK(nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "root (the seat daemon) may not change the display");
	CHECK(agree(NV_FALSE), "the hooks disagree for root");
	as(SESSION_UID, VIDEO_GID, 0);
	CHECK(nvkms_cbsd_display_write_allowed(NV_TRUE),
	    "a kernel client may not change the display");
	fake_thread.td_ucred = NULL;
	CHECK(nvkms_cbsd_display_write_allowed(NV_TRUE),
	    "a kernel client with no credential may not change the display");
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a user client with no credential may change the display");
	CHECK(agree(NV_TRUE) && agree(NV_FALSE),
	    "the hooks disagree for a caller with no credential");

	/* a grant to a uid */
	CHECK(seat_op(NVKMS_CBSD_SEAT_GRANT, SESSION_UID, 0, 0) == 0,
	    "the seat daemon cannot grant the display");
	as(SESSION_UID, VIDEO_GID, 0);
	CHECK(nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "the granted uid may not change the display");
	CHECK(agree(NV_FALSE), "the hooks disagree for the granted uid");
	as(STRANGER_UID, VIDEO_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a user of the same group gets the display with a uid grant");
	as(STRANGER_UID, OTHER_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a stranger may change the display while another uid holds the grant");

	/* a grant does not take root or the kernel away */
	as(0, 0, 0);
	CHECK(nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "root is refused while a uid grant exists");
	CHECK(nvkms_cbsd_display_write_allowed(NV_TRUE),
	    "a kernel client is refused while a uid grant exists");

	/* a grant to a gid */
	CHECK(seat_op(NVKMS_CBSD_SEAT_GRANT, SESSION_UID, VIDEO_GID,
	    NVKMS_CBSD_SEAT_HAS_GID) == 0, "the seat daemon cannot grant a gid");
	as(STRANGER_UID, VIDEO_GID, 0);
	CHECK(nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "the granted gid may not change the display");
	CHECK(agree(NV_FALSE), "the hooks disagree for the granted gid");
	as(STRANGER_UID, OTHER_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a user of another group may change the display");

	/* a jailed caller is a stranger, root and the granted uid included */
	as(0, 0, 1);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "a root in a jail may change the display");
	CHECK(agree(NV_FALSE), "the hooks disagree for a jailed root");
	as(SESSION_UID, VIDEO_GID, 1);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "the granted uid in a jail may change the display");
	CHECK(nvkms_cbsd_display_write_allowed(NV_TRUE),
	    "a kernel client is refused because of a jail");

	/* the grant ends */
	CHECK(seat_op(NVKMS_CBSD_SEAT_REVOKE, 0, 0, 0) == 0,
	    "the seat daemon cannot revoke the display");
	as(SESSION_UID, VIDEO_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "the old session user still changes the display after the revoke");
	as(STRANGER_UID, VIDEO_GID, 0);
	CHECK(!nvkms_cbsd_display_write_allowed(NV_FALSE),
	    "the old group still changes the display after the revoke");
	CHECK(agree(NV_FALSE), "the hooks disagree after the revoke");

	drm_ops();

	if (failures != 0) {
		fprintf(stderr, "%d of %d checks failed\n", failures, checks);
		return 1;
	}
	printf("%d checks passed\n", checks);
	return 0;
}
