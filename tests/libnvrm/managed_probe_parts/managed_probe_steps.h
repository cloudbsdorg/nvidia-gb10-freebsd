/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_steps.h - a sequence of steps of managed_probe, and the free
 * address both sequences map at.  Included by managed_probe.c; not a file of
 * its own.
 */

#define FAKE_BACKEND		"fake"

/* A step says its own line and returns whether the next one can run. */
typedef struct probe_seq {
	const char	*name;
	int		(*run)(void *ctx, const char *name);
	int		always;		/* a release: run after a failure too */
} probe_seq;

/* The step NAME of a sequence is the function <sequence>_step_NAME. */
#define PROBE_STEP(sequence, step)					\
	{ .name = #step, .run = sequence##_step_##step }
#define PROBE_RELEASE(sequence, step)					\
	{ .name = #step, .run = sequence##_step_##step, .always = 1 }
#define PROBE_NSTEPS(seq)	(sizeof(seq) / sizeof((seq)[0]))

/* Run the steps in order.  After one that failed, only the releases run; the
 * others say that they were not reached, which is a failure too.
 * Time: O(n); Space: O(1). */
static void
seq_run(const probe_seq *seq, unsigned n, void *ctx)
{
	unsigned i;
	int ok = 1;

	for (i = 0; i < n; i++) {
		if (!ok && !seq[i].always)
			(void)probe_line(0, seq[i].name, "not reached");
		else if (!seq[i].run(ctx, seq[i].name))
			ok = 0;
	}
}

/* An address with bytes free above it, NVRM_MANAGED_HUGE_PAGE aligned; NULL
 * when there is none.  Found by mapping twice the alignment and letting go. */
static void *
free_address(size_t bytes)
{
	size_t room = bytes + NVRM_MANAGED_HUGE_PAGE;
	uintptr_t a;
	void *p;

	p = mmap(NULL, room, PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (p == MAP_FAILED)
		return (NULL);
	(void)munmap(p, room);
	a = ((uintptr_t)p + NVRM_MANAGED_HUGE_PAGE - 1) &
	    ~(uintptr_t)(NVRM_MANAGED_HUGE_PAGE - 1);
	return ((void *)a);
}
