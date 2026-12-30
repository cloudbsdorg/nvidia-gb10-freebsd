/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_overlap_test.c - the CPU side of the sysatomic protocol of device_math_coherence.c, on the host, against a thread that plays
 * the GPU.  The exercise is worth running on a card only if the CPU and the GPU really add at the same time; on a fast host the old
 * exercise let all 256000 CPU adds finish before the first GPU block ran, and the count was right with no overlap.  Here the stand-in
 * GPU arrives late, and the test looks at the counter at the moments the protocol fixes:
 *
 *   arrival     the counter is still 0 when the last GPU thread arrives: the CPU did not start before the GPU was in its loop;
 *   midpoint    both sides announce their midpoints with a release and read the other's with an acquire; the sample taken then, while
 *               both are held (the CPU's second half waits for the GPU's sample, the GPU's for the CPU's), is exactly the first halves
 *               of both sides: the two sides are met in the middle of their work;
 *   broken      three models in which an order is broken must be seen as a wrong sample, so that the check can fail: a GPU whose
 *               announcement overtakes its first-half adds, a GPU whose second half starts before the sample, a CPU whose announcement
 *               overtakes its first-half adds.  (A host with strong ordering shows no overtaking of its own, so the test makes it.)
 *   end         after the GPU's second half and the CPU's end the counter is the total, and the CPU announced its end.
 *   stalled     a GPU that never arrives is waited for no longer once the exercise is cancelled: the CPU is late, adds nothing, and
 *               still announces its end, so that a GPU that comes later does not wait for it.
 *
 * "coherence_overlap_test old" runs the same checks against the old CPU side (one loop, no barrier): the arrival check must fail,
 * which shows the test can.  The program is built by coherence_fault_test.sh with the thread sanitizer when it is there.
 */
#include <time.h>
#include <unistd.h>

#include "device_math_coherence.c"

enum { GPU_LATE_MS = 50, STALL_MS = 100, MS = 1000000 };

static _Atomic uint32_t area[AREA_BYTES / sizeof(uint32_t)];
static int failures;

static void
check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

static void
pause_ms(int ms)
{
	struct timespec t = { 0, (long)ms * MS };

	nanosleep(&t, NULL);
}

/* The CPU side as it was: one loop of adds, no barrier. */
static void *
cpu_adds_old(void *arg)
{
	struct shared_run *run = arg;

	add_to_counter(run, CPU_ADDS);
	atomic_store_explicit(&run->area[CTL_CPU_HALF], 1, memory_order_release);
	atomic_store_explicit(&run->area[CTL_CPU_SAMPLED], 1, memory_order_release);
	atomic_store_explicit(&run->area[CTL_CPU_DONE], 1, memory_order_release);
	return (NULL);
}

static void
reset(struct shared_run *run)
{
	memset((void *)area, 0, sizeof(area));
	memset(run, 0, sizeof(*run));
	run->area = area;
	run->counter = &area[0];
}

/* The models of the GPU side: the protocol of the kernel (arrive, add the first half, announce it, meet the CPU, sample, announce the
 * sample, wait for the CPU's, add the second half, wait for the CPU's end), and two that break the order the announcements exist for. */
enum gpu_model {
	GPU_ORDERED,		/* the kernel's order */
	GPU_ANNOUNCE_FIRST,	/* the announcement of the midpoint overtakes the first-half adds (a release that does not order) */
	GPU_SECOND_EARLY	/* the second half starts before the announcement, so before the CPU's sample */
};

static void
gpu_plays(struct shared_run *run, enum gpu_model model, uint32_t *at_arrival)
{
	uint32_t first = GPU_THREADS * (GPU_ADDS / 2), second = GPU_THREADS * (GPU_ADDS - GPU_ADDS / 2);
	uint32_t expected = first + CPU_ADDS / 2;

	pause_ms(GPU_LATE_MS);
	*at_arrival = atomic_load(run->counter);
	atomic_fetch_add(&run->area[CTL_ARRIVED], GPU_THREADS);
	if (model == GPU_ANNOUNCE_FIRST) {
		atomic_fetch_add_explicit(&run->area[CTL_GPU_HALF], GPU_THREADS, memory_order_release);
		pause_ms(GPU_LATE_MS);
		atomic_fetch_add(run->counter, first);
	} else {
		atomic_fetch_add(run->counter, first);
		if (model == GPU_SECOND_EARLY)
			atomic_fetch_add(run->counter, second);
		atomic_fetch_add_explicit(&run->area[CTL_GPU_HALF], GPU_THREADS, memory_order_release);
	}
	if (wait_for(run, &run->area[CTL_CPU_HALF], 1)) {
		if (atomic_load_explicit(run->counter, memory_order_acquire) != expected)
			atomic_fetch_add(&run->area[CTL_GPU_BAD], GPU_THREADS);
		atomic_fetch_add_explicit(&run->area[CTL_GPU_SAMPLED], GPU_THREADS, memory_order_release);
		wait_for(run, &run->area[CTL_CPU_SAMPLED], 1);
	}
	if (model != GPU_SECOND_EARLY)
		atomic_fetch_add(run->counter, second);
	wait_for(run, &run->area[CTL_CPU_DONE], 1);
}

/* The CPU side with the announcement of its midpoint before its first half: what a store without release ordering may look like to
 * the other side.  It adds the first half after a pause, then meets the GPU as the exercise does. */
static void *
cpu_adds_announces_first(void *arg)
{
	struct shared_run *run = arg;

	wait_for(run, &run->area[CTL_ARRIVED], GPU_THREADS);
	atomic_store_explicit(&run->area[CTL_CPU_HALF], 1, memory_order_release);
	pause_ms(GPU_LATE_MS);
	add_to_counter(run, CPU_ADDS / 2);
	if (cpu_meets_gpu(run))
		add_to_counter(run, CPU_ADDS - CPU_ADDS / 2);
	atomic_store_explicit(&run->area[CTL_CPU_SAMPLED], 1, memory_order_release);
	atomic_store_explicit(&run->area[CTL_CPU_DONE], 1, memory_order_release);
	return (NULL);
}

/* One run of the protocol: the CPU side (the exercise's, the old one, or the one that announces first) against a model of the GPU. */
static void
play(struct shared_run *run, void *(*cpu_side)(void *), enum gpu_model model, uint32_t *at_arrival)
{
	pthread_t cpu;

	reset(run);
	pthread_create(&cpu, NULL, cpu_side, run);
	gpu_plays(run, model, at_arrival);
	pthread_join(cpu, NULL);
}

int
main(int argc, char **argv)
{
	struct shared_run run;
	pthread_t cpu;
	uint32_t at_arrival = 0, expected = GPU_THREADS * (GPU_ADDS / 2) + CPU_ADDS / 2, total = GPU_THREADS * GPU_ADDS + CPU_ADDS;
	int old = argc > 1 && strcmp(argv[1], "old") == 0;

	play(&run, old ? cpu_adds_old : cpu_adds, GPU_ORDERED, &at_arrival);
	check(at_arrival == 0, "arrival: the CPU added nothing before the last GPU thread arrived");
	check(old || run.midpoint == expected, "midpoint: the sample taken while both sides were held is exactly the first halves of both");
	check(old || (!run.sample_bad && atomic_load(&area[CTL_GPU_BAD]) == 0), "midpoint: neither side saw a wrong sample");
	check(atomic_load(run.counter) == total, "end: the counter is the total");
	check(atomic_load(&area[CTL_CPU_DONE]) == 1, "end: the CPU announced its end");
	check(run.cpu_late == 0, "end: no CPU wait gave up");
	if (old)
		return (failures != 0);

	/* the orders the announcements exist for, broken one at a time: each must be seen as a wrong sample */
	play(&run, cpu_adds, GPU_ANNOUNCE_FIRST, &at_arrival);
	check(run.sample_bad && run.midpoint < expected, "a GPU whose announcement overtakes its first-half adds is caught: the CPU's sample is low");
	play(&run, cpu_adds, GPU_SECOND_EARLY, &at_arrival);
	check(run.sample_bad && run.midpoint > expected, "a GPU whose second half starts before the sample is caught: the CPU's sample is high");
	play(&run, cpu_adds_announces_first, GPU_ORDERED, &at_arrival);
	check(atomic_load(&area[CTL_GPU_BAD]) == GPU_THREADS, "a CPU whose announcement overtakes its first-half adds is caught: the GPU's sample is low");

	/* A GPU that never comes: the exercise is cancelled; the CPU gives up, adds nothing and still announces its end. */
	reset(&run);
	pthread_create(&cpu, NULL, cpu_adds, &run);
	pause_ms(STALL_MS);
	atomic_store(&run.cancel, 1);
	pthread_join(cpu, NULL);
	check(atomic_load(run.counter) == 0, "stalled: a CPU that waits for a GPU that never comes adds nothing");
	check(run.cpu_late == 1, "stalled: the wait gave up and was counted");
	check(atomic_load(&area[CTL_CPU_DONE]) == 1 && atomic_load(&area[CTL_CPU_SAMPLED]) == 1, "stalled: the CPU announced its end, and the end of the sampling");
	return (failures != 0);
}
