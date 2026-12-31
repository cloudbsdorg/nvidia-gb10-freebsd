/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_probe_method.h - the helpers and the main function of chan_probe.  Included by chan_probe.c, in order; not a file of its own.
 */

#define KiB	(1024ULL * 1024)

#define FRAME_BYTES		(4 * KiB)	/* the semaphore, the pushbuffer */
#define FRAME_DWORDS		6	/* the words of a semaphore release */
#define ISOLATION_VA_BYTES	(64 * KiB)	/* reserved, never mapped */
#define ISOLATION_DWORDS	8
/*
 * Every wait has a deadline and every step has one too: a probe that waits
 * for a GPU that never answers must say so and stop, not hold a test boot
 * open.  The wait's deadline is two seconds; the step's is the backstop for
 * a step whose waits all answer but whose work takes longer than that.
 * Both are set from the environment (BOOT_CHAN_WAIT_NS and
 * BOOT_CHAN_STEP_NS).
 */
#define WAIT_TIMEOUT_DEFAULT_NS	(2ULL * 1000 * 1000 * 1000)
#define STEP_SECONDS_DEFAULT	30ULL
#define SUBMIT_TIMEOUT_DEFAULT_NS	(10ULL * 1000 * 1000 * 1000)
#define LATENCY_SAMPLES		1000
#define STRESS_DEFAULT		100000ULL
#define STRESS_SECONDS_DEFAULT	300ULL
#define RELEASE_PAYLOAD		0x0000600d0000600dULL
#define MAX_GPUS		NVRM_MAX_GPUS
#define MAX_STEPS		16
#define DETAIL_LEN		512
/*
 * The pushbuffer slots: one per submit, so that no submit fetches the same
 * address twice in a row (the way NVIDIA's own pushbuffer library always
 * pushes its methods at a new offset).  A slot is a whole cache line and
 * the pushbuffer holds as many slots as it has room for.
 */
#define PB_SLOT_BYTES		64
#define PB_SLOTS		(FRAME_BYTES / PB_SLOT_BYTES)

/*
 * The wire format of the pushbuffer: the values of nvrm_methods.h, which is a
 * private header of the library.  The probe is built against the public
 * headers alone, so it carries the few it needs.
 */
#define MTHD_SEM_ADDR_LO	0x5c
#define MTHD_OP_INC		1U
#define SEM_RELEASE		1U
#define SEM_WFI			(1U << 20)
#define SEM_PAYLOAD_64		(1U << 24)

/* One memory object of ours: the VA it is mapped at and its CPU mapping. */
typedef struct probe_mem {
	nvrm_mem	*mem;
	uint64_t	va;
	void		*cpu;
} probe_mem;

/* What one GPU was measured: the steps, the latency and the stress. */
typedef struct gpu_rec {
	PROBE_GPU_COMMON;
	uint64_t	lat_p50, lat_p99, lat_max;
	uint64_t	st_done, st_planned, st_seconds;
} gpu_rec;

/* What is open while one GPU is measured. */
typedef struct gpu_ctx {
	nvrm_client	*cl;
	nvrm_chan	*ch[4];	/* the channel of the steps and the
					   isolation channel */
	unsigned	nch;
	probe_mem	sem;	/* the semaphore the GPU writes */
	probe_mem	pb;	/* the pushbuffer the GPU reads */
	uint64_t	chan_sem_va;	/* the progress semaphore of the channel */
	uint64_t	bad_va;	/* reserved, never mapped */
	unsigned	pb_slot;	/* the pushbuffer slot of the next submit */
	unsigned	submits;	/* the submits done so far */
} gpu_ctx;

#define NOT_REACHED(from, cleanup_too)				\
	probe_not_reached(step_names, sizeof(step_names) / sizeof(step_names[0]), \
	    (from), (cleanup_too))

static const char *const step_names[] = {
	"create", "release", "latency", "stress", "isolation", "cleanup"
};

static const uint8_t zeros[FRAME_BYTES];

static gpu_rec gpus[MAX_GPUS];
static unsigned ngpus;
/* the record of the GPU being measured (the common prefix is the reporter's) */
#define cur ((gpu_rec *)probe_cur)
/* The timeout of every wait, and the deadline of every step: both are set
 * from the environment, and both have a default, so that no wait and no
 * step can hold a test boot open. */
static uint64_t wait_ns = WAIT_TIMEOUT_DEFAULT_NS;
static uint64_t step_ns = STEP_SECONDS_DEFAULT * 1000000000ULL;

/* The header of a method: the subchannel, the method, the count and the op. */
static uint32_t
method_header(unsigned subch, unsigned method, unsigned count, unsigned op)
{
	return (((method >> 2) & 0xfffU) | ((subch & 7U) << 13) |
	    ((count & 0x1fffU) << 16) | ((op & 7U) << 29));
}

/* The channel status, in one string: the fields nvrm_chan_status holds. */
static const char *
chan_status_text(nvrm_chan *ch, nvrm_chan_status *st)
{
	static char buf[192];

	if (nvrm_chan_status_get(ch, st) != NVRM_OK) {
		snprintf(buf, sizeof(buf), "the status is not readable");
		return (buf);
	}
	snprintf(buf, sizeof(buf), "state %s, error %u, gp_get %u, gp_put %u, "
	    "submitted %ju, completed %ju",
	    st->state == NVRM_CHAN_DEAD ? "dead" : "alive", st->error,
	    st->gp_get, st->gp_put, (uintmax_t)st->submitted,
	    (uintmax_t)st->completed);
	return (buf);
}

/* Free an object and release its VA. */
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
	m->cpu = NULL;
}

/* The steps of setting up an object, in order; a refused one is named. */
static const char *const mem_step_names[] = {
	"reserve the address range", "allocate the object", "map it for the GPU",
};
enum { MEM_STEP_VA, MEM_STEP_ALLOC, MEM_STEP_MAP };

/* Reserve the VA of an object of the given kind (aligned to align bytes, 0 for
 * the default), allocate it and map it for the GPU; nothing is left behind when
 * a step is refused, and step (when not NULL) names the one that was. */
static int
mem_setup_aligned(nvrm_client *cl, probe_mem *m, uint64_t bytes, uint32_t kind,
    uint32_t map_flags, uint64_t align, const char **step)
{
	nvrm_va_params vp = { .bytes = bytes, .alignment = align };
	nvrm_mem_params mp = { 0, kind, 0, 0, bytes, 0, 0, 0, 0 };
	nvrm_gpu_map_params gp = { 0 };
	int rc, at = MEM_STEP_VA;

	memset(m, 0, sizeof(*m));
	rc = nvrm_va_reserve(cl, &vp, &m->va);
	if (rc == NVRM_OK) {
		at = MEM_STEP_ALLOC;
		rc = nvrm_mem_alloc(cl, &mp, &m->mem);
	}
	if (rc == NVRM_OK) {
		at = MEM_STEP_MAP;
		gp.flags = map_flags;
		gp.va = m->va;
		rc = nvrm_mem_map_gpu(m->mem, &gp);
	}
	if (rc != NVRM_OK) {
		mem_release(cl, m);
		if (step != NULL)
			*step = mem_step_names[at];
	}
	return (rc);
}

static int
mem_setup_gpu(nvrm_client *cl, probe_mem *m, uint64_t bytes, uint32_t kind,
    uint32_t map_flags)
{
	return (mem_setup_aligned(cl, m, bytes, kind, map_flags, 0, NULL));
}

/* The same, system memory, with a CPU view as well. */
static int
mem_setup(nvrm_client *cl, probe_mem *m, uint64_t bytes, uint32_t map_flags)
{
	int rc = mem_setup_gpu(cl, m, bytes, NVRM_MEM_SYSMEM, map_flags);

	if (rc != NVRM_OK)
		return (rc);
	rc = nvrm_mem_map_cpu(m->mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &m->cpu);
	if (rc != NVRM_OK)
		mem_release(cl, m);
	return (rc);
}

/*
 * The six words of a semaphore release, in the wire format of the
 * pushbuffer: an incrementing header, the address of the semaphore (two
 * words), the payload (two words) and the word that executes the release.
 *
 * Every submit writes its frame into a slot of its own: the GPU is told to
 * fetch a new address every time, the way NVIDIA's own pushbuffer library
 * always pushes its methods at a new offset.  The slot's offset comes back
 * so that the caller can read the words out again for the log.
 */
static int
write_frame(gpu_ctx *g, uint64_t sem_va, uint64_t payload, uint64_t *offp)
{
	uint32_t w[FRAME_DWORDS];
	uint64_t off = (uint64_t)(g->pb_slot % PB_SLOTS) * PB_SLOT_BYTES;

	g->pb_slot++;
	w[0] = method_header(0, MTHD_SEM_ADDR_LO, FRAME_DWORDS - 1,
	    MTHD_OP_INC);
	w[1] = (uint32_t)sem_va & 0xfffffffcU;
	w[2] = (uint32_t)(sem_va >> 32);
	w[3] = (uint32_t)payload;
	w[4] = (uint32_t)(payload >> 32);
	w[5] = SEM_RELEASE | SEM_WFI | SEM_PAYLOAD_64;
	if (nvrm_mem_write(g->pb.mem, off, w, sizeof(w)) != NVRM_OK)
		return (NVRM_E_RM);
	*offp = off;
	return (NVRM_OK);
}

/* The value the probe's own semaphore holds, or 0 when it cannot be read. */
static uint64_t
sem_value(gpu_ctx *g)
{
	uint64_t value = 0;

	if (nvrm_mem_read(g->sem.mem, 0, &value, sizeof(value)) != NVRM_OK)
		return (0);
	return (value);
}

/* The part of a push that failed: the frame, the submit or the wait. */
enum { STAGE_NONE, STAGE_FRAME, STAGE_SUBMIT, STAGE_WAIT };

/*
 * Why a submit or a wait failed, in one string: what it waited for (the
 * progress semaphore of the channel and the point it waited for), what it
 * last saw (the value that semaphore holds and the payload the probe's own
 * semaphore holds), where the ring stands (the get and the put offsets and
 * the room that is left), which submission it was, and what the library said.
 *
 * The library's own message is copied out by the caller before any other
 * call: the calls that follow (the status, the diagnostic lines) clear the
 * client's message, and a reason that says nothing is no reason at all.
 */
static void
why_text(char *buf, size_t len, gpu_ctx *g, const char *said, int stage,
    uint64_t point, uint64_t payload, unsigned index)
{
	nvrm_chan_status st = { 0 };
	uint64_t seen, completed = 0;
	uint32_t gp_get = 0, gp_put = 0;
	unsigned room = 0;
	char room_text[48];

	if (stage == STAGE_FRAME) {
		/* nothing was submitted: no point, no ring state to report */
		snprintf(buf, len, "submission %u: the frame could not be "
		    "written (%s)", index, said != NULL && said[0] != '\0' ?
		    said : "the library gave no message");
		return;
	}
	room_text[0] = '\0';
	if (nvrm_chan_status_get(g->ch[0], &st) == NVRM_OK) {
		gp_get = st.gp_get;
		gp_put = st.gp_put;
		completed = st.completed;
	}
	if (nvrm_chan_gp_space(g->ch[0], &room) == NVRM_OK)
		snprintf(room_text, sizeof(room_text),
		    ", %u entries are free", room);
	seen = sem_value(g);
	snprintf(buf, len, "submission %u: the %s failed (%s); the progress "
	    "semaphore 0x%016jx holds %ju, the point waited for is %ju; the "
	    "semaphore 0x%016jx holds 0x%016jx, the payload waited for is "
	    "0x%016jx; gp_get %u gp_put %u%s", index,
	    stage == STAGE_WAIT ? "wait" : "submit",
	    said != NULL && said[0] != '\0' ? said :
	    "the library gave no message", (uintmax_t)g->chan_sem_va,
	    (uintmax_t)completed, (uintmax_t)point, (uintmax_t)g->sem.va,
	    (uintmax_t)seen, (uintmax_t)payload, gp_get, gp_put, room_text);
}

/*
 * What the channel and the pushbuffer say, for the log: the ring's ends, the
 * point the core is at, the value of the semaphore the GPU writes and the
 * words of the pushbuffer the GPU was told to fetch.  A boot that stops on a
 * submit leaves these lines behind, so the next boot says where it stopped.
 */
static void
print_submit(gpu_ctx *g, const char *what, unsigned n, uint64_t va,
    uint64_t off, uint64_t payload)
{
	nvrm_chan_status st = { 0 };
	uint32_t w[FRAME_DWORDS];
	char words[128];
	unsigned room = 0;
	size_t i, at;

	if (g->ch[0] == NULL)
		return;
	if (nvrm_chan_status_get(g->ch[0], &st) != NVRM_OK)
		return;
	words[0] = '\0';
	if (nvrm_mem_read(g->pb.mem, off, w, sizeof(w)) == NVRM_OK) {
		for (i = 0, at = 0; i < FRAME_DWORDS && at < sizeof(words) - 12;
		    i++)
			at += (size_t)snprintf(words + at, sizeof(words) - at,
			    "%s%08x", i == 0 ? "" : " ", w[i]);
	}
	(void)nvrm_chan_gp_space(g->ch[0], &room);
	probe_info("submit", "%s %u: pb 0x%jx + 0x%jx, payload 0x%016jx, "
	    "words %s", what, n, (uintmax_t)va, (uintmax_t)off,
	    (uintmax_t)payload, words);
	probe_info("state", "%s %u: gp_get %u gp_put %u submitted %ju "
	    "completed %ju, %u entries are free, the semaphore holds "
	    "0x%016jx", what, n, st.gp_get, st.gp_put,
	    (uintmax_t)st.submitted, (uintmax_t)st.completed, room,
	    (uintmax_t)sem_value(g));
}

/*
 * The log of a submit: the first few of every step, and every one that
 * failed.  A boot that stops on a submit leaves the lines of the submit it
 * stopped on behind.
 */
static void
log_submit(gpu_ctx *g, const char *what, uint64_t va, uint64_t off,
    uint64_t payload, int failed)
{
	if (g->submits < 3 || failed)
		print_submit(g, what, g->submits, va, off, payload);
}

/* What one push did: what was pushed, and which part of it failed. */
typedef struct push_result {
	int	rc;
	int	stage;		/* the part that failed: STAGE_* */
	uint64_t	point;		/* the point the wait was for */
	nvrm_gp_entry	e;	/* the entry that was pushed */
	uint64_t	off;	/* its offset in the pushbuffer */
	uint64_t	t0;	/* the time just before the submit (0: the
				   frame failed and nothing was submitted) */
} push_result;

/*
 * Write the frame of one release, push it and wait for it: the frame, the
 * submit and the wait each say in the result whether they were the part that
 * failed, and which point the wait was for.
 */
static void
push_release(gpu_ctx *g, uint64_t payload, uint64_t wait_ns, push_result *p)
{
	nvrm_submit_opts o = { .size = sizeof(o), .flags = 0,
	    .timeout_ns = SUBMIT_TIMEOUT_DEFAULT_NS };
	nvrm_submit_result r = { .size = sizeof(r) };

	memset(p, 0, sizeof(*p));
	p->rc = write_frame(g, g->sem.va, payload, &p->off);
	p->e.va = g->pb.va + p->off;
	p->e.dwords = FRAME_DWORDS;
	if (p->rc != NVRM_OK) {
		p->stage = STAGE_FRAME;
		return;
	}
	p->t0 = now_ns();	/* after the frame: the submit and the wait */
	p->rc = nvrm_chan_submit(g->ch[0], &p->e, 1, &o, &r);
	p->stage = p->rc == NVRM_OK ? STAGE_NONE : STAGE_SUBMIT;
	p->point = r.point;
	if (p->rc != NVRM_OK)
		return;
	p->rc = nvrm_chan_wait(g->ch[0], r.point, wait_ns);
	if (p->rc != NVRM_OK)
		p->stage = STAGE_WAIT;
}

/*
 * The reason of a failed push, in one string.  The library's message is
 * copied out first: the diagnostic calls of why_text clear the client's
 * message.
 */
static void
capture_failure(char *buf, size_t len, gpu_ctx *g, const push_result *p,
    uint64_t payload)
{
	char said[DETAIL_LEN];

	snprintf(said, sizeof(said), "%s", nvrm_client_errmsg(g->cl));
	why_text(buf, len, g, said, p->stage, p->point, payload, g->submits);
}
