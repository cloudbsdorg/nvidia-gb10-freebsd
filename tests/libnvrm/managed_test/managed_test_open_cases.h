/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_open_cases.h - the open of a session.  Included by
 * managed_test.c, in order; not a file of its own.
 */

/* A backend with no UVM transport cannot make a session. */
static void
test_no_transport(void)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	nvrm_mem_ops none;
	const nvrm_mem_ops *saved;
	char err[200];

	setup(1);
	none = *clients[0]->mops;
	none.uvm = NULL;
	saved = clients[0]->mops;
	clients[0]->mops = &none;
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_NOTSUP);
	CHECK(m == NULL);
	CHECK(strstr(err, "no UVM transport") != NULL);
	clients[0]->mops = saved;
	EXPECT_LOG();
	teardown();
}

static void
test_open_order(void)
{
	nvrm_managed_params p = { 0, NVRM_MANAGED_DISABLE_HMM |
	    NVRM_MANAGED_MULTI_PROCESS };
	nvrm_managed *m = NULL;
	nvrm_managed_info info = { 0 };
	char err[200];

	setup(1);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_OK);
	/* the node, UVM_INITIALIZE on it, then the second descriptor bound */
	EXPECT_LOG(OP(NODE_OPEN), OP(INITIALIZE), OP(MM_BIND));
	CHECK_EQ(ustats().nodes, 1);
	CHECK_EQ(ustats().bound, 1);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 0);
	CHECK_EQ(info.ranges, 0);
	CHECK_STR(nvrm_managed_errmsg(m), "");
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

static void
test_open_arguments(void)
{
	nvrm_managed_params ok = { 0, 0 }, badsize = { 7, 0 },
	    badflag = { 0, 0x80 };
	nvrm_managed *m = NULL;
	char err[200];

	setup(1);
	CHECK_EQ(nvrm_managed_open(clients[0], &ok, NULL, err, sizeof(err)),
	    NVRM_E_INVAL);
	/* a refusal leaves no stale handle behind, whatever the argument */
	m = (nvrm_managed *)&ok;
	CHECK_EQ(nvrm_managed_open(clients[0], &ok, &m, NULL, 0),
	    NVRM_E_INVAL);
	CHECK(m == NULL);
	m = (nvrm_managed *)&ok;
	CHECK_EQ(nvrm_managed_open(clients[0], &ok, &m, err, 0),
	    NVRM_E_INVAL);
	CHECK(m == NULL);
	{
		char one[1] = { 'x' };

		CHECK_EQ(nvrm_managed_open(clients[0], &ok, &m, one, 0),
		    NVRM_E_INVAL);
		CHECK_EQ(one[0], 'x');
	}
	CHECK_EQ(nvrm_managed_open(clients[0], NULL, &m, err, sizeof(err)),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_open(clients[0], &badsize, &m, err,
	    sizeof(err)), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_open(clients[0], &badflag, &m, err,
	    sizeof(err)), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_open((nvrm_client *)&ok, &ok, &m, err,
	    sizeof(err)), NVRM_E_INVAL);
	CHECK(m == NULL);
	/* a process that did not open the client may not make a session */
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_managed_open(clients[0], &ok, &m, err, sizeof(err)),
	    NVRM_E_DENIED);
	nvrm_getpid_hook = NULL;
	EXPECT_LOG();
	expect_clean();
	teardown();
}

static void
test_open_node_missing(void)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	char err[200];

	setup(1);
	nvrm_fake_uvm_node_missing(1);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_OPEN);
	CHECK(m == NULL);
	CHECK(strstr(err, "/dev/nvidia-uvm") != NULL);
	EXPECT_LOG(OP(NODE_OPEN));
	expect_clean();
	nvrm_fake_uvm_node_missing(0);
	teardown();
}

/* A failure after each acquired resource gives the resources back. */
static void
test_open_step_failures(void)
{
	static const int steps[] = { OP(INITIALIZE), OP(MM_BIND) };
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	char err[200];
	unsigned i;

	setup(1);
	for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
		nvrm_fake_uvm_log_clear();
		nvrm_fake_uvm_fail(steps[i], 1, NVRM_FAKE_UVM_FAIL_STATUS);
		CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err,
		    sizeof(err)), NVRM_E_RM);
		CHECK(m == NULL);
		expect_clean();
	}
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(MM_BIND), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_RM);
	EXPECT_LOG(OP(NODE_OPEN), OP(INITIALIZE), -OP(MM_BIND),
	    OP(NODE_CLOSE));
	/* an allocation failure of the session itself */
	nvrm_fake_uvm_reset();
	nvrm_fake_uvm_fail(OP(NODE_OPEN), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_IO);
	expect_clean();
	teardown();
}

/* The system call and the module's answer are two different errors. */
static void
test_status_translation(void)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	char err[200];

	setup(1);
	nvrm_fake_uvm_fail(OP(INITIALIZE), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_IO);
	CHECK(strstr(err, "system call") != NULL);
	CHECK(strstr(err, "rmStatus") == NULL);
	CHECK(strstr(err, "UVM_INITIALIZE") != NULL);
	nvrm_fake_uvm_fail(OP(INITIALIZE), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_RM);
	CHECK(strstr(err, "rmStatus 0x1f") != NULL);
	CHECK(strstr(err, "system call") == NULL);
	expect_clean();
	teardown();
}
