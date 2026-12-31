/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_support.h - the helpers of managed_test.  Included by
 * managed_test.c, in order; not a file of its own.
 */

#define OP(x)	NVRM_FAKE_UVM_OP_##x
#define LOG_MAX	64
#define SHORT_WAIT_NS	50000000ULL

static nvrm_ctx *ctx;
static nvrm_client *clients[NVRM_MAX_GPUS];
static unsigned nclients;
static unsigned leak_base;

static void
setup(unsigned gpus)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_open_opts oo = { .flags = NVRM_OPEN_ALLOW_MAP };
	char err[200];
	unsigned i;

	setenv("NVRM_BACKEND", "fake", 1);
	nvrm_fake_inject_va_granule(0);	/* the granule of the profile, unless the test sets one */
	setenv("NVRM_FAKE_PROFILE", gpus > 2 ? "discrete,unified,gb100" :
	    gpus > 1 ? "discrete,unified" : "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_fake_uvm_reset();
	{
		nvrm_fake_uvm_stats s0;

		nvrm_fake_uvm_stats_get(&s0);
		leak_base = s0.leaked;
	}
	nvrm_fake_chan_manual(0);
	nvrm_getpid_hook = NULL;
	nvrm_chan_wait_default_ns = SHORT_WAIT_NS;
	for (i = 0; i < gpus; i++)
		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, i), &oo,
		    &clients[i], err, sizeof(err)), NVRM_OK);
	nclients = gpus;
}

static void
teardown(void)
{
	unsigned i;

	for (i = 0; i < nclients; i++)
		nvrm_client_close(clients[i]);
	nclients = 0;
	if (ctx != NULL)
		nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_uvm_reset();
	nvrm_fake_chan_manual(0);
	nvrm_getpid_hook = NULL;
	nvrm_chan_wait_default_ns = NVRM_CHAN_WAIT_DEFAULT_NS;
}

static nvrm_managed *
session(nvrm_client *cl)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	char err[200];

	CHECK_EQ(nvrm_managed_open(cl, &p, &m, err, sizeof(err)), NVRM_OK);
	CHECK(m != NULL);
	return (m);
}

static int
add_gpu(nvrm_managed *m, nvrm_client *cl, nvrm_chan *ch)
{
	nvrm_managed_gpu_params p = { .chan = ch };

	return (nvrm_managed_gpu_add(m, cl, &p));
}

static nvrm_chan *
make_chan(nvrm_client *cl)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 16 };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	return (ch);
}

static nvrm_managed_range_info
alloc_range(nvrm_managed *m, uint64_t bytes, uint64_t fixed, int *rcp)
{
	nvrm_managed_alloc_params p = { .bytes = bytes, .fixed = fixed };
	nvrm_managed_range_info ri;
	int rc;

	memset(&ri, 0, sizeof(ri));
	rc = nvrm_managed_alloc(m, &p, &ri);
	if (rcp != NULL)
		*rcp = rc;
	else {
		if (rc != NVRM_OK)
			printf("alloc %ju at %#jx: %s\n", (uintmax_t)bytes,
			    (uintmax_t)fixed, nvrm_managed_errmsg(m));
		CHECK_EQ(rc, NVRM_OK);
	}
	return (ri);
}

/* The calls the fake UVM device saw since the log was cleared. */
static unsigned
get_log(int *ops)
{
	return (nvrm_fake_uvm_log(ops, LOG_MAX));
}

#define EXPECT_LOG(...) do {						\
	static const int want_[] = { __VA_ARGS__ };			\
	int got_[LOG_MAX];						\
	unsigned n_ = get_log(got_);					\
	t_checks++;							\
	if (n_ != sizeof(want_) / sizeof(want_[0]) ||			\
	    memcmp(got_, want_, sizeof(want_)) != 0) {			\
		unsigned i_;						\
		t_fails++;						\
		printf("FAIL %s:%d: call order, got:", __FILE__, __LINE__); \
		for (i_ = 0; i_ < n_; i_++)				\
			printf(" %d", got_[i_]);			\
		printf("\n");						\
	}								\
} while (0)

static nvrm_fake_uvm_stats
ustats(void)
{
	nvrm_fake_uvm_stats st;

	nvrm_fake_uvm_stats_get(&st);
	st.leaked -= leak_base;
	return (st);
}

/* Every call since the log was cleared is op (a placement may try more
 * than one address), and there was at least one. */
static void
expect_only(int op)
{
	int got[LOG_MAX];
	unsigned n = get_log(got), i, bad = 0;

	for (i = 0; i < n; i++)
		bad += got[i] != op;
	CHECK(n > 0);
	CHECK_EQ(bad, 0);
}

/* Nothing of the session is left in the fake device. */
static void
expect_clean(void)
{
	nvrm_fake_uvm_stats st = ustats();

	CHECK_EQ(st.nodes, 0);
	CHECK_EQ(st.bound, 0);
	CHECK_EQ(st.gpus, 0);
	CHECK_EQ(st.vaspaces, 0);
	CHECK_EQ(st.chans, 0);
	CHECK_EQ(st.maps, 0);
}

/* A page of the CPU address space is mapped at addr (for a collision). */
static void *
occupy(uint64_t addr)
{
	void *p = mmap((void *)(uintptr_t)addr, (size_t)getpagesize(),
	    PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);

	return (p == MAP_FAILED ? NULL : p);
}

/* Whether addr is mapped: a fixed exclusive mapping there is refused. */
static int
is_mapped(uint64_t addr)
{
	void *p = occupy(addr);

	if (p != NULL)
		(void)munmap(p, (size_t)getpagesize());
	return (p == NULL);
}

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}
