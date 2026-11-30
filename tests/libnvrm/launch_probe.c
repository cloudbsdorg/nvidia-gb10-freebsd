/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_probe.c - the live check of the compute launch calls (Track #2437)
 * for a test boot: on every GPU the library enumerates (no index is assumed;
 * each line names the GPU by its PCI address), open a client, create a compute
 * GPFIFO channel and a compute context, and launch a kernel: one thread that
 * stores a constant to a global address.  The kernel is SASS that NAK, the
 * compiler of our Mesa fork, wrote for the card's shader model
 * (launch_kernel.h, kernels/regen.sh).  The probe waits for the launch's
 * point and then reads the word back.  It needs the driver and nothing else
 * (no Linux layer); with NVRM_BACKEND=fake it runs on the software GPU (the
 * suite does that).
 *
 * Steps, per GPU: create (the channel and the context), launch_sys (the
 * program in system memory), launch_vid (the program in video memory), grid (a
 * grid of several blocks of several threads), repeat (a number of launches in a
 * row, with their latency), bad (a launch of a program at an address that is
 * not mapped kills one channel while the other keeps launching), cleanup.
 * A step that probe_fails says why in full: the word that was read and the one that
 * was wanted, the channel's state and error, where the ring stands, the
 * library's message, and the QMD the GPU was given.  After a failure that
 * killed the channel the later steps get a new one, so that one boot says
 * which steps work.
 *
 * Output: one line per step, "PASS gpu N (dddd:bb:ss.f) STEP: detail" or
 * "FAIL ...", for results.txt of the boot kit.  Exit status: the number of
 * FAIL lines (capped at 100); 101 when nothing could be enumerated.  With
 * --json the same facts are one JSON document on stdout instead of the lines.
 */
#include <sys/types.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>

#include "lk_params.h"
#include "probe_util.h"
#include "probe_report.h"

#define KiB		1024ULL
#define MiB		(1024ULL * KiB)

#define PAGE_BYTES	(4 * KiB)
#define SENTINEL	0xdeadbeefU
#define PAYLOAD		0xc0def00dU
#define TARGET_OFF	0x40		/* the word the kernel writes, in the data page */
#ifndef MAX_GPUS
#define MAX_GPUS	NVRM_MAX_GPUS	/* the library's own limit; a test may set less */
#endif
#define DETAIL_LEN	PROBE_DETAIL_LEN
#define WAIT_DEFAULT_NS	(2ULL * 1000 * 1000 * 1000)
#define REPEAT_DEFAULT	1000ULL
#define STEP_SECONDS_DEFAULT	60ULL
/*
 * The windows of the launch: the compute engine reads a generic address from
 * 0xff000000 to 4 GiB as local memory and the 4 GiB above it as shared memory,
 * so the word the kernel writes must not be in them.
 */
#define WINDOW_LO	0xff000000ULL
#define WINDOW_HI	(2ULL << 32)

/* One memory object of ours: the VA it is mapped at. */
typedef struct probe_mem {
	nvrm_mem	*mem;
	uint64_t	va;
} probe_mem;

typedef struct gpu_rec {
	PROBE_GPU_COMMON;
	uint64_t	lat_p50, lat_p99, lat_max;
	uint64_t	rep_done, rep_planned;
} gpu_rec;

/* What is open while one GPU is measured. */
typedef struct gpu_ctx {
	nvrm_client	*cl;
	nvrm_compute	*cx;
	probe_mem	data;		/* the page the kernel writes to */
	uint32_t	cls;		/* the compute class of the queue */
	unsigned	queues;		/* queues made so far */
} gpu_ctx;

#define NOT_REACHED(from, cleanup_too)				\
	probe_not_reached(step_names, sizeof(step_names) / sizeof(step_names[0]), \
	    (from), (cleanup_too))

static const char *const step_names[] = {
	"create", "launch_sys", "launch_vid", "grid", "repeat", "bad", "cleanup"
};

static gpu_rec gpus[MAX_GPUS];
static unsigned ngpus;
/* the record of the GPU being measured (the common prefix is the reporter's) */
#define cur ((gpu_rec *)probe_cur)
static uint64_t wait_ns = WAIT_DEFAULT_NS;
static uint64_t step_ns;
static uint64_t repeat_n = REPEAT_DEFAULT;

/* ---- memory ---------------------------------------------------------------- */

/* Reserve the VA of an object, allocate it (kind: NVRM_MEM_SYSMEM or
 * NVRM_MEM_VRAM), map it for the GPU and the CPU. */
static void
mem_release(nvrm_client *cl, probe_mem *m)
{
	if (m->mem != NULL) {
		nvrm_mem_free(m->mem);
		m->mem = NULL;
	}
	if (m->va != 0) {
		(void)nvrm_va_release(cl, m->va);
		m->va = 0;
	}
}

static int
mem_setup(nvrm_client *cl, probe_mem *m, uint32_t kind, uint64_t bytes,
    uint64_t align)
{
	nvrm_va_params vp = { 0, 0, bytes, align, 0 };
	nvrm_mem_params mp = { 0, kind, 0, 0, bytes, 0, 0, 0, 0 };
	nvrm_gpu_map_params gp = { 0 };
	void *cpu;
	int rc;

	memset(m, 0, sizeof(*m));
	rc = nvrm_va_reserve(cl, &vp, &m->va);
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(cl, &mp, &m->mem);
	gp.va = m->va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(m->mem, &gp);
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_cpu(m->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    &cpu);
	if (rc != NVRM_OK)
		mem_release(cl, m);
	return (rc);
}

/* ---- the queue ------------------------------------------------------------- */

/* Make a compute queue (a channel and the launch area); the reason of a
 * refusal goes into why.  Returns 0 or the error code. */
static int
queue_make(gpu_ctx *g, char *why, size_t whylen)
{
	int rc;

	if (g->cx != NULL) {
		(void)nvrm_compute_close(g->cx);	/* a dead queue is replaced */
		g->cx = NULL;
	}
	rc = nvrm_compute_open(g->cl, NULL, &g->cx);
	if (rc != NVRM_OK) {
		snprintf(why, whylen, "the compute queue: %s",
		    nvrm_client_errmsg(g->cl));
		g->cx = NULL;
		return (rc);
	}
	g->queues++;
	return (0);
}

static int
queue_alive(gpu_ctx *g)
{
	nvrm_chan_status st = { 0 };

	if (g->cx == NULL || nvrm_compute_status_get(g->cx, &st) != NVRM_OK)
		return (0);
	return (st.state == NVRM_CHAN_ALIVE);
}

/* The queue's channel state in one string. */
static const char *
queue_text(nvrm_compute *cx)
{
	static char buf[192];
	nvrm_chan_status st = { 0 };

	if (cx == NULL || nvrm_compute_status_get(cx, &st) != NVRM_OK) {
		snprintf(buf, sizeof(buf), "the channel status is not readable");
		return (buf);
	}
	snprintf(buf, sizeof(buf), "state %s, error %u, gp_get %u, gp_put %u, "
	    "submitted %ju, completed %ju",
	    st.state == NVRM_CHAN_DEAD ? "dead" : "alive", st.error, st.gp_get,
	    st.gp_put, (uintmax_t)st.submitted, (uintmax_t)st.completed);
	return (buf);
}

/* ---- the kernel ------------------------------------------------------------ */

/* Put the sentinel in the word the kernel writes. */
static int
data_reset(gpu_ctx *g, uint32_t value)
{
	return (nvrm_mem_write(g->data.mem, TARGET_OFF, &value, sizeof(value)));
}

/* The QMD the GPU is given for a launch of slot 0 of a kernel, as the
 * dwords that are not zero: the boot log says what the GPU was told. */
static void
print_qmd(gpu_ctx *g, nvrm_compute_kernel *k, const nvrm_compute_launch_params *lp)
{
	nvrm_compute_info xi = { 0 };
	nvrm_compute_desc d;
	uint32_t q[96];
	char text[DETAIL_LEN];
	size_t n = 0;
	unsigned i;
	int rc;

	if (nvrm_compute_info_get(g->cx, &xi) != NVRM_OK)
		return;
	memset(&d, 0, sizeof(d));
	d.code_va = nvrm_compute_kernel_code_va(k);
	d.num_gprs = LK_NUM_GPRS;
	d.barriers = xi.barriers;
	memcpy(d.block, lp->block, sizeof(d.block));
	memcpy(d.grid, lp->grid, sizeof(d.grid));
	d.ncbufs = 1;
	d.cbufs[0].size = (NVRM_CB0_HEADER_BYTES + LK_PARAM_BYTES + 15) & ~15U;
	d.cbufs[0].va = xi.area_va + xi.cb0_offset;
	rc = nvrm_compute_qmd_build(xi.cls_compute, &d, q, sizeof(q), text,
	    sizeof(text));
	if (rc != NVRM_OK) {
		probe_info("qmd", "not built: %s", text);
		return;
	}
	text[0] = '\0';
	for (i = 0; i < 96 && n < sizeof(text) - 24; i++)
		if (q[i] != 0)
			n += (size_t)snprintf(text + n, sizeof(text) - n,
			    "%s%u=%08x", n != 0 ? " " : "", i, q[i]);
	probe_info("qmd", "code 0x%jx, constants at 0x%jx (slot 0), nonzero "
	    "dwords (index=value): %s", (uintmax_t)d.code_va,
	    (uintmax_t)d.cbufs[0].va, text);
}

/*
 * One launch and its check: reset the word, launch, wait for the queue,
 * read the word.  The reason of a failure is in why: the part that failed
 * (the launch, the wait or the check), the library's message copied out
 * before any other call, the word and the one wanted, and the channel.
 */
static int
launch_once(gpu_ctx *g, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *lp, char *why, size_t len)
{
	char said[DETAIL_LEN];
	uint32_t got = 0;
	int rc;

	rc = data_reset(g, SENTINEL);
	if (rc != NVRM_OK) {
		snprintf(why, len, "the word is not reset: %s",
		    nvrm_client_errmsg(g->cl));
		return (rc);
	}
	rc = nvrm_compute_launch(g->cx, k, lp);
	if (rc != NVRM_OK) {
		snprintf(said, sizeof(said), "%s", nvrm_compute_errmsg(g->cx));
		snprintf(why, len, "the launch failed (code %d: %s); %s", rc,
		    said[0] != '\0' ? said : "the library gave no message",
		    queue_text(g->cx));
		return (rc);
	}
	rc = nvrm_compute_wait(g->cx, wait_ns);
	if (rc != NVRM_OK) {
		snprintf(said, sizeof(said), "%s", nvrm_compute_errmsg(g->cx));
		snprintf(why, len, "the wait for the launch failed (code %d: "
		    "%s); %s", rc, said[0] != '\0' ? said :
		    "the library gave no message", queue_text(g->cx));
		return (rc);
	}
	rc = nvrm_mem_read(g->data.mem, TARGET_OFF, &got, sizeof(got));
	if (rc != NVRM_OK) {
		snprintf(why, len, "the word is not readable: %s",
		    nvrm_client_errmsg(g->cl));
		return (rc);
	}
	if (got != PAYLOAD) {
		snprintf(why, len, "the wait returned, but the word at 0x%jx "
		    "holds 0x%08x, not 0x%08x (it was reset to 0x%08x): the "
		    "kernel ran and wrote nothing, or did not run%s; %s",
		    (uintmax_t)(g->data.va + TARGET_OFF), got, PAYLOAD,
		    SENTINEL, g->cls != LK_CLASS ? " (this kernel is built for "
		    "another compute class than the GPU's: run "
		    "tests/libnvrm/kernels/regen.sh with SM and CLS)" : "",
		    queue_text(g->cx));
		return (NVRM_E_RM);
	}
	return (0);
}

/* A launch and its check, then the kernel is destroyed: a destroy that finds
 * the launches unfinished is a failure of the step, said in why (the GPU may
 * still be reading the code). */
static int
launch_destroy(gpu_ctx *g, nvrm_compute_kernel *k,
    const nvrm_compute_launch_params *lp, char *why, size_t len)
{
	int rc = launch_once(g, k, lp, why, len);
	int drc = nvrm_compute_kernel_destroy(k);

	if (rc == 0 && drc != NVRM_OK) {
		snprintf(why, len, "destroying the kernel after the launch: %s "
		    "(its launches did not finish)", nvrm_error_id(drc));
		return (drc);
	}
	return (rc);
}

/* The launch parameters of the probe's kernel: one thread, the target. */
static nvrm_compute_launch_params
launch_params(const gpu_ctx *g, kparams *kp)
{
	nvrm_compute_launch_params lp;

	kp->target = g->data.va + TARGET_OFF;
	kp->value = PAYLOAD;
	memset(&lp, 0, sizeof(lp));
	lp.grid[0] = lp.grid[1] = lp.grid[2] = 1;
	lp.block[0] = lp.block[1] = lp.block[2] = 1;
	lp.params = kp;
	lp.param_bytes = sizeof(*kp);
	return (lp);
}

/* ---- the steps ------------------------------------------------------------- */

/* The queue: a compute channel and the launch area. */
static int
step_create(gpu_ctx *g)
{
	nvrm_compute_info xi = { 0 };
	char why[DETAIL_LEN];
	int rc;

	rc = queue_make(g, why, sizeof(why));
	if (!probe_line(rc == 0, "create", "%s", rc == 0 ?
	    "a compute GPFIFO channel and its launch area (a compute queue)" :
	    why))
		return (0);
	if (nvrm_compute_info_get(g->cx, &xi) == NVRM_OK) {
		probe_info("chan_info", "cls_gpfifo %u, subch_class %s, sem_va "
		    "0x%jx", xi.cls_gpfifo, probe_classes_text(xi.subch_class),
		    (uintmax_t)xi.sem_va);
		probe_info("compute_info", "class 0x%04x (%u) on subchannel %u, "
		    "QMD %u.%u of %u bytes, %u slots, launch area 0x%jx",
		    xi.cls_compute, xi.cls_compute, xi.subch, xi.qmd_major,
		    xi.qmd_minor, xi.qmd_bytes, xi.slots, (uintmax_t)xi.area_va);
		g->cls = xi.cls_compute;
		if (xi.cls_compute != LK_CLASS)
			probe_info("kernel", "the kernel was compiled for class "
			    "0x%04x (shader model %u): this GPU's class is "
			    "0x%04x", LK_CLASS, LK_SM, xi.cls_compute);
	}
	return (1);
}

/* The memory of the kernel: the word it writes.  Returns 0 and says why when
 * it cannot. */
static int
mem_make(gpu_ctx *g, char *why, size_t len)
{
	int rc;

	rc = mem_setup(g->cl, &g->data, NVRM_MEM_SYSMEM, PAGE_BYTES, 0);
	if (rc != NVRM_OK) {
		snprintf(why, len, "the memory of the kernel: %s",
		    nvrm_client_errmsg(g->cl));
		return (0);
	}
	if (g->data.va + TARGET_OFF + 4 > WINDOW_LO &&
	    g->data.va + TARGET_OFF < WINDOW_HI) {
		snprintf(why, len, "the word the kernel writes is at 0x%jx, "
		    "inside the local and shared memory windows of the launch "
		    "(0x%jx to 0x%jx): not tested", (uintmax_t)(g->data.va +
		    TARGET_OFF), (uintmax_t)WINDOW_LO, (uintmax_t)WINDOW_HI);
		return (0);
	}
	probe_info("memory", "word 0x%jx", (uintmax_t)(g->data.va + TARGET_OFF));
	return (1);
}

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
