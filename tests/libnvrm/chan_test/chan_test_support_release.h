/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support_release.h - teardown and buffer release
 */

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

static void
teardown(nvrm_client *cl)
{
	if (cl != NULL)
		nvrm_client_close(cl);
	if (ctx != NULL)
		nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_mem_fail_clear();
	nvrm_fake_chan_manual(0);
	nvrm_fake_chan_lag(0);
	nvrm_fake_chan_read_fail(0);
	nvrm_fake_chan_quiesce_fail(0);
	nvrm_fake_chan_event_hook = NULL;
	nvrm_barrier_hook = NULL;
	nvrm_chan_slice_ns = NVRM_CHAN_SLICE_DEFAULT_NS;
	nvrm_chan_presleep_hook = NULL;
	nvrm_getpid_hook = NULL;
	fail_calloc_at(0);
}

static void
buf_release(nvrm_client *cl, test_buf *b)
{
	if (b->cpu != NULL)
		(void)nvrm_mem_unmap_cpu(b->mem);
	if (b->mem != NULL)
		nvrm_mem_free(b->mem);
	if (b->va != 0)
		(void)nvrm_va_release(cl, b->va);
	memset(b, 0, sizeof(*b));
}
