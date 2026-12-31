/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_probe_copy.h - the copy channel steps of chan_probe (chan_probe --copy):
 * a channel that has the copy engine only, the class bound by SET_OBJECT, then
 * copies of 4 KiB, 1 MiB and 64 MiB + 5 bytes from system memory to system memory
 * and, where the GPU has video memory, to it and back, every byte compared;
 * the zero-length launch with REMAP as NVK sends it (word 0x586) and the
 * launch word of basalt's copies (0x385).  The first failed step ends the probe
 * and the error of the channel is read back.  Included by chan_probe.c.
 */
#define COPY_SUBCH		4U
#define COPY_SET_OBJECT		0x000U
#define COPY_SEM_A		0x240U
#define COPY_OFFSET_IN_UPPER	0x400U
#define COPY_PITCH_IN		0x410U
#define COPY_LAUNCH_DMA		0x300U
#define COPY_LAUNCH_BASALT	0x385U	/* pipelined, flush, pitch both, multi line */
#define COPY_LAUNCH_REMAP	0x586U	/* non pipelined, flush, pitch both, remap */
#define COPY_SEM_ONE_WORD	(1U << 3)
#define COPY_SEM_PAYLOAD	0x600d0001U
#define COPY_SLOT_BYTES		128U
#define COPY_KIB		1024ULL
#define COPY_PAGE		4096ULL
/* Video memory is made in pages of 2 MiB: its size is rounded up to one and
 * its address range is aligned to one. */
#define COPY_VRAM_PAGE		(2ULL * 1024 * COPY_KIB)
#define COPY_SIZE_SMALL		(4U * COPY_KIB)
#define COPY_SIZE_MEDIUM	(1024U * COPY_KIB)
#define COPY_SIZE_LARGE		(64ULL * 1024 * COPY_KIB + 5)
/* The largest copy: BOOT_COPY_LARGE bytes, 64 MiB + 5 unless set. */
static uint64_t copy_large = COPY_SIZE_LARGE;
#define COPY_BUF_BYTES		((copy_large + COPY_PAGE) & ~(COPY_PAGE - 1))
#define COPY_PATTERN_MUL	0x9e3779b1U

typedef struct copy_ctx {
	gpu_ctx	*g;
	nvrm_chan	*ch;
	uint32_t	cls;	/* the class granted on the copy subchannel */
	int	bound;
	probe_mem	src, dst, vram, back, sem;
	uint64_t	size;	/* the bytes of src and dst */
} copy_ctx;

/* The word i of the pattern: a different byte at every place. */
static uint8_t
pattern_byte(uint64_t i)
{
	return ((uint8_t)((i * COPY_PATTERN_MUL) >> 24) ^ (uint8_t)i);
}

/* An object of the given kind: its GPU and, when it can, its CPU mapping.
 * Video memory is reserved in whole pages of 2 MiB, aligned to one; step names
 * the step that was refused. */
static int
copy_mem(nvrm_client *cl, probe_mem *m, uint64_t bytes, uint32_t kind,
    const char **step)
{
	uint64_t align = 0;
	int rc;

	if (kind == NVRM_MEM_VRAM) {
		align = COPY_VRAM_PAGE;
		bytes = (bytes + COPY_VRAM_PAGE - 1) & ~(COPY_VRAM_PAGE - 1);
	}
	rc = mem_setup_aligned(cl, m, bytes, kind, 0, align, step);
	if (rc != NVRM_OK)
		return (rc);
	/* video memory may have no CPU view: the probe reads it back through a copy */
	(void)nvrm_mem_map_cpu(m->mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &m->cpu);
	return (NVRM_OK);
}

/* Write words into the pushbuffer slot and push them, wait for them. */
static int
copy_push(copy_ctx *c, const uint32_t *w, unsigned n, char *why, size_t len)
{
	nvrm_submit_opts o = { .size = sizeof(o), .flags = 0,
	    .timeout_ns = SUBMIT_TIMEOUT_DEFAULT_NS };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e = { 0, 0, 0 };
	uint64_t off = (uint64_t)(c->g->pb_slot++ % (FRAME_BYTES / COPY_SLOT_BYTES)) *
	    COPY_SLOT_BYTES;
	int rc;

	if (nvrm_mem_write(c->g->pb.mem, off, w, (size_t)n * sizeof(*w)) != NVRM_OK) {
		snprintf(why, len, "the pushbuffer could not be written: %s",
		    nvrm_client_errmsg(c->g->cl));
		return (NVRM_E_RM);
	}
	e.va = c->g->pb.va + off;
	e.dwords = n;
	rc = nvrm_chan_submit(c->ch, &e, 1, &o, &r);
	if (rc == NVRM_OK)
		rc = nvrm_chan_wait(c->ch, r.point, wait_ns);
	if (rc != NVRM_OK) {
		nvrm_chan_status st = { 0 };
		char said[DETAIL_LEN];

		snprintf(said, sizeof(said), "%s", nvrm_client_errmsg(c->g->cl));
		snprintf(why, len, "%s (%s): %s; the error notifier reads: %s",
		    nvrm_strerror(rc), rc == NVRM_E_TIMEOUT ? "no answer" : "refused",
		    said, chan_status_text(c->ch, &st));
	}
	return (rc);
}

/* One copy: the VAs it reads and writes, the length, the launch word and, when
 * sem_va is not 0, the semaphore it releases with the payload. */
typedef struct copy_req {
	uint64_t	in, out;
	uint32_t	bytes, launch;
	uint64_t	sem_va;
	uint32_t	payload;
} copy_req;

/* The words of one copy: the offsets, the pitches, the length, the launch. */
static unsigned
copy_words(uint32_t *w, int bind, uint32_t cls, const copy_req *r)
{
	unsigned n = 0;

	if (bind) {
		w[n++] = method_header(COPY_SUBCH, COPY_SET_OBJECT, 1, MTHD_OP_INC);
		w[n++] = cls & 0xffffU;
	}
	if (r->sem_va != 0) {
		w[n++] = method_header(COPY_SUBCH, COPY_SEM_A, 3, MTHD_OP_INC);
		w[n++] = (uint32_t)(r->sem_va >> 32) & 0xffU;
		w[n++] = (uint32_t)r->sem_va;
		w[n++] = r->payload;
	}
	w[n++] = method_header(COPY_SUBCH, COPY_OFFSET_IN_UPPER, 4, MTHD_OP_INC);
	w[n++] = (uint32_t)(r->in >> 32);
	w[n++] = (uint32_t)r->in;
	w[n++] = (uint32_t)(r->out >> 32);
	w[n++] = (uint32_t)r->out;
	w[n++] = method_header(COPY_SUBCH, COPY_PITCH_IN, 4, MTHD_OP_INC);
	w[n++] = r->bytes;
	w[n++] = r->bytes;
	w[n++] = r->bytes;
	w[n++] = 1;
	w[n++] = method_header(COPY_SUBCH, COPY_LAUNCH_DMA, 1, MTHD_OP_INC);
	w[n++] = r->launch | (r->sem_va != 0 ? COPY_SEM_ONE_WORD : 0);
	return (n);
}

/* One copy of bytes from a to b (the VAs); the bind goes with the first push. */
static int
copy_once(copy_ctx *c, const copy_req *r, char *why, size_t len)
{
	uint32_t w[24];
	unsigned n = copy_words(w, !c->bound, c->cls, r);
	int rc = copy_push(c, w, n, why, len);

	if (rc == NVRM_OK)
		c->bound = 1;
	return (rc);
}

/* A plain copy of bytes with basalt's launch word and no semaphore. */
static int
copy_plain(copy_ctx *c, uint64_t from, uint64_t to, uint64_t bytes, char *why,
    size_t len)
{
	copy_req r = { .in = from, .out = to, .bytes = (uint32_t)bytes,
	    .launch = COPY_LAUNCH_BASALT };

	return (copy_once(c, &r, why, len));
}

/* Fill the first bytes of an object with the pattern, through the CPU view. */
static int
fill_pattern(probe_mem *m, uint64_t bytes)
{
	uint8_t *p = m->cpu;
	uint64_t i;

	if (p == NULL)
		return (NVRM_E_NOTSUP);
	for (i = 0; i < bytes; i++)
		p[i] = pattern_byte(i);
	return (NVRM_OK);
}

/* Compare bytes of an object with the pattern; the first difference says where. */
static int
check_pattern(const probe_mem *m, uint64_t bytes, char *why, size_t len)
{
	const uint8_t *p = m->cpu;
	uint64_t i;

	if (p == NULL) {
		snprintf(why, len, "the object has no CPU view");
		return (0);
	}
	for (i = 0; i < bytes; i++)
		if (p[i] != pattern_byte(i)) {
			snprintf(why, len, "byte %ju is 0x%02x, 0x%02x was copied",
			    (uintmax_t)i, p[i], pattern_byte(i));
			return (0);
		}
	return (1);
}

/* a: the channel of the copy engine alone. */
static int
copy_create(copy_ctx *c)
{
	nvrm_chan_params p = { 0, NVRM_ENG_COPY, 0, 0 };
	nvrm_chan_info info = { 0 };
	char said[DETAIL_LEN];
	int rc = nvrm_chan_create(c->g->cl, &p, &c->ch);

	snprintf(said, sizeof(said), "%s", rc == NVRM_OK ? "" :
	    nvrm_client_errmsg(c->g->cl));
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-create", "the RM refused a channel "
		    "of the copy engine alone: %s (%s)", nvrm_strerror(rc), said));
	c->g->ch[c->g->nch++] = c->ch;
	info.size = sizeof(info);
	rc = nvrm_chan_info_get(c->ch, &info);
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-create", "the channel info: %s",
		    nvrm_strerror(rc)));
	c->cls = info.subch_class[COPY_SUBCH];
	probe_info("copy-create", "cls_gpfifo %u, runlist %u, engines 0x%x, "
	    "copy class 0x%x on subchannel %u", info.cls_gpfifo, info.runlist,
	    info.engines, c->cls, COPY_SUBCH);
	return (probe_line(c->cls != 0, "copy-create", "a channel with the copy "
	    "engine only: class 0x%x granted on subchannel %u", c->cls,
	    COPY_SUBCH));
}

/* The three sizes, system memory to system memory. */
static int
copy_sysmem(copy_ctx *c)
{
	const uint64_t sizes[] = { COPY_SIZE_SMALL, COPY_SIZE_MEDIUM, copy_large };
	char why[DETAIL_LEN] = "";
	unsigned i;
	int rc;

	rc = copy_mem(c->g->cl, &c->src, COPY_BUF_BYTES, NVRM_MEM_SYSMEM, NULL);
	if (rc == NVRM_OK)
		rc = copy_mem(c->g->cl, &c->dst, COPY_BUF_BYTES, NVRM_MEM_SYSMEM, NULL);
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-sysmem", "the buffers: %s (%s)",
		    nvrm_strerror(rc), nvrm_client_errmsg(c->g->cl)));
	c->size = copy_large;
	if (fill_pattern(&c->src, c->size) != NVRM_OK)
		return (probe_line(0, "copy-sysmem", "no CPU view of the source"));
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		memset(c->dst.cpu, 0, sizes[i]);
		rc = copy_plain(c, c->src.va, c->dst.va, sizes[i], why, sizeof(why));
		if (rc != NVRM_OK)
			return (probe_line(0, "copy-sysmem", "%ju bytes: %s",
			    (uintmax_t)sizes[i], why));
		if (!check_pattern(&c->dst, sizes[i], why, sizeof(why)))
			return (probe_line(0, "copy-sysmem", "%ju bytes: %s",
			    (uintmax_t)sizes[i], why));
	}
	return (probe_line(1, "copy-sysmem", "4096, 1048576 and %ju bytes "
	    "copied sysmem to sysmem, every byte equal", (uintmax_t)copy_large));
}

/* Video memory, where the GPU has it: out and back through system memory. */
static int
copy_vidmem(copy_ctx *c)
{
	const uint64_t sizes[] = { COPY_SIZE_SMALL, COPY_SIZE_MEDIUM, copy_large };
	const char *step = "";
	char why[DETAIL_LEN] = "";
	unsigned i;
	int rc;

	rc = copy_mem(c->g->cl, &c->vram, COPY_BUF_BYTES, NVRM_MEM_VRAM, &step);
	if (rc == NVRM_OK)
		rc = copy_mem(c->g->cl, &c->back, COPY_BUF_BYTES,
		    NVRM_MEM_SYSMEM, &step);
	if (rc != NVRM_OK) {
		probe_info("copy-vidmem", "no video memory object (%s): %s: not run",
		    step, nvrm_strerror(rc));
		return (1);
	}
	if ((c->vram.va & (COPY_VRAM_PAGE - 1)) != 0)
		return (probe_line(0, "copy-vidmem", "the video memory object "
		    "is at %#jx, not aligned to %ju bytes", (uintmax_t)c->vram.va,
		    (uintmax_t)COPY_VRAM_PAGE));
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		memset(c->back.cpu, 0, sizes[i]);
		rc = copy_plain(c, c->src.va, c->vram.va, sizes[i], why, sizeof(why));
		if (rc == NVRM_OK)
			rc = copy_plain(c, c->vram.va, c->back.va, sizes[i], why, sizeof(why));
		if (rc != NVRM_OK)
			return (probe_line(0, "copy-vidmem", "%ju bytes: %s",
			    (uintmax_t)sizes[i], why));
		if (!check_pattern(&c->back, sizes[i], why, sizeof(why)))
			return (probe_line(0, "copy-vidmem", "%ju bytes out and "
			    "back: %s", (uintmax_t)sizes[i], why));
	}
	return (probe_line(1, "copy-vidmem", "4096, 1048576 and %ju bytes "
	    "sysmem to vidmem and back, every byte equal", (uintmax_t)copy_large));
}

/* The launch words: NVK's zero-length REMAP with its semaphore, then basalt's. */
static int
copy_launch(copy_ctx *c)
{
	char why[DETAIL_LEN] = "";
	uint32_t word = 0;
	int rc;

	rc = copy_mem(c->g->cl, &c->sem, COPY_PAGE, NVRM_MEM_SYSMEM, NULL);
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-launch", "the semaphore object: %s",
		    nvrm_strerror(rc)));
	memset(c->sem.cpu, 0, COPY_PAGE);
	rc = copy_once(c, &(copy_req){
	    c->src.va, c->dst.va, 0, COPY_LAUNCH_REMAP, 0, 0 }, why, sizeof(why));
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-launch", "zero length, word 0x%x: %s",
		    COPY_LAUNCH_REMAP, why));
	rc = copy_once(c, &(copy_req){
	    c->src.va, c->dst.va, 0, COPY_LAUNCH_REMAP, c->sem.va, COPY_SEM_PAYLOAD }, why, sizeof(why));
	if (rc != NVRM_OK)
		return (probe_line(0, "copy-launch", "zero length with a "
		    "semaphore, word 0x%x: %s", COPY_LAUNCH_REMAP | COPY_SEM_ONE_WORD,
		    why));
	(void)nvrm_mem_read(c->sem.mem, 0, &word, sizeof(word));
	if (word != COPY_SEM_PAYLOAD)
		return (probe_line(0, "copy-launch", "the semaphore holds 0x%08x, "
		    "0x%08x was released", word, COPY_SEM_PAYLOAD));
	memset(c->dst.cpu, 0, COPY_SIZE_SMALL);
	rc = copy_plain(c, c->src.va, c->dst.va, COPY_SIZE_SMALL, why, sizeof(why));
	if (rc != NVRM_OK || !check_pattern(&c->dst, COPY_SIZE_SMALL,
	    why + strlen(why), sizeof(why) - strlen(why)))
		return (probe_line(0, "copy-launch", "word 0x%x: %s",
		    COPY_LAUNCH_BASALT, why));
	return (probe_line(1, "copy-launch", "word 0x%x of zero length with "
	    "its semaphore released 0x%08x, word 0x%x copied 4096 bytes",
	    COPY_LAUNCH_REMAP, COPY_SEM_PAYLOAD, COPY_LAUNCH_BASALT));
}

static const char *const copy_step_names[] = {
	"copy-create", "copy-sysmem", "copy-vidmem", "copy-launch", "cleanup"
};

#define COPY_NOT_REACHED(from, cleanup_too)			\
	probe_not_reached(copy_step_names, sizeof(copy_step_names) / \
	    sizeof(copy_step_names[0]), (from), (cleanup_too))

/* The whole copy probe of one GPU. */
static void
run_gpu_copy(nvrm_device *dev, void *vrec)
{
	gpu_rec *rec = vrec;
	gpu_ctx g;
	copy_ctx c;

	memset(&g, 0, sizeof(g));
	memset(&c, 0, sizeof(c));
	c.g = &g;
	copy_large = env_u64("BOOT_COPY_LARGE", COPY_SIZE_LARGE);
	g.cl = probe_client(dev, (probe_gpu *)rec);
	if (g.cl == NULL) {
		COPY_NOT_REACHED("copy-create", 1);
		return;
	}
	if (mem_setup(g.cl, &g.pb, FRAME_BYTES, NVRM_MAP_READ_ONLY) != NVRM_OK) {
		probe_line(0, "copy-create", "the pushbuffer: %s",
		    nvrm_client_errmsg(g.cl));
		COPY_NOT_REACHED("copy-create", 0);
		goto out;
	}
	if (!copy_create(&c)) {
		COPY_NOT_REACHED("copy-sysmem", 0);
		goto out;
	}
	if (!copy_sysmem(&c)) {
		COPY_NOT_REACHED("copy-vidmem", 0);
		goto out;
	}
	if (!copy_vidmem(&c)) {
		COPY_NOT_REACHED("copy-launch", 0);
		goto out;
	}
	if (!copy_launch(&c))
		COPY_NOT_REACHED("cleanup", 0);
out:
	mem_release(g.cl, &c.src);
	mem_release(g.cl, &c.dst);
	mem_release(g.cl, &c.vram);
	mem_release(g.cl, &c.back);
	mem_release(g.cl, &c.sem);
	(void)step_cleanup(&g);
	nvrm_client_close(g.cl);
}
