/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test_errno_cases.h - the errno of a failed system call is read
 * before the message is made.  Included by managed_rm_test.c, in order, after
 * managed_rm_test_cases.h; not a file of its own.
 */

/* What strerror(3) leaves in errno, 0 to leave it alone: the C library may
 * change errno in any call that does not fail. */
static int strerror_leaves;

/* This program's strerror(3), which the transport's object file calls too. */
char *
strerror(int num)
{
	static char text[NL_TEXTMAX];

	(void)strerror_r(num, text, sizeof(text));
	if (strerror_leaves != 0)
		errno = strerror_leaves;
	return (text);
}

static void
test_errno_read_first(void)
{
	nvrm_buvm *s = NULL;
	char e[200];

	script_reset();
	strerror_leaves = EDOOFUS;
	S.fail_open = ENOENT;
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_E_OPEN);
	CHECK(strstr(e, "load the nvidia-uvm") != NULL);
	S.fail_open = EACCES;
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, "permissions") != NULL);
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	S.fail_ioctl_nth = 1;
	S.fail_ioctl_errno = EAGAIN;
	CHECK_EQ(OPS.initialize(s, 0, e, sizeof(e)), NVRM_E_AGAIN);
	strerror_leaves = 0;
	(void)OPS.node_close(s, 1, e, sizeof(e));
	script_done();
}
