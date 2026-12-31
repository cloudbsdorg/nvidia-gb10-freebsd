/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_gap_cases.h - the refusals of the fake copy engine and of the
 * fake backend that no other case reaches: the launch bits the engine does
 * not model, a remap that names a component it has not got, the memory a
 * copy or a remap or a semaphore touches when it is not mapped, a method
 * on a bound subchannel the engine does not implement, and the values of
 * the environment that the backend refuses at open.  Included by
 * chan_test.c, in order; not a file of its own.
 */

/* the class the fake gives the compute subchannel when it is not zero */
extern uint32_t nvrm_fake_chan_compute_cls;

enum {
	GAP_UNMAPPED = 0x1000,		/* an address nothing maps */
	GAP_BAD_SELECTOR = 7,		/* above "not written" */
	GAP_ELEMENTS = 4,
	GAP_TICK_NS = 50000000,
	GAP_STEPS = 8,		/* enough steps for a fetch ahead and a run */
	GAP_UNKNOWN_CLASS = 0x1234,	/* a compute class the engine does not know */
	GAP_SUBCH_COMPUTE = 1		/* the subchannel of the compute class */
};

/* The client and the three buffers of a test that runs frames on a manual
 * channel: the frame, the source and the destination. */
typedef struct {
	nvrm_client *cl;
	test_buf pb, src, dst;
} gap_env;

static void
gap_env_open(gap_env *g)
{
	setup();
	g->cl = open_client();
	nvrm_fake_chan_manual(1);
	CHECK_EQ(buf_init(g->cl, &g->pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(g->cl, &g->src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(g->cl, &g->dst, 4096), NVRM_OK);
}

static void
gap_env_close(gap_env *g)
{
	buf_release(g->cl, &g->dst);
	buf_release(g->cl, &g->src);
	buf_release(g->cl, &g->pb);
	teardown(g->cl);
}

/* Run the words on a fresh copy channel in manual mode and say what it died of. */
static void
gap_copy_dead(nvrm_client *cl, test_buf *pb, unsigned dwords, uint32_t error)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e = { .va = pb->va, .dwords = dwords };
	nvrm_chan *ch = make_chan(cl, NVRM_ENG_COPY, 8);

	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, error);
	nvrm_chan_destroy(ch);
}

/* A launch with a bit the engine does not model faults, whatever else it asks. */
static void
test_copy_unmodelled_launch_bits(void)
{
	static const uint32_t bits[] = { NVRM_FAKE_COPY_LAUNCH_SRC_PHYSICAL,
	    NVRM_FAKE_COPY_LAUNCH_DST_PHYSICAL, NVRM_FAKE_COPY_LAUNCH_SCRUB };
	gap_env g;
	unsigned i, pos;

	gap_env_open(&g);
	for (i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
		/* the launch word goes as data of an incrementing method: an
		 * immediate method holds 13 bits and the bits are above them */
		pos = put_copy_frame(&g.pb, 0, &(copy_frame){ .in = g.src.va,
		    .out = g.dst.va, .pitch_in = 64, .pitch_out = 64,
		    .length = 64, .lines = 1, .launch = 0 });
		put_inc(&g.pb, pos - 1, 4, NVRM_FAKE_COPY_LAUNCH_DMA, 1);
		put_word(&g.pb, pos, LAUNCH_PIPELINED_PITCH | bits[i]);
		gap_copy_dead(g.cl, &g.pb, pos + 1, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	}
	gap_env_close(&g);
}

/* A remap that names a source component the element has not got, or a
 * selector that is none of x y z w, A, B, "not written": the channel dies. */
static void
test_copy_remap_bad_selector(void)
{
	static const uint32_t comps[] = {
		/* one source component, the destination takes the second */
		0x1 | (0U << 16) | (0U << 20) | (0U << 24),
		/* a selector above "not written" */
		GAP_BAD_SELECTOR | (0U << 16) | (0U << 20) | (0U << 24),
	};
	gap_env g;
	unsigned i, pos;

	gap_env_open(&g);
	for (i = 0; i < sizeof(comps) / sizeof(comps[0]); i++) {
		pos = put_remap(&g.pb, 0, 0, 0, comps[i]);
		pos = put_copy_frame(&g.pb, pos, &(copy_frame){ .in = g.src.va,
		    .out = g.dst.va, .pitch_in = GAP_ELEMENTS, .pitch_out = GAP_ELEMENTS,
		    .length = GAP_ELEMENTS, .lines = 1,
		    .launch = NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH |
		    NVRM_FAKE_COPY_LAUNCH_REMAP });
		/* a component that is not there is refused like any other
		 * launch the engine cannot take: the channel dies */
		gap_copy_dead(g.cl, &g.pb, pos, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	}
	gap_env_close(&g);
}

/* A remap reads its source and, for a component it keeps, its destination:
 * an address nothing maps kills the channel with a page fault. */
static void
test_copy_remap_unmapped(void)
{
	test_buf pb, src, dst;
	nvrm_client *cl;
	unsigned pos;
	const uint32_t from_source = remap_words(0, 0, 0, 0, 1, 1, 1);
	const uint32_t kept = remap_words(6, 0, 0, 0, 1, 1, 1);

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	/* the source is not mapped */
	pos = put_remap(&pb, 0, 0, 0, from_source);
	pos = put_copy_frame(&pb, pos, &(copy_frame){ .in = GAP_UNMAPPED,
	    .out = dst.va, .pitch_in = GAP_ELEMENTS, .pitch_out = GAP_ELEMENTS,
	    .length = GAP_ELEMENTS, .lines = 1, .launch =
	    NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH |
	    NVRM_FAKE_COPY_LAUNCH_REMAP });
	gap_copy_dead(cl, &pb, pos, NVRM_FAKE_CHAN_ERR_MMU);
	/* the destination of a kept component is not mapped */
	pos = put_remap(&pb, 0, 0, 0, kept);
	pos = put_copy_frame(&pb, pos, &(copy_frame){ .in = src.va,
	    .out = GAP_UNMAPPED, .pitch_in = GAP_ELEMENTS,
	    .pitch_out = GAP_ELEMENTS, .length = GAP_ELEMENTS, .lines = 1,
	    .launch = NVRM_FAKE_COPY_TYPE_PIPELINED | LAUNCH_PITCH |
	    NVRM_FAKE_COPY_LAUNCH_REMAP });
	gap_copy_dead(cl, &pb, pos, NVRM_FAKE_CHAN_ERR_MMU);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The word a launch releases goes to an address nothing maps: page fault. */
static void
test_copy_semaphore_unmapped(void)
{
	test_buf pb;
	nvrm_client *cl;
	unsigned pos;

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	put_inc(&pb, 0, 4, NVRM_FAKE_COPY_SET_SEMAPHORE_A, 3);
	put_word(&pb, 1, 0);
	put_word(&pb, 2, GAP_UNMAPPED);
	put_word(&pb, 3, 0xfeedf00d);
	pos = put_copy_frame(&pb, 4, &(copy_frame){ .launch =
	    NVRM_FAKE_COPY_TYPE_NONE | LAUNCH_PITCH |
	    (NVRM_FAKE_COPY_SEM_ONE_WORD << NVRM_FAKE_COPY_SEM_SHIFT) });
	gap_copy_dead(cl, &pb, pos, NVRM_FAKE_CHAN_ERR_MMU);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A method of a bound subchannel whose engine the fake does not implement
 * (the 2D class) is counted as ignored and not refused. */
static void
test_bound_2d_method_ignored(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_2D, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	put_inc(&pb, 0, NVRM_FAKE_SUBCH_2D, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, NVRM_FAKE_CLASS_2D);
	put_word(&pb, 2, nvrm_method_immd(NVRM_FAKE_SUBCH_2D, 0x400, 0));
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 3 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.ignored, 1);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A value of the environment that the backend cannot take refuses the open
 * and says which variable and what it takes. */
static void
gap_env_refused(const char *name, const char *value, const char *words)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *c = NULL;
	char err[240] = "";
	int rc;

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	setenv(name, value, 1);
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	unsetenv(name);
	CHECK(rc != NVRM_OK);
	CHECK(strstr(err, name) != NULL);
	CHECK(strstr(err, words) != NULL);
	if (c != NULL)
		nvrm_close(c);
}

static void
test_fake_env_refused(void)
{
	static const char *const channels[] = { "0", "abc", "65537", "3x" };
	static const struct { const char *value, *words; } progress[] = {
		{ "tick", "thread or thread:MICROSECONDS" },
		{ "threadx", "thread or thread:MICROSECONDS" },
		{ "thread:0", "microseconds" },
		{ "thread:x", "microseconds" },
		{ "thread:12x", "microseconds" },
		{ "thread:10000001", "microseconds" },
	};
	unsigned i;

	for (i = 0; i < sizeof(channels) / sizeof(channels[0]); i++)
		gap_env_refused("NVRM_FAKE_MAX_CHANNELS", channels[i],
		    "1 to 65536");
	for (i = 0; i < sizeof(progress) / sizeof(progress[0]); i++)
		gap_env_refused("NVRM_FAKE_PROGRESS", progress[i].value,
		    progress[i].words);
}

/* A part whose class list has the channel class and no engine class: an engine
 * it is asked for is refused, and the refusal names the engine (the profile
 * "unknown" has no channel class either, so it cannot show this). */
static void
test_engine_class_missing_per_engine(void)
{
	static const struct { uint32_t engine; const char *name; } engines[] = {
		{ NVRM_ENG_3D, "3d" }, { NVRM_ENG_COMPUTE, "compute" },
		{ NVRM_ENG_I2M, "i2m" }, { NVRM_ENG_2D, "2d" },
		{ NVRM_ENG_COPY, "copy" },
	};
	nvrm_client *cl;
	unsigned i;
	char want[64];

	setup_profile("bare");
	cl = open_client();
	for (i = 0; i < sizeof(engines) / sizeof(engines[0]); i++) {
		nvrm_chan_params p = { .engines = engines[i].engine, .entries = 8 };
		nvrm_chan *ch = NULL;

		CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
		CHECK(ch == NULL);
		snprintf(want, sizeof(want), "class for %s not in the class list",
		    engines[i].name);
		CHECK(strstr(nvrm_client_errmsg(cl), want) != NULL);
	}
	teardown(cl);
}

/* A profile that has no class list (its query failed) grants the generic
 * classes of the fake. */
static void
test_profile_without_class_list(void)
{
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_client *cl;
	nvrm_chan *ch;

	unsigned i;
	/* no list at all, and a list that is there and empty */
	static const char *const profile[] = { "sparse", "emptylist" };

	for (i = 0; i < sizeof(profile) / sizeof(profile[0]); i++) {
		setup_profile(profile[i]);
		cl = open_client();
		ch = make_chan(cl, NVRM_ENG_COMPUTE | NVRM_ENG_COPY, 8);
		CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
		CHECK_EQ(info.subch_class[GAP_SUBCH_COMPUTE],
		    NVRM_FAKE_CLASS_COMPUTE);
		CHECK_EQ(info.subch_class[NVRM_FAKE_SUBCH_COPY],
		    NVRM_FAKE_CLASS_COPY);
		nvrm_chan_destroy(ch);
		teardown(cl);
	}
}

/* The values of the environment the backend takes: empty is unset, a tick, a
 * second open while the engine thread runs. */
static void
gap_env_taken(const char *name, const char *value)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *c = NULL, *again = NULL, *third = NULL;
	char err[240] = "";

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	setenv(name, value, 1);
	CHECK_EQ(nvrm_enumerate(&c, &o, err, sizeof(err)), NVRM_OK);
	/* a second open while the first is alive: the thread is there already */
	CHECK_EQ(nvrm_enumerate(&again, &o, err, sizeof(err)), NVRM_OK);
	/* a third with the variable gone: the thread of the first has nothing
	 * to do */
	unsetenv(name);
	CHECK_EQ(nvrm_enumerate(&third, &o, err, sizeof(err)), NVRM_OK);
	nanosleep(&(struct timespec){ 0, GAP_TICK_NS }, NULL);
	if (third != NULL)
		nvrm_close(third);
	if (again != NULL)
		nvrm_close(again);
	if (c != NULL)
		nvrm_close(c);
}

static void
test_fake_env_taken(void)
{
	gap_env_taken("NVRM_FAKE_MAX_CHANNELS", "");
	gap_env_taken("NVRM_FAKE_MAX_CHANNELS", "7");
	gap_env_taken("NVRM_FAKE_PROGRESS", "");
	gap_env_taken("NVRM_FAKE_PROGRESS", "thread");
	gap_env_taken("NVRM_FAKE_PROGRESS", "thread:100");
}

/* The engine thread does nothing while the fake is in manual mode: a step by
 * hand is the only progress, and the thread takes over when the mode ends. */
static void
test_progress_thread_manual(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	struct timespec nap = { 0, 20000000 };
	unsigned i;

	setenv("NVRM_FAKE_PROGRESS", "thread:200", 1);
	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	put_inc(&pb, 0, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, NVRM_FAKE_CLASS_COMPUTE);
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 2 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	for (i = 0; i < 5; i++)
		nanosleep(&nap, NULL);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 1), NVRM_E_TIMEOUT);
	nvrm_fake_chan_manual(0);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	unsetenv("NVRM_FAKE_PROGRESS");
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* An empty limit of channels is no limit. */
static void
test_max_channels_empty(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;

	setenv("NVRM_FAKE_MAX_CHANNELS", "", 1);
	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK(ch != NULL);
	unsetenv("NVRM_FAKE_MAX_CHANNELS");
	nvrm_chan_destroy(ch);
	teardown(cl);
}

/* The memory of a channel is busy while the engine holds a pushbuffer it has
 * not finished (a wait for a semaphore that is not released), though the ring
 * is empty: the fake refuses the release and counts it. */
static void
gap_busy_waiting(int lag)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	test_buf pb, sem, other;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t before;
	char err[200];
	unsigned pos;

	setenv("NVRM_FAKE_FAIL", "freebusy", 1);
	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	nvrm_fake_chan_lag(lag);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &other, 4096), NVRM_OK);
	memset(sem.cpu, 0, 16);
	pos = put_sem_frame(&pb, 0, sem.va, 1, NVRM_SEM_ACQUIRE);
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = pos };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	/* a batch is two entries; lag mode fetches both before running one */
	CHECK_EQ(nvrm_fake_chan_step(ch, lag ? 2 : 1), NVRM_OK);
	before = nvrm_fake_busy_releases();
	CHECK_EQ(nvrm_fake_mem_ops.mem_free(other.mem->b, 1, err, sizeof(err)),
	    NVRM_E_BUSY);
	CHECK_EQ(nvrm_fake_busy_releases(), before + 1);
	/* release the semaphore: the entry finishes and nothing is busy */
	((uint64_t *)sem.cpu)[0] = 1;
	CHECK_EQ(nvrm_fake_chan_step(ch, GAP_STEPS), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_chan_destroy(ch);
	buf_release(cl, &other);
	buf_release(cl, &sem);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
test_busy_release_waiting_pushbuffer(void)
{
	gap_busy_waiting(0);
	gap_busy_waiting(1);
}

/* The option that counts foreign kernels: any other value is off, and the
 * notice is said once. */
static void
test_foreign_option_values(void)
{
	nvrm_client *cl;

	setenv("NVRM_FAKE_FOREIGN_KERNELS", "other", 1);
	setup();
	CHECK_EQ(nvrm_fake_foreign_kernels(), 0);
	nvrm_close(ctx);
	ctx = NULL;
	setenv("NVRM_FAKE_FOREIGN_KERNELS", "count", 1);
	setup();
	CHECK_EQ(nvrm_fake_foreign_kernels(), 1);
	CHECK_EQ(nvrm_fake_foreign_kernels(), 1);
	unsetenv("NVRM_FAKE_FOREIGN_KERNELS");
	cl = open_client();
	teardown(cl);
}

/* SET_OBJECT with zero unbinds the subchannel, and the next method of it is
 * refused; a compute class the engine does not know is bound and its methods
 * are counted as ignored. */
static void
test_set_object_zero_and_unknown_class(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	/* zero alone unbinds and is no fault */
	put_inc(&pb, 0, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, 0);
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 2 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, GAP_STEPS), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	put_inc(&pb, 0, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, 0);
	put_word(&pb, 2, nvrm_method_immd(1, 0x400, 0));
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 3 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, GAP_STEPS), NVRM_OK);
	check_dead(ch, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	nvrm_chan_destroy(ch);
	nvrm_fake_chan_compute_cls = GAP_UNKNOWN_CLASS;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_fake_chan_compute_cls = 0;
	put_inc(&pb, 0, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, GAP_UNKNOWN_CLASS);
	put_word(&pb, 2, nvrm_method_immd(1, 0x400, 0));
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, GAP_STEPS), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.ignored, 1);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The engine thread cannot start: the open is refused with the reason and
 * nothing is left running.  chan_test is linked with --wrap=pthread_create
 * (libnvrm_test.sh); the wrapper passes every call on unless this says not. */
static int gap_thread_create_fails;

int __real_pthread_create(pthread_t *, const pthread_attr_t *,
    void *(*)(void *), void *);

int
__wrap_pthread_create(pthread_t *t, const pthread_attr_t *attr,
    void *(*start)(void *), void *arg)
{
	if (gap_thread_create_fails)
		return (EAGAIN);
	return (__real_pthread_create(t, attr, start, arg));
}

static void
test_progress_thread_cannot_start(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *c = NULL;
	char err[240] = "";
	int rc;

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	setenv("NVRM_FAKE_PROGRESS", "thread", 1);
	gap_thread_create_fails = 1;
	rc = nvrm_enumerate(&c, &o, err, sizeof(err));
	gap_thread_create_fails = 0;
	unsetenv("NVRM_FAKE_PROGRESS");
	/* the open reports every refusal of its environment as invalid */
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(strstr(err, "engine thread") != NULL);
	CHECK(c == NULL);
	/* and it starts when it can */
	setenv("NVRM_FAKE_PROGRESS", "thread", 1);
	CHECK_EQ(nvrm_enumerate(&c, &o, err, sizeof(err)), NVRM_OK);
	unsetenv("NVRM_FAKE_PROGRESS");
	if (c != NULL)
		nvrm_close(c);
}

/* A fork child is the only thread there is, and a lock another thread of the
 * parent held at the fork is never released there.  The destroy of a channel
 * in the child takes none of the client's locks: here another thread holds
 * the message lock and the channel list while the "child" (the pid hook)
 * destroys a channel.  The time limit turns a hang into a failure. */
enum { GAP_HANG_SECONDS = 10 };

static volatile int gap_lock_held, gap_lock_release;

static void *
gap_lock_holder(void *arg)
{
	nvrm_client *cl = arg;
	struct timespec nap = { 0, GAP_TICK_NS / 10 };

	(void)pthread_mutex_lock(&cl->errlock);
	(void)pthread_rwlock_wrlock(&cl->chanlist);
	__atomic_store_n(&gap_lock_held, 1, __ATOMIC_SEQ_CST);
	while (!__atomic_load_n(&gap_lock_release, __ATOMIC_SEQ_CST))
		nanosleep(&nap, NULL);
	(void)pthread_rwlock_unlock(&cl->chanlist);
	(void)pthread_mutex_unlock(&cl->errlock);
	return (NULL);
}

static void
test_fork_child_destroy_takes_no_lock(void)
{
	struct timespec nap = { 0, GAP_TICK_NS / 10 };
	pthread_t holder;
	nvrm_client *cl;
	nvrm_chan *ch;
	int status = 0;
	pid_t pid;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	gap_lock_held = gap_lock_release = 0;
	CHECK_EQ(pthread_create(&holder, NULL, gap_lock_holder, cl), 0);
	while (!__atomic_load_n(&gap_lock_held, __ATOMIC_SEQ_CST))
		nanosleep(&nap, NULL);
	pid = fork();
	if (pid == 0) {
		/* the child: the holder thread does not exist here */
		(void)alarm(GAP_HANG_SECONDS);
		nvrm_chan_destroy(ch);
		_exit(cl->channels == NULL ? 0 : 1);
	}
	CHECK(pid > 0);
	CHECK_EQ(waitpid(pid, &status, 0), pid);
	CHECK(WIFEXITED(status));
	CHECK_EQ(WEXITSTATUS(status), 0);
	__atomic_store_n(&gap_lock_release, 1, __ATOMIC_SEQ_CST);
	CHECK_EQ(pthread_join(holder, NULL), 0);
	teardown(cl);
}
