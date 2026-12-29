/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_test.c - the tests of managed_probe: every step of it goes
 * red when the thing it checks is broken.  The probe is compiled in with its
 * main renamed; the session steps run on the fake UVM device, the node steps
 * on a scripted node.
 *
 * The answers of the scripted node are HAND-WRITTEN: they are what the probe
 * expects of the module, not a recording of it.  The probe's run on a card is
 * what records the real ones.
 */
#define main	managed_probe_main
#include "managed_probe.c"
#undef main

#include "fault_calloc.h"
#include "nvrm_internal.h"
#include "nvrm_fake.h"

static unsigned checks, failed;

#define CHECK(cond) do {						\
	checks++;							\
	if (!(cond)) {							\
		failed++;						\
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
	}								\
} while (0)

/* What the scripted node does wrong. */
enum node_fault {
	NODE_GOOD, NODE_NO_OPEN, NODE_NO_SECOND_OPEN, NODE_EARLY_OK,
	NODE_BAD_FLAGS_OK, NODE_INIT_REFUSED, NODE_INIT_LOST_POINTER,
	NODE_BAD_BIND_OK, NODE_BIND_REFUSED, NODE_NO_GPU_OK, NODE_UNKNOWN_OK,
	NODE_NO_MMAP, NODE_ANY_OFFSET, NODE_CLOSE_FAILS, NODE_MUNMAP_FAILS
};

/* The scripted node's descriptors, far from the real ones. */
enum { NODE_FD_PRIMARY = 1000, NODE_FD_BOUND = 1001 };

static struct node_script {
	enum node_fault	fault;
	int		opens;		/* descriptors opened */
	int		held;		/* descriptors not closed */
	int		maps;		/* mappings not removed */
	int		initialized;
} script;

static int
script_open(const char *path, int flags)
{
	CHECK(strcmp(path, NVRM_UVM_PATH) == 0);
	CHECK(flags == (O_RDWR | O_CLOEXEC));
	if (script.fault == NODE_NO_OPEN ||
	    (script.fault == NODE_NO_SECOND_OPEN && script.opens == 1)) {
		errno = ENXIO;
		return (-1);
	}
	script.held++;
	return (script.opens++ == 0 ? NODE_FD_PRIMARY : NODE_FD_BOUND);
}

static int
script_close(int fd)
{
	CHECK(fd == NODE_FD_PRIMARY || fd == NODE_FD_BOUND);
	script.held--;
	errno = EIO;
	return (script.fault == NODE_CLOSE_FAILS ? -1 : 0);
}

static uint32_t
script_initialize(uint64_t flags)
{
	if (flags != 0)
		return (script.fault == NODE_BAD_FLAGS_OK ? NVRM_UVM_OK :
		    NVRM_UVM_ERR_INVALID_ARGUMENT);
	if (script.fault == NODE_INIT_REFUSED)
		return (NVRM_UVM_ERR_IN_USE);
	script.initialized = 1;
	return (NVRM_UVM_OK);
}

static uint32_t
script_bind(int primary)
{
	if (primary != NODE_FD_PRIMARY)
		return (script.fault == NODE_BAD_BIND_OK ? NVRM_UVM_OK :
		    NVRM_UVM_ERR_INVALID_ARGUMENT);
	return (script.fault == NODE_BIND_REFUSED ? NVRM_UVM_ERR_IN_USE :
	    NVRM_UVM_OK);
}

static uint32_t
script_unregister(void)
{
	enum node_fault lets = script.initialized ? NODE_NO_GPU_OK :
	    NODE_EARLY_OK;

	return (script.fault == lets ? NVRM_UVM_OK :
	    NVRM_UVM_ERR_INVALID_ARGUMENT);
}

static int
script_ioctl(int fd, unsigned long cmd, void *arg)
{
	nvrm_uvm_init_params *init = arg;
	nvrm_uvm_mm_init_params *mm = arg;
	nvrm_uvm_uuid_params *uuid = arg;

	CHECK(fd == NODE_FD_PRIMARY || fd == NODE_FD_BOUND);
	if (cmd == NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE)) {
		if (script.fault != NODE_INIT_LOST_POINTER || init->flags != 0)
			init->rmStatus = script_initialize(init->flags);
	} else if (cmd == NVRM_UVM_NATIVE(NVRM_UVM_REQ_MM_INITIALIZE)) {
		mm->rmStatus = script_bind(mm->uvmFd);
	} else if (cmd == NVRM_UVM_NATIVE(NVRM_UVM_REQ_UNREGISTER_GPU)) {
		uuid->rmStatus = script_unregister();
	} else {
		CHECK(cmd == NVRM_UVM_NATIVE(REQ_UNKNOWN));
		if (script.fault != NODE_UNKNOWN_OK) {
			errno = EINVAL;
			return (-1);
		}
	}
	return (0);
}

static void *
script_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	CHECK(fd == NODE_FD_PRIMARY);
	CHECK((flags & (MAP_SHARED | MAP_FIXED | MAP_EXCL)) ==
	    (MAP_SHARED | MAP_FIXED | MAP_EXCL));
	if (script.fault == NODE_NO_MMAP || ((uintptr_t)off != (uintptr_t)addr &&
	    script.fault != NODE_ANY_OFFSET)) {
		errno = EINVAL;
		return (MAP_FAILED);
	}
	script.maps++;
	return (mmap(addr, len, prot, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0));
}

static int
script_munmap(void *addr, size_t len)
{
	script.maps--;
	(void)munmap(addr, len);
	errno = EINVAL;
	return (script.fault == NODE_MUNMAP_FAILS ? -1 : 0);
}

static const node_calls scripted_node = {
	.open = script_open, .close = script_close, .ioctl = script_ioctl,
	.mmap = script_mmap, .munmap = script_munmap,
};

/* The record of the run under test. */
static probe_gpu rec;

/* The line of a step, or NULL when there is none. */
static const probe_step *
step_of(const probe_gpu *g, const char *name)
{
	unsigned i;

	for (i = 0; i < g->nsteps; i++)
		if (strcmp(g->steps[i].name, name) == 0)
			return (&g->steps[i]);
	return (NULL);
}

/* The step has this status and this in its detail. */
static int
step_says(const char *name, const char *status, const char *text)
{
	const probe_step *s = step_of(&rec, name);
	int ok = s != NULL && strcmp(s->status, status) == 0 &&
	    strstr(s->detail, text) != NULL;

	if (!ok)
		printf("     %s is %s: %s\n", name, s == NULL ? "missing" :
		    s->status, s == NULL ? "" : s->detail);
	return (ok);
}

static void
start(void)
{
	memset(&rec, 0, sizeof(rec));
	probe_cur = &rec;
	probe_fails = 0;
	probe_json = 1;		/* the lines are not printed */
}

static void
run_node(enum node_fault fault)
{
	start();
	script = (struct node_script){ .fault = fault };
	node_sys = scripted_node;
	node_run();
	CHECK(script.held == 0);
	CHECK(script.maps == 0);
}

static void
test_node_good(void)
{
	run_node(NODE_GOOD);
	CHECK(probe_fails == 0);
	CHECK(step_says("node_open", "pass", NVRM_UVM_PATH));
	CHECK(step_says("node_early", "pass", "ioctl(2) returned 0, "
	    "rmStatus 0x1f"));
	CHECK(step_says("node_initialize", "pass", "rmStatus 0"));
	CHECK(step_says("node_unknown_request", "pass", "errno 22 (Invalid "
	    "argument), rmStatus not written"));
	CHECK(step_says("node_mmap_offset", "info", "errno 22"));
	CHECK(step_says("node_mmap", "info", "mapped at"));
	CHECK(step_says("node_close", "pass", "released"));
}

/* A fault, the step that has to fail on it, and what it says. */
typedef struct fault_row {
	int		fault;
	const char	*step;
	const char	*text;
} fault_row;

static void
test_node_faults(void)
{
	static const fault_row rows[] = {
		{ NODE_NO_OPEN, "node_open", "errno 6" },
		{ NODE_NO_SECOND_OPEN, "node_bind", "errno 6" },
		{ NODE_EARLY_OK, "node_early", "rmStatus 0" },
		{ NODE_BAD_FLAGS_OK, "node_bad_flags", "rmStatus 0" },
		{ NODE_INIT_REFUSED, "node_initialize", "rmStatus 0x17" },
		{ NODE_INIT_LOST_POINTER, "node_initialize", "not written" },
		{ NODE_BAD_BIND_OK, "node_bad_bind", "rmStatus 0" },
		{ NODE_BIND_REFUSED, "node_bind", "rmStatus 0x17" },
		{ NODE_NO_GPU_OK, "node_no_gpu", "rmStatus 0" },
		{ NODE_UNKNOWN_OK, "node_unknown_request", "not written" },
		{ NODE_CLOSE_FAILS, "node_close", "close(2)" },
		{ NODE_MUNMAP_FAILS, "node_close", "munmap(2)" },
	};
	unsigned i;

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		run_node((enum node_fault)rows[i].fault);
		CHECK(probe_fails > 0);
		CHECK(step_says(rows[i].step, "fail", rows[i].text));
	}
	/* what comes after a failed open is a failure too, not a silence */
	run_node(NODE_NO_OPEN);
	CHECK(step_says("node_initialize", "fail", "not reached"));
	/* told, not judged */
	run_node(NODE_NO_MMAP);
	CHECK(probe_fails == 0);
	CHECK(step_says("node_mmap", "info", "errno 22"));
	run_node(NODE_ANY_OFFSET);
	CHECK(probe_fails == 0);
	CHECK(step_says("node_mmap_offset", "info", "mapped at"));
}

#include "managed_probe_test/managed_probe_test_subdev_cases.h"

#include "managed_probe_test/managed_probe_test_modules_cases.h"

/* One GPU of the fake backend through the whole probe. */
static void
run_session(int op, unsigned nth, int how)
{
	nvrm_ctx *ctx = NULL;
	char err[NVRM_MANAGED_ERRLEN];

	start();
	CHECK(nvrm_enumerate(&ctx, NULL, err, sizeof(err)) == NVRM_OK);
	if (ctx == NULL)
		return;
	nvrm_fake_uvm_reset();
	if (op != 0)
		nvrm_fake_uvm_fail(op, nth, how);
	run_gpu(nvrm_device_get(ctx, 0), &rec);
	nvrm_fake_uvm_reset();
	nvrm_close(ctx);
}

static void
test_session_good(void)
{
	(void)snprintf(probe_backend, sizeof(probe_backend), FAKE_BACKEND);
	run_session(0, 0, 0);
	CHECK(probe_fails == 0);
	CHECK(step_says("node", "info", "not run"));
	CHECK(step_says("alloc", "pass", "offset = address"));
	CHECK(step_says("alloc_taken", "pass", "busy"));
	CHECK(step_says("free_again", "pass", "invalid"));
	CHECK(step_says("close_again", "pass", "was closed"));
	/* on a backend with a node, the node steps run before the session */
	(void)snprintf(probe_backend, sizeof(probe_backend), "rm");
	script = (struct node_script){ .fault = NODE_GOOD };
	node_sys = scripted_node;
	rms = (struct rm_script){ .fault = RM_GOOD };
	nvrm_rm_set_sys(&scripted_rm);
	run_session(0, 0, 0);
	nvrm_rm_set_sys(NULL);
	CHECK(probe_fails == 0);
	CHECK(step_says("subdev_second", "pass", "rmStatus 0x1a"));
	CHECK(step_of(&rec, "node") == NULL);
	CHECK(step_says("node_initialize", "pass", "rmStatus 0"));
	CHECK(step_says("cleanup", "pass", "live_channels 0"));
	/* and every line of that longest run is kept for the document */
	CHECK(rec.nsteps < PROBE_MAX_STEPS);
	(void)snprintf(probe_backend, sizeof(probe_backend), FAKE_BACKEND);
}

/* The call of an operation that fails (1 = the first), and the step. */
typedef struct session_row {
	int		op;
	unsigned	nth;
	const char	*step;
} session_row;

enum { FIRST_CALL = 1, SECOND_CALL = 2 };

static void
test_session_faults(void)
{
	static const session_row rows[] = {
		{ NVRM_FAKE_UVM_OP_NODE_OPEN, FIRST_CALL, "open" },
		{ NVRM_FAKE_UVM_OP_INITIALIZE, FIRST_CALL, "open" },
		{ NVRM_FAKE_UVM_OP_MM_BIND, FIRST_CALL, "open" },
		{ NVRM_FAKE_UVM_OP_GPU_UUID, FIRST_CALL, "gpu_add" },
		{ NVRM_FAKE_UVM_OP_GPU_UNREGISTER, FIRST_CALL, "gpu_remove" },
		{ NVRM_FAKE_UVM_OP_GPU_UUID, SECOND_CALL,
		    "gpu_add_with_channel" },
		{ NVRM_FAKE_UVM_OP_CHAN_REGISTER, FIRST_CALL,
		    "gpu_add_with_channel" },
		{ NVRM_FAKE_UVM_OP_CHAN_UNREGISTER, FIRST_CALL,
		    "chan_unregister" },
		{ NVRM_FAKE_UVM_OP_CHAN_REGISTER, SECOND_CALL,
		    "chan_register" },
		{ NVRM_FAKE_UVM_OP_RANGE_MAP, FIRST_CALL, "alloc" },
		{ NVRM_FAKE_UVM_OP_RANGE_UNMAP, FIRST_CALL, "free" },
		{ NVRM_FAKE_UVM_OP_NODE_CLOSE, FIRST_CALL, "close" },
	};
	unsigned i;

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		run_session(rows[i].op, rows[i].nth,
		    NVRM_FAKE_UVM_FAIL_STATUS);
		CHECK(probe_fails > 0);
		CHECK(step_says(rows[i].step, "fail", "rmStatus"));
	}
	/* the reason is the session's, and the steps after it are failures */
	run_session(NVRM_FAKE_UVM_OP_RANGE_MAP, FIRST_CALL,
	    NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK(step_says("alloc", "fail", "rmStatus"));
	CHECK(step_says("free", "fail", "not reached"));
	CHECK(step_says("close", "pass", "closed"));
}

/* A refusal that is not the one a second free has to get: the module's own
 * status, where the session should have known no such range. */
static void
test_session_free_again_reason(void)
{
	nvrm_ctx *ctx = NULL;
	char err[NVRM_MANAGED_ERRLEN];
	session_ctx c = { 0 };

	start();
	CHECK(nvrm_enumerate(&ctx, NULL, err, sizeof(err)) == NVRM_OK);
	if (ctx == NULL)
		return;
	nvrm_fake_uvm_reset();
	c.cl = probe_client(nvrm_device_get(ctx, 0), &rec);
	CHECK(session_step_open(&c, "open"));
	CHECK(session_step_gpu_add(&c, "gpu_add"));
	CHECK(session_step_alloc(&c, "alloc"));
	nvrm_fake_uvm_fail(NVRM_FAKE_UVM_OP_RANGE_UNMAP, FIRST_CALL,
	    NVRM_FAKE_UVM_FAIL_STATUS);
	(void)session_step_free_again(&c, "free_again");
	CHECK(step_says("free_again", "fail", "rmStatus"));
	(void)session_step_close(&c, "close");
	(void)session_step_cleanup(&c, "cleanup");
	nvrm_client_close(c.cl);
	nvrm_fake_uvm_reset();
	nvrm_close(ctx);
}

/* A channel whose work does not drain keeps the session open: the close is a
 * failure, and cleanup must wait for completion before releasing the channel.
 * Nothing stays registered with the module. */
static void
test_session_close_busy(void)
{
	nvrm_ctx *ctx = NULL;
	char err[NVRM_MANAGED_ERRLEN];
	nvrm_fake_uvm_stats st = { 0 };
	session_ctx c = { 0 };

	start();
	CHECK(nvrm_enumerate(&ctx, NULL, err, sizeof(err)) == NVRM_OK);
	if (ctx == NULL)
		return;
	nvrm_fake_uvm_reset();
	c.cl = probe_client(nvrm_device_get(ctx, 0), &rec);
	CHECK(c.cl != NULL);
	CHECK(session_step_open(&c, "open"));
	CHECK(session_step_chan_create(&c, "chan_create"));
	CHECK(session_step_gpu_add_with_channel(&c, "gpu_add_with_channel"));
	c.ch->submitted++;		/* a launch still pending */
	CHECK(!session_step_close(&c, "close"));
	CHECK(step_says("close", "fail", "did not drain"));
	CHECK(c.m != NULL);
	CHECK(!session_step_cleanup(&c, "cleanup"));
	CHECK(c.m != NULL && c.ch != NULL);
	if (c.m != NULL && c.ch != NULL) {
		c.ch->submitted--;
		CHECK(session_step_cleanup(&c, "cleanup"));
	}
	CHECK(c.m == NULL && c.ch == NULL);
	nvrm_fake_uvm_stats_get(&st);
	CHECK(st.nodes == 0);
	CHECK(st.leaked == 0);
	nvrm_client_close(c.cl);
	nvrm_fake_uvm_reset();
	nvrm_close(ctx);
}

/* A bad command line has a status of its own, which no count of failed steps
 * can be. */
static void
test_usage_status(void)
{
	char name[] = "managed_probe", option[] = "--no-such-option";
	char *argv[] = { name, option, NULL };

	CHECK(managed_probe_main(2, argv) == PROBE_EXIT_USAGE);
	CHECK(PROBE_EXIT_USAGE > PROBE_FAILS_MAX);
	CHECK(PROBE_EXIT_USAGE != PROBE_EXIT_NO_GPU);
}

int
main(void)
{
	(void)setenv("NVRM_BACKEND", FAKE_BACKEND, 1);
	(void)setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	test_node_good();
	test_node_faults();
	test_subdev_good();
	test_subdev_faults();
	test_subdev_as_library();
	test_subdev_no_id();
	test_modules();
	test_session_good();
	test_session_faults();
	test_session_free_again_reason();
	test_session_close_busy();
	test_usage_status();
	printf("managed_probe_test: %u checks, %u failed\n", checks, failed);
	return (failed == 0 ? 0 : 1);
}
