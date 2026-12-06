/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_probe_main.h - the helpers and the main function of launch_probe.  Included by launch_probe.c, in order; not a file of its own.
 */

/* One kernel launch with the program in memory of a kind, and a new queue
 * when the queue did not survive the one before. */
static int
step_launch(gpu_ctx *g, const char *name, uint32_t kind, const char *what)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	char why[DETAIL_LEN], redo[DETAIL_LEN];
	int rc;

	if (!queue_alive(g) && queue_make(g, redo, sizeof(redo)) != 0) {
		probe_line(0, name, "no queue to launch on: %s", redo);
		return (0);
	}
	rc = nvrm_compute_kernel_create_in(g->cx, kind, &p, &k);
	if (rc != NVRM_OK) {
		probe_line(0, name, "the program is not placed (code %d): %s", rc,
		    nvrm_compute_errmsg(g->cx));
		return (0);
	}
	probe_info("kernel", "%s at 0x%jx", what,
	    (uintmax_t)nvrm_compute_kernel_code_va(k));
	lp = launch_params(g, &kp);
	print_qmd(g, k, &lp);
	rc = launch_destroy(g, k, &lp, why, sizeof(why));
	if (rc != 0) {
		probe_line(0, name, "%s", why);
		return (0);
	}
	return (probe_line(1, name, "%s: the GPU wrote 0x%08x to 0x%jx after the "
	    "wait returned", what, PAYLOAD, (uintmax_t)(g->data.va +
	    TARGET_OFF)));
}

/* A grid of blocks of threads: every thread stores the same word. */
static int
step_grid(gpu_ctx *g)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	char why[DETAIL_LEN];
	int rc;

	if (!queue_alive(g) && queue_make(g, why, sizeof(why)) != 0)
		return (probe_line(0, "grid", "no queue to launch on: %s", why));
	if (nvrm_compute_kernel_create(g->cx, &p, &k) != NVRM_OK)
		return (probe_line(0, "grid", "the program is not placed: %s",
		    nvrm_compute_errmsg(g->cx)));
	lp = launch_params(g, &kp);
	lp.grid[0] = 4;
	lp.grid[1] = 2;
	lp.block[0] = 32;
	lp.block[1] = 2;
	rc = launch_destroy(g, k, &lp, why, sizeof(why));
	if (rc != 0)
		return (probe_line(0, "grid", "%s", why));
	return (probe_line(1, "grid", "8 blocks of 64 threads: the GPU wrote 0x%08x",
	    PAYLOAD));
}

/* A number of launches in a row: each is checked, the latency of each is
 * measured (launch, wait and read back). */
static int
step_repeat(gpu_ctx *g)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	kparams kp;
	uint64_t *lat, t0, deadline;
	uint64_t i, done = 0;
	char why[DETAIL_LEN];
	int ok = 1;

	if (!queue_alive(g) && queue_make(g, why, sizeof(why)) != 0)
		return (probe_line(0, "repeat", "no queue to launch on: %s", why));
	if (nvrm_compute_kernel_create(g->cx, &p, &k) != NVRM_OK)
		return (probe_line(0, "repeat", "the program is not placed: %s",
		    nvrm_compute_errmsg(g->cx)));
	lp = launch_params(g, &kp);
	lat = calloc((size_t)repeat_n, sizeof(*lat));
	if (lat == NULL) {
		nvrm_compute_kernel_destroy(k);
		return (probe_line(0, "repeat", "no memory for %ju samples",
		    (uintmax_t)repeat_n));
	}
	deadline = now_ns() + step_ns;
	cur->rep_planned = repeat_n;
	/* Time: O(repeat_n); Space: O(repeat_n). */
	for (i = 0; i < repeat_n; i++) {
		if (now_ns() > deadline) {
			ok = 0;
			snprintf(why, sizeof(why), "the step deadline of %ju ns "
			    "passed after %ju of %ju launches", (uintmax_t)step_ns,
			    (uintmax_t)done, (uintmax_t)repeat_n);
			break;
		}
		t0 = now_ns();
		if (launch_once(g, k, &lp, why, sizeof(why)) != 0) {
			ok = 0;
			snprintf(why + strlen(why), sizeof(why) - strlen(why),
			    " (launch %ju of %ju)", (uintmax_t)i,
			    (uintmax_t)repeat_n);
			break;
		}
		lat[done++] = now_ns() - t0;
	}
	if (nvrm_compute_kernel_destroy(k) != NVRM_OK && ok) {
		ok = 0;
		snprintf(why, sizeof(why), "destroying the kernel after %ju "
		    "launches: its launches did not finish", (uintmax_t)done);
	}
	cur->rep_done = done;
	if (done != 0) {
		qsort(lat, (size_t)done, sizeof(*lat), probe_cmp_u64);
		cur->lat_p50 = lat[(done - 1) / 2];
		cur->lat_p99 = lat[(done * 99) / 100];
		cur->lat_max = lat[done - 1];
		probe_info("latency_ns", "p50 %ju ns, p99 %ju ns, max %ju ns "
		    "(launch, wait and read back)", (uintmax_t)cur->lat_p50,
		    (uintmax_t)cur->lat_p99, (uintmax_t)cur->lat_max);
	}
	free(lat);
	if (!ok)
		return (probe_line(0, "repeat", "%s", why));
	return (probe_line(1, "repeat", "%ju launches in a row, each wrote 0x%08x",
	    (uintmax_t)done, PAYLOAD));
}

/* A launch of a program at an address that is not mapped kills the channel
 * and not the other one. */
static int
step_bad(gpu_ctx *g)
{
	nvrm_compute_kernel_params p = kernel_params();
	nvrm_compute_kernel *k = NULL;
	nvrm_compute_launch_params lp;
	nvrm_va_params vp = { 0, 0, 64 * KiB, 0, 0 };
	nvrm_compute_desc d;
	nvrm_compute_launch_result r = { .size = sizeof(r) };
	nvrm_submit_opts o = { .size = sizeof(o), .flags = 0,
	    .timeout_ns = 10ULL * 1000 * 1000 * 1000 };
	nvrm_compute *dead = NULL;
	probe_mem cb;
	kparams kp;
	char why[DETAIL_LEN], dead_text[DETAIL_LEN];
	uint64_t bad_va = 0;
	int rc, waited;

	if (!queue_alive(g) && queue_make(g, why, sizeof(why)) != 0)
		return (probe_line(0, "bad", "no queue to launch on: %s", why));
	/* the other queue: the one that gets the bad launch */
	rc = nvrm_compute_open(g->cl, NULL, &dead);
	if (rc != NVRM_OK)
		return (probe_line(0, "bad", "the second queue: %s",
		    nvrm_client_errmsg(g->cl)));
	rc = nvrm_va_reserve(g->cl, &vp, &bad_va);
	if (rc != NVRM_OK) {
		snprintf(why, sizeof(why), "no unmapped address: %s",
		    nvrm_client_errmsg(g->cl));
		nvrm_compute_close(dead);
		return (probe_line(0, "bad", "%s", why));
	}
	rc = mem_setup(g->cl, &cb, NVRM_MEM_SYSMEM, PAGE_BYTES, 0);
	if (rc != NVRM_OK) {
		snprintf(why, sizeof(why), "no constants for the bad launch: %s",
		    nvrm_client_errmsg(g->cl));
		(void)nvrm_va_release(g->cl, bad_va);
		nvrm_compute_close(dead);
		return (probe_line(0, "bad", "%s", why));
	}
	memset(&d, 0, sizeof(d));
	d.code_va = bad_va;
	d.num_gprs = LK_NUM_GPRS;
	d.block[0] = d.block[1] = d.block[2] = 1;
	d.grid[0] = d.grid[1] = d.grid[2] = 1;
	d.ncbufs = 1;
	d.cbufs[0].size = 64;
	d.cbufs[0].va = cb.va;
	rc = nvrm_compute_launch_desc(dead, &d, &o, &r);
	waited = rc;
	if (rc == NVRM_OK)
		waited = nvrm_compute_wait_point(dead, r.point, wait_ns);
	snprintf(dead_text, sizeof(dead_text), "%s", queue_text(dead));
	rc = queue_alive(&(gpu_ctx){ .cx = dead });
	nvrm_compute_close(dead);
	mem_release(g->cl, &cb);
	(void)nvrm_va_release(g->cl, bad_va);
	if (rc) {
		return (probe_line(0, "bad", "the launch of a program at the "
		    "unmapped 0x%jx did not kill the channel (launch/wait code "
		    "%d); %s", (uintmax_t)bad_va, waited, dead_text));
	}
	/* the first queue still launches */
	if (nvrm_compute_kernel_create(g->cx, &p, &k) != NVRM_OK)
		return (probe_line(0, "bad", "the program is not placed: %s",
		    nvrm_compute_errmsg(g->cx)));
	lp = launch_params(g, &kp);
	rc = launch_destroy(g, k, &lp, why, sizeof(why));
	if (rc != 0)
		return (probe_line(0, "bad", "the second channel died (%s) but the "
		    "first one did not keep launching: %s", dead_text, why));
	return (probe_line(1, "bad", "the channel of the launch at the unmapped "
	    "0x%jx died (%s); the first queue still launched and wrote "
	    "0x%08x", (uintmax_t)bad_va, dead_text, PAYLOAD));
}

static int
step_cleanup(gpu_ctx *g)
{
	int closed = NVRM_OK, ok;

	if (g->cx != NULL) {
		closed = nvrm_compute_close(g->cx);
		g->cx = NULL;
	}
	mem_release(g->cl, &g->data);
	ok = probe_cleanup_line(g->cl);
	if (closed != NVRM_OK)
		ok = probe_line(0, "cleanup", "the queue's launches did not "
		    "finish before it was closed: %s", nvrm_error_id(closed));
	return (ok);
}

/* The whole probe of one GPU. */
static void
run_gpu(nvrm_device *dev, void *vrec)
{
	gpu_rec *rec = vrec;
	gpu_ctx g;
	char err[DETAIL_LEN];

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
	if (!mem_make(&g, err, sizeof(err))) {
		probe_line(0, "launch_sys", "%s", err);
		NOT_REACHED("launch_sys", 0);
		goto out;
	}
	/* One failed launch does not stop the run: the later steps get a new
	 * queue when this one died, so one boot says which steps work. */
	(void)step_launch(&g, "launch_sys", NVRM_MEM_SYSMEM,
	    "the program in system memory");
	(void)step_launch(&g, "launch_vid", NVRM_MEM_VRAM,
	    "the program in video memory");
	(void)step_grid(&g);
	(void)step_repeat(&g);
	(void)step_bad(&g);
out:
	(void)step_cleanup(&g);
	nvrm_client_close(g.cl);
}

/* ---- the output ------------------------------------------------------------ */

/* What a GPU's JSON object has after its steps. */
static void
json_tail(const void *rec)
{
	const gpu_rec *g = rec;

	(void)printf(",\"latency_ns\":{\"p50\":%ju,\"p99\":%ju,\"max\":%ju},"
	    "\"repeat\":{\"done\":%ju,\"planned\":%ju}",
	    (uintmax_t)g->lat_p50, (uintmax_t)g->lat_p99, (uintmax_t)g->lat_max,
	    (uintmax_t)g->rep_done, (uintmax_t)g->rep_planned);
}

static void
print_json(void)
{
	probe_json_doc("launch-probe/1", gpus, ngpus, sizeof(gpus[0]),
	    json_tail);
}

static void
banner(nvrm_ctx *ctx, unsigned n)
{
	printf("INFO backend %s, %u GPU(s), wait timeout %ju ns, step "
	    "deadline %ju ns, %ju repeats\n", nvrm_backend_name(ctx), n,
	    (uintmax_t)wait_ns, (uintmax_t)step_ns, (uintmax_t)repeat_n);
}

int
main(int argc, char **argv)
{
	if (probe_args(argc, argv) != 0)
		return (2);
	wait_ns = env_u64("BOOT_LAUNCH_WAIT_NS", WAIT_DEFAULT_NS);
	step_ns = env_u64("BOOT_LAUNCH_STEP_NS",
	    STEP_SECONDS_DEFAULT * 1000000000ULL);
	repeat_n = env_u64("BOOT_LAUNCH_REPEAT", REPEAT_DEFAULT);
	return (probe_main(banner, print_json, gpus, sizeof(gpus[0]), MAX_GPUS,
	    &ngpus, run_gpu));
}
