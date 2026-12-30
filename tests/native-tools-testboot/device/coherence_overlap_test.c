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
 *   midpoint    when the CPU has announced its half, the counter holds exactly the first halves of both sides (the CPU's second half
 *               waits for the GPU, which is waiting for the CPU): the two sides are met in the middle of their work;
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

static _Atomic uint32_t area[9 * LINE / sizeof(uint32_t)];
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

/* The GPU of the exercise, in a few lines: arrive, add the first half, meet, add the second half, wait for the CPU. */
static void
gpu_plays(struct shared_run *run, uint32_t *at_arrival, uint32_t *at_midpoint)
{
	pause_ms(GPU_LATE_MS);
	*at_arrival = atomic_load(run->counter);
	atomic_fetch_add(&run->area[CTL_ARRIVED], GPU_THREADS);
	atomic_fetch_add(run->counter, GPU_THREADS * (GPU_ADDS / 2));
	wait_for(run, &run->area[CTL_CPU_HALF], 1);
	*at_midpoint = atomic_load(run->counter);
	atomic_fetch_add(&run->area[CTL_GPU_HALF], GPU_THREADS);
	atomic_fetch_add(run->counter, GPU_THREADS * (GPU_ADDS - GPU_ADDS / 2));
	wait_for(run, &run->area[CTL_CPU_DONE], 1);
}

int
main(int argc, char **argv)
{
	struct shared_run run;
	pthread_t cpu;
	uint32_t at_arrival = 0, at_midpoint = 0, total = GPU_THREADS * GPU_ADDS + CPU_ADDS;
	int old = argc > 1 && strcmp(argv[1], "old") == 0;

	reset(&run);
	pthread_create(&cpu, NULL, old ? cpu_adds_old : cpu_adds, &run);
	gpu_plays(&run, &at_arrival, &at_midpoint);
	pthread_join(cpu, NULL);
	check(at_arrival == 0, "arrival: the CPU added nothing before the last GPU thread arrived");
	check(at_midpoint == GPU_THREADS * (GPU_ADDS / 2) + CPU_ADDS / 2,
	    "midpoint: the counter holds exactly the first halves of both sides when the CPU announces its half");
	check(atomic_load(run.counter) == total, "end: the counter is the total");
	check(atomic_load(&area[CTL_CPU_DONE]) == 1, "end: the CPU announced its end");
	check(run.cpu_late == 0, "end: no CPU wait gave up");

	/* A GPU that never comes: the exercise is cancelled; the CPU gives up, adds nothing and still announces its end. */
	reset(&run);
	pthread_create(&cpu, NULL, old ? cpu_adds_old : cpu_adds, &run);
	pause_ms(STALL_MS);
	atomic_store(&run.cancel, 1);
	pthread_join(cpu, NULL);
	check(atomic_load(run.counter) == (old ? CPU_ADDS : 0), "stalled: a CPU that waits for a GPU that never comes adds nothing");
	check(old || run.cpu_late == 1, "stalled: the wait gave up and was counted");
	check(atomic_load(&area[CTL_CPU_DONE]) == 1, "stalled: the CPU announced its end");
	return (failures != 0);
}
