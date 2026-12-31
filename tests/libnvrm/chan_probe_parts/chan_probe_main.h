/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_probe_main.h - the helpers and the main function of chan_probe.  Included by chan_probe.c, in order; not a file of its own.
 */

/* The whole probe of one GPU. */
static void
run_gpu(nvrm_device *dev, void *vrec)
{
	gpu_rec *rec = vrec;
	gpu_ctx g;

	memset(&g, 0, sizeof(g));
	g.cl = probe_client(dev, (probe_gpu *)rec);
	if (g.cl == NULL) {
		NOT_REACHED("create", 1);
		return;
	}
	if (!step_create(&g)) {
		NOT_REACHED("create", 0);
		goto out;
	}
	if (mem_setup(g.cl, &g.sem, FRAME_BYTES, 0) != NVRM_OK ||
	    mem_setup(g.cl, &g.pb, FRAME_BYTES, NVRM_MAP_READ_ONLY) !=
	    NVRM_OK) {
		probe_line(0, "release", "the objects of the release: %s",
		    nvrm_client_errmsg(g.cl));
		NOT_REACHED("release", 0);
		goto out;
	}
	if (nvrm_mem_write(g.sem.mem, 0, zeros, sizeof(zeros)) != NVRM_OK) {
		probe_line(0, "release", "the semaphore is not zeroed: %s",
		    nvrm_client_errmsg(g.cl));
		NOT_REACHED("release", 0);
		goto out;
	}
	if (!step_release(&g)) {
		NOT_REACHED("release", 0);
		goto out;
	}
	/* One failed wait does not stop the run: the stress and the isolation
	 * steps still run, so the boot says whether the channel was broken by
	 * that failure or only slow.  The failure itself is counted and
	 * reported by the step that found it. */
	(void)step_latency(&g);
	if (!step_stress(&g)) {
		NOT_REACHED("stress", 0);
		goto out;
	}
	if (!step_isolation(&g)) {
		NOT_REACHED("isolation", 0);
		goto out;
	}
out:
	(void)step_cleanup(&g);
	nvrm_client_close(g.cl);
}

/* What a GPU's JSON object has after its steps. */
static void
json_tail(const void *rec)
{
	const gpu_rec *g = rec;

	(void)printf(",\"latency_ns\":{\"p50\":%ju,\"p99\":%ju,"
	    "\"max\":%ju},\"stress\":{\"done\":%ju,\"planned\":%ju,"
	    "\"seconds\":%ju}", (uintmax_t)g->lat_p50, (uintmax_t)g->lat_p99,
	    (uintmax_t)g->lat_max, (uintmax_t)g->st_done,
	    (uintmax_t)g->st_planned, (uintmax_t)g->st_seconds);
}

/* The whole probe as one JSON document. */
static void
print_json(void)
{
	probe_json_doc("chan-probe/1", gpus, ngpus, sizeof(gpus[0]), json_tail);
}

static void
banner(nvrm_ctx *ctx, unsigned n)
{
	printf("INFO backend %s, %u GPU(s), wait timeout %ju ns, step "
	    "deadline %ju ns\n", nvrm_backend_name(ctx), n, (uintmax_t)wait_ns,
	    (uintmax_t)step_ns);
}

/* chan_probe --copy [--json]: the copy channel steps only. */
static void
copy_banner(nvrm_ctx *ctx, unsigned n)
{
	printf("INFO backend %s, %u GPU(s), copy channel probe, wait timeout %ju ns\n",
	    nvrm_backend_name(ctx), n, (uintmax_t)wait_ns);
}

static void
json_tail_copy(const void *rec)
{
	(void)rec;
}

static void
print_json_copy(void)
{
	probe_json_doc("chan-probe-copy/1", gpus, ngpus, sizeof(gpus[0]),
	    json_tail_copy);
}

int
main(int argc, char **argv)
{
	int copy_mode = argc > 1 && strcmp(argv[1], "--copy") == 0;

	if (copy_mode) {
		argc--;
		argv++;
	}
	if (probe_args(argc, argv) != 0)
		return (2);
	/* The timeout of every wait and the deadline of every step: both have
	 * a default and both are settable, so that a probe never waits for a
	 * GPU that will not answer. */
	wait_ns = env_u64("BOOT_CHAN_WAIT_NS", WAIT_TIMEOUT_DEFAULT_NS);
	step_ns = env_u64("BOOT_CHAN_STEP_NS",
	    STEP_SECONDS_DEFAULT * 1000000000ULL);
	if (copy_mode)
		return (probe_main(copy_banner, print_json_copy, gpus,
		    sizeof(gpus[0]), MAX_GPUS, &ngpus, run_gpu_copy));
	return (probe_main(banner, print_json, gpus, sizeof(gpus[0]), MAX_GPUS,
	    &ngpus, run_gpu));
}
