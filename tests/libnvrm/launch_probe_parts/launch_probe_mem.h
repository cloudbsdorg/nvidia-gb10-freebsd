/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_probe_mem.h - the helpers and the main function of launch_probe.  Included by launch_probe.c, in order; not a file of its own.
 */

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
	nvrm_va_params vp = { .bytes = bytes, .alignment = align };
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
