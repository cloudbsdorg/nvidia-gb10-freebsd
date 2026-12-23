/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test_close_cases.h - the descriptors' close and the real system
 * calls.  Included by managed_rm_test.c, in order, after
 * managed_rm_test_cases.h; not a file of its own.
 */

static void
test_close_descriptors(void)
{
	nvrm_buvm *s;
	char e[200];

	script_reset();
	s = ready_session();
	CHECK_EQ(open_count(), 2);
	/* a fork child closes its own copies, nothing else */
	CHECK_EQ(OPS.mm_unbind(s, 0, NULL, 0), NVRM_OK);
	CHECK_EQ(OPS.node_close(s, 0, NULL, 0), NVRM_OK);
	CHECK_EQ(open_count(), 0);
	CHECK_EQ(S.closes, 2);
	CHECK_EQ(S.nioctl, 1 + 1);	/* the initialisation and the binding */
	/* a close(2) that fails is told with its errno, and the descriptor is
	 * released all the same: it is not closed twice */
	s = ready_session();
	S.fail_close_errno = EIO;
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, strerror(EIO)) != NULL);
	CHECK(strstr(e, "close(2)") != NULL);
	CHECK_EQ(open_count(), 1);
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_OK);
	S.fail_close_errno = EBADF;
	CHECK_EQ(OPS.node_close(s, 1, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, strerror(EBADF)) != NULL);
	CHECK_EQ(open_count(), 0);
	script_done();
}

/* The real system calls: the node of a host without the module is missing;
 * a host with it opens and closes it.  Either way the table is the real one. */
static void
test_real_sys(void)
{
	nvrm_buvm *s = NULL;
	char e[200];
	int rc;

	nvrm_uvm_set_sys(NULL);
	rc = OPS.node_open(&s, e, sizeof(e));
	CHECK(rc == NVRM_OK || rc == NVRM_E_OPEN);
	if (rc == NVRM_OK)
		(void)OPS.node_close(s, 1, e, sizeof(e));
	else
		CHECK(strstr(e, NVRM_UVM_PATH) != NULL);
	/* the other entries on a descriptor that is not one */
	CHECK(nvrm_uvm_real_sys.ioctl(-1, NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE),
	    NULL) != 0);
	CHECK(nvrm_uvm_real_sys.close(-1) != 0);
	script_done();
}
