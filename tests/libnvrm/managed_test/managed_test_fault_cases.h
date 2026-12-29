/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_fault_cases.h - the fake device's own refusals (a request out
 * of order is the module's rmStatus) and the allocation failures of the
 * core.  Included by managed_test.c, in order; not a file of its own.
 */

#define FOPS	nvrm_fake_uvm_ops

/* One step of a script run against the fake device: what to call, with which
 * GPU and channel of the script's tables, and the answer wanted. */
enum fstep_op { F_INIT, F_FLAGS, F_BIND, F_GREG, F_VREG, F_CREG, F_CUNREG,
    F_VUN, F_GUN, F_MAP, F_UNMAP };

struct fstep {
	int		op;
	unsigned	gpu, chan;	/* indexes of the two tables below */
	uint64_t	addr, bytes;	/* the ranges */
	int		want;		/* the answer: an enum nvrm_error */
};

/* The GPUs and channels a script names: two GPUs, and channels that are
 * good, empty, without a base and without a length. */
static nvrm_uvm_gpu fgpu[2];
static nvrm_uvm_chan fchan[4];

enum { C_GOOD, C_EMPTY, C_NOBASE, C_NOLEN };
#define M0	0x400000ULL		/* an address the tests map at */
#define PG	4096ULL

static int
fstep_run(nvrm_buvm *s, const struct fstep *st)
{
	nvrm_uvm_gpu *g = &fgpu[st->gpu];
	nvrm_uvm_chan *c = &fchan[st->chan];
	uint64_t got;
	char e[200];

	switch (st->op) {
	case F_INIT:
		return (FOPS.initialize(s, 0, e, sizeof(e)));
	case F_FLAGS:
		return (FOPS.initialize(s, 0x80, e, sizeof(e)));
	case F_BIND:
		return (FOPS.mm_bind(s, e, sizeof(e)));
	case F_GREG:
		return (FOPS.gpu_register(s, g, e, sizeof(e)));
	case F_VREG:
		return (FOPS.vaspace_register(s, g, e, sizeof(e)));
	case F_CREG:
		return (FOPS.chan_register(s, g, c, e, sizeof(e)));
	case F_CUNREG:
		return (FOPS.chan_unregister(s, g, c, e, sizeof(e)));
	case F_VUN:
		return (FOPS.vaspace_unregister(s, g, e, sizeof(e)));
	case F_GUN:
		return (FOPS.gpu_unregister(s, g, e, sizeof(e)));
	case F_MAP:
		return (FOPS.range_map(s, st->addr, st->bytes, &got, e,
		    sizeof(e)));
	default:
		return (FOPS.range_unmap(s, st->addr, st->bytes, e,
		    sizeof(e)));
	}
}

static void
fstep_all(nvrm_buvm *s, const struct fstep *st, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++)
		if (fstep_run(s, &st[i]) != st[i].want) {
			t_checks++;
			t_fails++;
			printf("FAIL %s:%d: step %u (op %d) did not answer %d\n",
			    __FILE__, __LINE__, i, st[i].op, st[i].want);
		} else
			t_checks++;
}

static void
fgpus_init(void)
{
	char e[200];

	memset(fgpu, 0, sizeof(fgpu));
	fgpu[0].bc = fgpu[1].bc = clients[0]->bc;
	CHECK_EQ(FOPS.gpu_uuid(fgpu[0].bc, fgpu[0].uuid, e, sizeof(e)),
	    NVRM_OK);
	fgpu[1] = fgpu[0];
	fgpu[1].uuid[15] ^= 0xff;
	fchan[C_GOOD] = (nvrm_uvm_chan){ .b = (struct nvrm_bchan *)&fgpu[0],
	    .base = 0x1000, .length = 0x1000 };
	fchan[C_EMPTY] = (nvrm_uvm_chan){ 0 };
	fchan[C_NOBASE] = fchan[C_GOOD];
	fchan[C_NOBASE].base = 0;
	fchan[C_NOLEN] = fchan[C_GOOD];
	fchan[C_NOLEN].length = 0;
}

/* The fake device refuses what the module refuses: a step out of order. */
static void
test_fake_order(void)
{
	static const struct fstep script[] = {
		/* nothing works before the initialisation */
		{ F_BIND, 0, 0, 0, 0, NVRM_E_RM },
		{ F_GREG, 0, 0, 0, 0, NVRM_E_RM },
		{ F_FLAGS, 0, 0, 0, 0, NVRM_E_RM },
		{ F_INIT, 0, 0, 0, 0, NVRM_OK },
		{ F_INIT, 0, 0, 0, 0, NVRM_E_RM },
		{ F_GREG, 0, 0, 0, 0, NVRM_E_RM },
		{ F_BIND, 0, 0, 0, 0, NVRM_OK },
		{ F_BIND, 0, 0, 0, 0, NVRM_E_RM },
		/* nothing of the GPU before the GPU */
		{ F_VREG, 0, 0, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_GOOD, 0, 0, NVRM_E_RM },
		{ F_CUNREG, 0, C_GOOD, 0, 0, NVRM_E_RM },
		{ F_VUN, 0, 0, 0, 0, NVRM_E_RM },
		{ F_GUN, 0, 0, 0, 0, NVRM_E_RM },
		{ F_MAP, 0, 0, M0, PG, NVRM_E_RM },
		/* two GPUs; the older one leaves first; no VA space to leave */
		{ F_GREG, 0, 0, 0, 0, NVRM_OK },
		{ F_GREG, 1, 0, 0, 0, NVRM_OK },
		{ F_GREG, 0, 0, 0, 0, NVRM_E_RM },
		{ F_VUN, 1, 0, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_GOOD, 0, 0, NVRM_E_RM },
		{ F_GUN, 0, 0, 0, 0, NVRM_OK },
		{ F_GUN, 1, 0, 0, 0, NVRM_OK },
		/* the VA space, and the channels it takes */
		{ F_GREG, 0, 0, 0, 0, NVRM_OK },
		{ F_VREG, 0, 0, 0, 0, NVRM_OK },
		{ F_VREG, 0, 0, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_EMPTY, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_NOBASE, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_NOLEN, 0, 0, NVRM_E_RM },
		{ F_CUNREG, 0, C_GOOD, 0, 0, NVRM_E_RM },
		{ F_CREG, 0, C_GOOD, 0, 0, NVRM_OK },
		/* neither the VA space nor the GPU goes while it is in use */
		{ F_VUN, 0, 0, 0, 0, NVRM_E_RM },
		{ F_GUN, 0, 0, 0, 0, NVRM_E_RM },
	};
	nvrm_buvm *s = NULL;
	char e[200];

	setup(1);
	fgpus_init();
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	fstep_all(s, script, sizeof(script) / sizeof(script[0]));
	/* an allocation that fails is NVRM_E_NOMEM, and nothing is left */
	fail_calloc_at(1);
	CHECK_EQ(FOPS.gpu_register(s, &fgpu[1], e, sizeof(e)), NVRM_E_NOMEM);
	fail_calloc_at(0);
	(void)FOPS.mm_unbind(s, 1, NULL, 0);
	(void)FOPS.node_close(s, 1, NULL, 0);
	teardown();
}

/* The ranges of the fake device: the CPU refuses a taken or bad address, an
 * unmap names the address and the length, a close counts what is left. */
static void
test_fake_ranges(void)
{
	static const struct fstep script[] = {
		{ F_INIT, 0, 0, 0, 0, NVRM_OK },
		{ F_BIND, 0, 0, 0, 0, NVRM_OK },
		{ F_GREG, 0, 0, 0, 0, NVRM_OK },
		{ F_MAP, 0, 0, M0 + 1, PG, NVRM_E_IO },
		{ F_UNMAP, 0, 0, M0, PG, NVRM_E_IO },
		{ F_MAP, 0, 0, M0, PG, NVRM_OK },
		{ F_UNMAP, 0, 0, M0 + PG, PG, NVRM_E_IO },
		{ F_UNMAP, 0, 0, M0, 2 * PG, NVRM_E_IO },
		{ F_UNMAP, 0, 0, M0, PG, NVRM_OK },
		{ F_MAP, 0, 0, M0, PG, NVRM_OK },
	};
	nvrm_buvm *s = NULL;
	char e[200];
	uint64_t got;
	void *mine;

	setup(1);
	fgpus_init();
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	/* the CPU refuses a taken address */
	mine = occupy(0x600000);
	if (mine != NULL) {
		fstep_all(s, script, 3);
		CHECK_EQ(FOPS.range_map(s, 0x600000, 4096, &got, e,
		    sizeof(e)), NVRM_E_BUSY);
		(void)munmap(mine, (size_t)getpagesize());
		fstep_all(s, script + 3, 7);
	} else
		fstep_all(s, script, 10);
	fail_calloc_at(1);
	CHECK_EQ(FOPS.range_map(s, 0x800000, 4096, &got, e, sizeof(e)),
	    NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* a close counts what the session still holds as left over, and
	 * frees it (the owner unmaps its own ranges) */
	(void)FOPS.mm_unbind(s, 1, NULL, 0);
	(void)FOPS.node_close(s, 1, NULL, 0);
	CHECK(ustats().leaked >= 2);
	CHECK(!is_mapped(M0));
	teardown();
}

/* The node: closed before it was bound, a child's close that does not
 * unmap, the log's limit, and an injection that names the second call. */
static void
test_fake_node(void)
{
	nvrm_buvm *s = NULL;
	char e[200];
	uint64_t got;
	int ops[4];

	setup(1);
	fgpus_init();
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	(void)FOPS.mm_unbind(s, 1, NULL, 0);
	(void)FOPS.node_close(s, 1, NULL, 0);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(NODE_OPEN), 2, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	(void)FOPS.node_close(s, 1, NULL, 0);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_E_RM);
	CHECK_EQ(nvrm_fake_uvm_log(ops, 1), 1);
	CHECK_EQ(nvrm_fake_uvm_log(ops, 4), 3);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(FOPS.initialize(s, 0, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(FOPS.mm_bind(s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(FOPS.gpu_register(s, &fgpu[0], e, sizeof(e)), NVRM_OK);
	CHECK_EQ(FOPS.range_map(s, M0, 4096, &got, e, sizeof(e)), NVRM_OK);
	(void)FOPS.node_close(s, 0, NULL, 0);
	CHECK(is_mapped(M0));
	(void)munmap((void *)(uintptr_t)M0, 4096);
	/* an injected system call failure on the node is a system call that
	 * failed; a missing node is the control that says so */
	nvrm_fake_uvm_fail(OP(NODE_OPEN), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_E_IO);
	nvrm_fake_uvm_fail(OP(NODE_OPEN), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_E_RM);
	fail_calloc_at(1);
	CHECK_EQ(FOPS.node_open(&s, e, sizeof(e)), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* the controls reject an operation that does not exist */
	nvrm_fake_uvm_fail(0, 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_fake_uvm_fail(NVRM_FAKE_UVM_OP__COUNT, 1, 0);
	teardown();
}

/* The allocation failures of the core: every allocation fails in its turn,
 * and nothing is left behind or leaks. */
static void
test_core_nomem(void)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m;
	nvrm_chan *ch;
	char err[200];
	int n, rc, rcs[3], fired;

	setup(2);
	ch = make_chan(clients[0]);
	/* the allocation that fails moves up one call at a time, until a run
	 * makes fewer allocations than that: every one of them has failed */
	for (n = 1; n <= 200; n++) {
		m = NULL;
		calloc_calls = 0;
		fail_calloc_at(n);
		calloc_calls = 0;
		rc = nvrm_managed_open(clients[0], &p, &m, err, sizeof(err));
		if (rc == NVRM_OK) {
			rcs[0] = add_gpu(m, clients[0], ch);
			rcs[1] = add_gpu(m, clients[1], NULL);
			alloc_range(m, 4096, 0, &rcs[2]);
			CHECK(rcs[0] == NVRM_OK || rcs[0] == NVRM_E_NOMEM);
			CHECK(rcs[1] == NVRM_OK || rcs[1] == NVRM_E_NOMEM);
			CHECK(rcs[2] == NVRM_OK || rcs[2] == NVRM_E_NOMEM ||
			    rcs[2] == NVRM_E_RANGE || rcs[2] == NVRM_E_BUSY ||
			    rcs[2] == NVRM_E_INVAL);
		} else
			CHECK_EQ(rc, NVRM_E_NOMEM);
		fired = calloc_calls >= n;
		fail_calloc_at(0);
		if (m != NULL)
			CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
		CHECK(clients[0]->managed == NULL);
		CHECK(clients[1]->managed == NULL);
		CHECK(ch->managed == NULL);
		expect_clean();
		if (!fired)
			break;
	}
	CHECK(n < 200);
	teardown();
}
