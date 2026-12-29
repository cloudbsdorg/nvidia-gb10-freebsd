/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_node.h - the device node by direct system calls: what the
 * module answers to the requests of the session and to requests it should
 * refuse.  Included by managed_probe.c; not a file of its own.
 *
 * A step fails when the library depends on the other answer; an answer the
 * library does not depend on is an INFO line.
 */

/* What rmStatus holds before a request.  A request that reaches the module
 * with the right pointer overwrites it. */
#define STATUS_UNWRITTEN	0x5a5a5a5au
/* A request number the module has no request for. */
#define REQ_UNKNOWN		0xfff0u
/* An initialisation flag that is not one. */
#define INIT_FLAG_UNKNOWN	(1ULL << 63)
#define NODE_MAP_BYTES		NVRM_MANAGED_HUGE_PAGE

/* The system calls, as a table: the test puts a scripted node there. */
typedef struct node_calls {
	int	(*open)(const char *path, int flags);
	int	(*close)(int fd);
	int	(*ioctl)(int fd, unsigned long cmd, void *arg);
	void	*(*mmap)(void *addr, size_t len, int prot, int flags, int fd,
		    off_t off);
	int	(*munmap)(void *addr, size_t len);
} node_calls;

static int node_real_open(const char *p, int f) { return (open(p, f)); }
static int node_real_ioctl(int fd, unsigned long c, void *a)
{
	return (ioctl(fd, c, a));
}

static node_calls node_sys = {
	.open = node_real_open, .close = close, .ioctl = node_real_ioctl,
	.mmap = mmap, .munmap = munmap,
};

typedef struct node_ctx {
	int	fd;		/* the primary descriptor, or -1 */
	int	mm_fd;		/* the one bound to the memory map, or -1 */
	void	*map;		/* the mapping, or NULL */
} node_ctx;

/* What came back from one request. */
typedef struct node_answer {
	int		rc;		/* of ioctl(2) */
	int		error;		/* errno, when rc is not 0 */
	uint32_t	status;		/* rmStatus */
	char		text[128];	/* the same, in words */
} node_answer;

static node_answer
node_ask(int fd, unsigned req, void *params, const uint32_t *status)
{
	node_answer a = { 0 };
	char how[64], st[32];

	a.rc = node_sys.ioctl(fd, NVRM_UVM_NATIVE(req), params);
	a.error = a.rc != 0 ? errno : 0;
	a.status = *status;
	if (a.rc != 0)
		snprintf(how, sizeof(how), "ioctl(2) failed, errno %d (%s)",
		    a.error, strerror(a.error));
	else
		snprintf(how, sizeof(how), "ioctl(2) returned 0");
	if (a.status == STATUS_UNWRITTEN)
		snprintf(st, sizeof(st), "rmStatus not written");
	else
		snprintf(st, sizeof(st), "rmStatus %#x", (unsigned)a.status);
	snprintf(a.text, sizeof(a.text), "%s, %s", how, st);
	return (a);
}

static int
answer_accepted(const node_answer *a)
{
	return (a->rc == 0 && a->status == NVRM_UVM_OK);
}

/* Refused: by the system call, or by a status the module wrote. */
static int
answer_refused(const node_answer *a)
{
	return (a->rc != 0 || (a->status != NVRM_UVM_OK &&
	    a->status != STATUS_UNWRITTEN));
}

static node_answer
ask_initialize(int fd, uint64_t flags)
{
	nvrm_uvm_init_params p = { .flags = flags,
	    .rmStatus = STATUS_UNWRITTEN };

	return (node_ask(fd, NVRM_UVM_REQ_INITIALIZE, &p, &p.rmStatus));
}

static node_answer
ask_bind(int fd, int primary)
{
	nvrm_uvm_mm_init_params p = { .uvmFd = primary,
	    .rmStatus = STATUS_UNWRITTEN };

	return (node_ask(fd, NVRM_UVM_REQ_MM_INITIALIZE, &p, &p.rmStatus));
}

/* A request that takes a UUID, with the UUID of no GPU (all zero). */
static node_answer
ask_no_gpu(int fd, unsigned req)
{
	nvrm_uvm_uuid_params p = { .rmStatus = STATUS_UNWRITTEN };

	return (node_ask(fd, req, &p, &p.rmStatus));
}

static int
node_open_one(int *fd, const char *name)
{
	int e;

	*fd = node_sys.open(NVRM_UVM_PATH, O_RDWR | O_CLOEXEC);
	e = errno;
	if (*fd < 0)
		return (probe_line(0, name, "open(2) of %s failed, errno %d "
		    "(%s)", NVRM_UVM_PATH, e, strerror(e)));
	return (1);
}

static int
node_step_node_open(void *v, const char *name)
{
	node_ctx *c = v;

	if (!node_open_one(&c->fd, name))
		return (0);
	return (probe_line(1, name, "%s is open", NVRM_UVM_PATH));
}

/* What a request must get. */
typedef enum node_want { NODE_WANT_REFUSED, NODE_WANT_OK, NODE_TOLD } node_want;

/* The requests on the primary descriptor, by the name of their step. */
static const struct node_request {
	const char	*name;
	const char	*what;
	unsigned	req;
	uint64_t	flags;		/* of an initialisation */
	node_want	want;
} node_requests[] = {
	{ .name = "node_early", .req = NVRM_UVM_REQ_UNREGISTER_GPU,
	  .what = "UVM_UNREGISTER_GPU before UVM_INITIALIZE" },
	{ .name = "node_bad_flags", .req = NVRM_UVM_REQ_INITIALIZE,
	  .flags = INIT_FLAG_UNKNOWN,
	  .what = "UVM_INITIALIZE with an unknown flag" },
	/* a status overwritten with 0: the request word carried the pointer */
	{ .name = "node_initialize", .req = NVRM_UVM_REQ_INITIALIZE,
	  .want = NODE_WANT_OK, .what = "UVM_INITIALIZE" },
	{ .name = "node_initialize_again", .req = NVRM_UVM_REQ_INITIALIZE,
	  .want = NODE_TOLD, .what = "UVM_INITIALIZE a second time" },
	{ .name = "node_no_gpu", .req = NVRM_UVM_REQ_UNREGISTER_GPU,
	  .what = "UVM_UNREGISTER_GPU of a GPU that is not registered" },
	{ .name = "node_unknown_request", .req = REQ_UNKNOWN,
	  .what = "a request that does not exist" },
};

/* The step of a row of node_requests.  Only a refused initialisation ends
 * the sequence: nothing after it could be judged. */
static int
node_step_request(void *v, const char *name)
{
	const node_ctx *c = v;
	const struct node_request *r = node_requests;
	node_answer a;
	int ok;

	while (strcmp(r->name, name) != 0)
		r++;
	a = r->req == NVRM_UVM_REQ_INITIALIZE ?
	    ask_initialize(c->fd, r->flags) : ask_no_gpu(c->fd, r->req);
	if (r->want == NODE_TOLD) {
		probe_info(name, "%s: %s", r->what, a.text);
		return (1);
	}
	ok = r->want == NODE_WANT_OK ? answer_accepted(&a) :
	    answer_refused(&a);
	(void)probe_line(ok, name, "%s: %s", r->what, a.text);
	return (ok || r->want != NODE_WANT_OK);
}

/* The binding of a second descriptor, to one that is not a UVM descriptor
 * first and then to the primary one. */
static int
node_step_node_bind(void *v, const char *name)
{
	node_ctx *c = v;
	node_answer bad, a;

	if (!node_open_one(&c->mm_fd, name))
		return (0);
	bad = ask_bind(c->mm_fd, -1);
	(void)probe_line(answer_refused(&bad), "node_bad_bind",
	    "UVM_MM_INITIALIZE with descriptor -1: %s", bad.text);
	a = ask_bind(c->mm_fd, c->fd);
	return (probe_line(answer_accepted(&a), name, "UVM_MM_INITIALIZE: %s",
	    a.text));
}

/* mmap(2) of the node at addr with an offset, as the library calls it. */
static void *
node_map(const node_ctx *c, void *addr, uintptr_t off, const char *name)
{
	void *p;
	int e;

	p = node_sys.mmap(addr, NODE_MAP_BYTES, PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_FIXED | MAP_EXCL, c->fd, (off_t)off);
	e = errno;
	if (p == MAP_FAILED)
		probe_info(name, "mmap(2) at %p, offset %#jx: errno %d (%s)",
		    addr, (uintmax_t)off, e, strerror(e));
	else
		probe_info(name, "mmap(2) at %p, offset %#jx: mapped at %p",
		    addr, (uintmax_t)off, p);
	return (p);
}

/* No GPU is registered on this descriptor, so the answers are told and not
 * judged; the session's own mapping is judged by its alloc step. */
static int
node_step_node_mmap(void *v, const char *name)
{
	node_ctx *c = v;
	void *addr = free_address(NODE_MAP_BYTES), *p;

	if (addr == NULL)
		return (probe_line(0, name, "no free address"));
	p = node_map(c, addr, (uintptr_t)addr + NODE_MAP_BYTES,
	    "node_mmap_offset");
	if (p != MAP_FAILED)
		(void)node_sys.munmap(p, NODE_MAP_BYTES);
	p = node_map(c, addr, (uintptr_t)addr, name);
	c->map = p == MAP_FAILED ? NULL : p;
	return (1);
}

static int
node_release(int failed, const char *what, char *why, size_t whylen)
{
	int e = errno;

	if (failed)
		snprintf(why, whylen, "%s failed, errno %d (%s)", what, e,
		    strerror(e));
	return (!failed);
}

/* Everything that is held goes, whatever failed before. */
static int
node_step_node_close(void *v, const char *name)
{
	node_ctx *c = v;
	char why[128] = "the mapping and the descriptors are released";
	int ok = 1;

	if (c->map != NULL)
		ok &= node_release(node_sys.munmap(c->map, NODE_MAP_BYTES) != 0,
		    "munmap(2)", why, sizeof(why));
	if (c->mm_fd >= 0)
		ok &= node_release(node_sys.close(c->mm_fd) != 0,
		    "close(2) of the bound descriptor", why, sizeof(why));
	if (c->fd >= 0)
		ok &= node_release(node_sys.close(c->fd) != 0,
		    "close(2) of the primary descriptor", why, sizeof(why));
	return (probe_line(ok, name, "%s", why));
}

#define NODE_REQUEST(step)	{ .name = #step, .run = node_step_request }

static const probe_seq node_seq[] = {
	PROBE_STEP(node, node_open),
	NODE_REQUEST(node_early),
	NODE_REQUEST(node_bad_flags),
	NODE_REQUEST(node_initialize),
	NODE_REQUEST(node_initialize_again),
	PROBE_STEP(node, node_bind),
	NODE_REQUEST(node_no_gpu),
	NODE_REQUEST(node_unknown_request),
	PROBE_STEP(node, node_mmap),
	PROBE_RELEASE(node, node_close),
};

static void
node_run(void)
{
	node_ctx c = { .fd = -1, .mm_fd = -1 };

	seq_run(node_seq, PROBE_NSTEPS(node_seq), &c);
}
