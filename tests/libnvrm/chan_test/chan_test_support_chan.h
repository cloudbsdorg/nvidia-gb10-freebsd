/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_support_chan.h - a channel in one call and the dead-state check
 */

static nvrm_chan *
make_chan(nvrm_client *cl, uint32_t engines, uint32_t entries)
{
	nvrm_chan_params p = { .engines = engines, .entries = entries };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK(ch != NULL);
	/* A copy channel starts as a backend leaves it after its first
	 * push: the copy class bound (test_copy_needs_bind shows the refusal
	 * without it). */
	if (ch != NULL && (engines & NVRM_ENG_COPY) != 0)
		nvrm_fake_chan_bind_copy(ch);
	return (ch);
}

static void
check_dead(nvrm_chan *ch, uint32_t error)
{
	nvrm_chan_status st = { .size = sizeof(st) };

	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, error);
}
