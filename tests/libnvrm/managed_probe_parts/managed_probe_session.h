/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_session.h - the library's managed session on one GPU, by the
 * public calls only.  Included by managed_probe.c; not a file of its own.
 */

#define RANGE_BYTES		(3 * NVRM_MANAGED_HUGE_PAGE / 2)

typedef struct session_ctx {
	nvrm_client	*cl;
	nvrm_managed	*m;
	nvrm_managed	*closed;	/* the handle after the close */
	nvrm_chan	*ch;
	uint64_t	addr;		/* the range's */
	uint64_t	bytes;		/* its mapped length */
} session_ctx;

/* The line of a session call: the code's name and the session's message. */
static int
session_line(const session_ctx *c, int ok, int rc, const char *name,
    const char *what)
{
	return (probe_line(ok, name, "%s: %s%s%s", what,
	    rc == NVRM_OK ? "done" : nvrm_error_id(rc),
	    rc == NVRM_OK ? "" : ": ",
	    rc == NVRM_OK ? "" : nvrm_managed_errmsg(c->m)));
}

/* A call that has to succeed. */
static int
session_did(const session_ctx *c, int rc, const char *name, const char *what)
{
	return (session_line(c, rc == NVRM_OK, rc, name, what));
}

static int
session_step_open(void *v, const char *name)
{
	session_ctx *c = v;
	nvrm_managed_params p = { 0 };
	char err[NVRM_MANAGED_ERRLEN] = "";
	int rc = nvrm_managed_open(c->cl, &p, &c->m, err, sizeof(err));

	if (rc != NVRM_OK)
		c->m = NULL;
	return (probe_line(rc == NVRM_OK, name, "%s%s%s",
	    rc == NVRM_OK ? "opened, initialized and bound" :
	    nvrm_error_id(rc), rc == NVRM_OK ? "" : ": ", err));
}

/* Add the client's GPU, with its channel when there is one. */
static int
session_add(const session_ctx *c, const char *name, const char *what)
{
	nvrm_managed_gpu_params p = { .chan = c->ch };

	return (session_did(c, nvrm_managed_gpu_add(c->m, c->cl, &p), name,
	    what));
}

/* The client has no channel, so no subdevice of its own. */
static int
session_step_gpu_add(void *v, const char *name)
{
	return (session_add(v, name,
	    "the GPU of a client without a channel"));
}

static int
session_step_gpu_remove(void *v, const char *name)
{
	session_ctx *c = v;

	return (session_did(c, nvrm_managed_gpu_remove(c->m, c->cl), name,
	    "remove the GPU"));
}

static int
session_step_chan_create(void *v, const char *name)
{
	session_ctx *c = v;
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE };
	int rc = nvrm_chan_create(c->cl, &p, &c->ch);

	if (rc != NVRM_OK)
		c->ch = NULL;
	return (probe_line(rc == NVRM_OK, name, "a compute channel: %s",
	    rc == NVRM_OK ? "created" : nvrm_client_errmsg(c->cl)));
}

/* The channel holds the client's subdevice: the UUID is asked of that one. */
static int
session_step_gpu_add_with_channel(void *v, const char *name)
{
	return (session_add(v, name,
	    "the GPU of a client with a channel, and the channel"));
}

static int
session_step_chan_unregister(void *v, const char *name)
{
	session_ctx *c = v;

	return (session_did(c, nvrm_managed_chan_unregister(c->m, c->ch),
	    name, "unregister the channel"));
}

static int
session_step_chan_register(void *v, const char *name)
{
	session_ctx *c = v;

	return (session_did(c, nvrm_managed_chan_register(c->m, c->ch), name,
	    "register the channel"));
}

static int
session_step_alloc(void *v, const char *name)
{
	session_ctx *c = v;
	nvrm_managed_alloc_params p = { .bytes = RANGE_BYTES };
	nvrm_managed_range_info r = { 0 };
	int rc = nvrm_managed_alloc(c->m, &p, &r);

	if (rc != NVRM_OK)
		return (session_line(c, 0, rc, name, "map a range"));
	c->addr = r.addr;
	c->bytes = r.length;
	return (probe_line(r.addr != 0 && r.length >= RANGE_BYTES, name,
	    "%ju bytes mapped at %#jx, offset = address", (uintmax_t)r.length,
	    (uintmax_t)r.addr));
}

/* The session's own account of what is registered and mapped. */
static int
session_step_account(void *v, const char *name)
{
	session_ctx *c = v;
	nvrm_managed_range_info r = { 0 };
	nvrm_managed_info i = { 0 };
	int rc = nvrm_managed_range_get(c->m, c->addr + c->bytes - 1, &r);

	if (rc == NVRM_OK)
		rc = nvrm_managed_info_get(c->m, &i);
	if (rc != NVRM_OK)
		return (session_line(c, 0, rc, name, "ask for the range"));
	return (probe_line(r.addr == c->addr && i.gpus == 1 &&
	    i.channels == 1 && i.ranges == 1, name, "the last byte is in the "
	    "range at %#jx; %u GPU(s), %u channel(s), %u range(s)",
	    (uintmax_t)r.addr, i.gpus, i.channels, i.ranges));
}

static int
session_step_free(void *v, const char *name)
{
	session_ctx *c = v;

	return (session_did(c, nvrm_managed_free(c->m, c->addr), name,
	    "free the range"));
}

static int
session_step_free_again(void *v, const char *name)
{
	session_ctx *c = v;
	int rc = nvrm_managed_free(c->m, c->addr);

	(void)session_line(c, rc == NVRM_E_INVAL, rc, name,
	    "free the range a second time");
	return (1);
}

/* The address of the freed range, taken by a mapping of the probe's own: the
 * session must refuse it and leave that mapping as it is. */
static int
session_step_alloc_taken(void *v, const char *name)
{
	session_ctx *c = v;
	nvrm_managed_alloc_params p = { .bytes = RANGE_BYTES,
	    .fixed = c->addr };
	nvrm_managed_range_info r = { 0 };
	unsigned char *own;
	int rc, kept;

	own = mmap((void *)(uintptr_t)c->addr, c->bytes,
	    PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);
	if (own == MAP_FAILED) {
		(void)probe_line(0, name, "the freed address %#jx is still "
		    "mapped", (uintmax_t)c->addr);
		return (1);
	}
	own[0] = 1;
	rc = nvrm_managed_alloc(c->m, &p, &r);
	kept = rc != NVRM_OK && own[0] == 1;
	(void)session_line(c, rc == NVRM_E_BUSY && kept, rc, name,
	    "map a range at an address that is taken");
	if (rc != NVRM_OK)
		(void)munmap(own, c->bytes);
	return (1);
}

/* A session whose channel did not drain is still open: the handle is kept, and
 * cleanup can retry once the channel drains. */
static int
session_step_close(void *v, const char *name)
{
	session_ctx *c = v;
	char err[NVRM_MANAGED_ERRLEN] = "";
	int rc;

	if (c->m == NULL)
		return (probe_line(0, name, "not reached"));
	rc = nvrm_managed_close(c->m, err, sizeof(err));
	if (rc != NVRM_E_BUSY) {
		c->closed = c->m;
		c->m = NULL;
	}
	return (probe_line(rc == NVRM_OK, name, "%s%s%s", rc == NVRM_OK ?
	    "closed" : nvrm_error_id(rc), rc == NVRM_OK ? "" : ": ", err));
}

static int
session_step_close_again(void *v, const char *name)
{
	session_ctx *c = v;
	char err[NVRM_MANAGED_ERRLEN] = "";
	int rc = nvrm_managed_close(c->closed, err, sizeof(err));

	return (probe_line(rc == NVRM_E_INVAL && err[0] != '\0', name,
	    "close a second time: %s: %s", nvrm_error_id(rc), err));
}

static int
session_step_cleanup(void *v, const char *name)
{
	session_ctx *c = v;

	int ok = c->m == NULL || session_step_close(c, name);

	if (c->m != NULL)
		return (0);
	if (c->ch != NULL) {
		nvrm_chan_destroy(c->ch);
		c->ch = NULL;
	}
	return (probe_cleanup_line(c->cl) && ok);
}

static const probe_seq session_seq[] = {
	PROBE_STEP(session, open),
	PROBE_STEP(session, gpu_add),
	PROBE_STEP(session, gpu_remove),
	PROBE_STEP(session, chan_create),
	PROBE_STEP(session, gpu_add_with_channel),
	PROBE_STEP(session, chan_unregister),
	PROBE_STEP(session, chan_register),
	PROBE_STEP(session, alloc),
	PROBE_STEP(session, account),
	PROBE_STEP(session, free),
	PROBE_STEP(session, free_again),
	PROBE_STEP(session, alloc_taken),
	PROBE_RELEASE(session, close),
	PROBE_STEP(session, close_again),
	PROBE_RELEASE(session, cleanup),
};

static void
session_run(nvrm_device *dev, probe_gpu *rec)
{
	session_ctx c = { 0 };

	c.cl = probe_client(dev, rec);
	if (c.cl == NULL)
		return;
	seq_run(session_seq, PROBE_NSTEPS(session_seq), &c);
	nvrm_client_close(c.cl);
}
