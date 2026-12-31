/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake.c - the fake backend: the test injections, open and close, the
 *   property queries and the operations table.
 */

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_priv.h"

/* Per-run injection for the tests (property reasons override the profile). */
static int inject_fail[NVRM_P_COUNT];
static int inject_tpc_fail_gpc = -1;
static int inject_uuid_fail;
static int inject_str_fail[NVRM_SP_COUNT];
static int inject_has_val[NVRM_P_COUNT];
static uint64_t inject_val[NVRM_P_COUNT];
static int last_fd = -1;
static const uint32_t *inject_classes;
static unsigned inject_nclasses;
static int inject_classes_fail;
unsigned nvrm_fake_inject_monitor_bits;
int nvrm_fake_inject_monitor_on;
uint32_t nvrm_fake_inject_engine = NVRM_ENGINE__COUNT;
static int inject_zcull_fail;
static int inject_atom_fail;
static uint64_t inject_atom_size;
static uint64_t inject_va_granule;

void
nvrm_fake_inject(int prop, int reason)
{
	inject_fail[prop] = reason;
}

void
nvrm_fake_inject_value(int prop, uint64_t value)
{
	inject_has_val[prop] = 1;
	inject_val[prop] = value;
}

void
nvrm_fake_inject_tpc_fail(int gpc)
{
	inject_tpc_fail_gpc = gpc;
}

void
nvrm_fake_inject_uuid_fail(int reason)
{
	inject_uuid_fail = reason;
}

void
nvrm_fake_inject_str_fail(int prop, int reason)
{
	inject_str_fail[prop] = reason;
}

void
nvrm_fake_inject_classes(const uint32_t *list, unsigned n)
{
	inject_classes = list;
	inject_nclasses = n;
}

void
nvrm_fake_inject_classes_fail(int reason)
{
	inject_classes_fail = reason;
}

void
nvrm_fake_inject_monitor(unsigned flags)
{
	nvrm_fake_inject_monitor_bits = flags;
	nvrm_fake_inject_monitor_on = 1;
}

void
nvrm_fake_inject_process_engine(uint32_t engine)
{
	nvrm_fake_inject_engine = engine;
}

void
nvrm_fake_inject_zcull_fail(int reason)
{
	inject_zcull_fail = reason;
}

void
nvrm_fake_inject_atom_size(uint64_t bytes, int reason)
{
	inject_atom_size = bytes;
	inject_atom_fail = reason;
}

/* The granule a fixed reservation is judged by now: the one a test set, else
 * the one of the device. */
uint64_t
nvrm_fake_va_granule_now(uint64_t device_granule)
{
	return (inject_va_granule != 0 ? inject_va_granule : device_granule);
}

/* A granule is a power of two of at least 4 KiB (0 takes the injection
 * back): anything else is refused and nothing changes. */
int
nvrm_fake_inject_va_granule(uint64_t granule)
{
	if (granule != 0 && (granule < 4096 || (granule & (granule - 1)) != 0))
		return (-1);
	inject_va_granule = granule;
	return (0);
}

void
nvrm_fake_inject_clear(void)
{
	inject_va_granule = 0;
	nvrm_fake_inject_monitor_on = 0;
	nvrm_fake_inject_monitor_bits = 0;
	nvrm_fake_inject_engine = NVRM_ENGINE__COUNT;
	inject_classes_fail = 0;
	inject_classes = NULL;
	inject_nclasses = 0;
	inject_zcull_fail = 0;
	inject_atom_fail = 0;
	inject_atom_size = 0;
	memset(inject_fail, 0, sizeof(inject_fail));
	memset(inject_has_val, 0, sizeof(inject_has_val));
	inject_tpc_fail_gpc = -1;
	inject_uuid_fail = 0;
	memset(inject_str_fail, 0, sizeof(inject_str_fail));
}

int
nvrm_fake_fd(void)
{
	return (last_fd);
}

static int
fake_probe(void)
{
	return (0);	/* only ever chosen by name */
}

static int
fake_open(nvrm_backend **bep, char *err, size_t errlen)
{
	nvrm_backend *be;
	const char *env, *p, *q;
	int pfd[2];
	size_t len;
	unsigned i;

	*bep = NULL;
	be = NVRM_CALLOC(1, sizeof(*be));
	if (be == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	env = getenv("NVRM_FAKE_FAIL");
	be->fail = env != NULL ? env : "";
	if (nvrm_fake_fail_check(err, errlen) != NVRM_OK) {
		free(be);
		return (NVRM_E_INVAL);
	}
	nvrm_fake_foreign_read();
	if (nvrm_fake_progress_check(err, errlen) != NVRM_OK) {
		free(be);
		return (NVRM_E_INVAL);
	}
	if (nvrm_fake_fail("open")) {
		snprintf(err, errlen, "fake backend: open failed (injected)");
		free(be);
		nvrm_fake_fail_report();
		return (NVRM_E_OPEN);
	}
	if (nvrm_fake_fail("version")) {
		snprintf(err, errlen, "fake backend: version mismatch "
		    "(injected): module 0.0.0, libnvrm built for %s",
		    NVRM_RM_VERSION);
		free(be);
		return (NVRM_E_VERSION);
	}
	env = getenv("NVRM_FAKE_PROFILE");
	p = env != NULL && env[0] != '\0' ? env : nvrm_fake_profile_default;
	while (*p != '\0') {
		q = strchr(p, ',');
		len = q != NULL ? (size_t)(q - p) : strlen(p);
		for (i = 0; i < nvrm_fake_profile_total; i++)
			if (strlen(nvrm_fake_profiles[i].name) == len &&
			    strncmp(nvrm_fake_profiles[i].name, p, len) == 0)
				break;
		if (i == nvrm_fake_profile_total) {
			char known[NVRM_FAKE_PROFILES_MAX * PROFILE_NAME_MAX];

			nvrm_fake_profile_names(known, sizeof(known));
			snprintf(err, errlen, "fake: unknown profile "
			    "\"%.*s\"; exact names: %s",
			    (int)(len > PROFILE_NAME_ECHO_MAX ? PROFILE_NAME_ECHO_MAX : len), p, known);
			free(be);
			return (NVRM_E_INVAL);
		}
		if (be->nprofiles == NVRM_MAX_GPUS) {
			snprintf(err, errlen, "fake backend: NVRM_FAKE_PROFILE "
			    "lists more than %d GPUs", NVRM_MAX_GPUS);
			free(be);
			return (NVRM_E_INVAL);
		}
		be->sel[be->nprofiles++] = &nvrm_fake_profiles[i];
		p += len;
		if (*p == ',')
			p++;
	}
	if (pipe2(pfd, O_CLOEXEC) != 0) {
		snprintf(err, errlen, "fake backend: pipe2 failed");
		free(be);
		return (NVRM_E_OPEN);
	}
	close(pfd[1]);
	be->fd = pfd[0];
	last_fd = be->fd;
	*bep = be;
	nvrm_fake_fail_opened();
	return (NVRM_OK);
}

static void
fake_close(nvrm_backend *be)
{
	close(be->fd);
	last_fd = -1;
	free(be);
	nvrm_fake_fail_closed();
}

static void
fake_running_version(nvrm_backend *be, nvrm_str *out)
{
	(void)be;
	snprintf(out->value, sizeof(out->value), "%s", NVRM_RM_VERSION);
	out->reason = NVRM_R_NONE;
	out->source = NVRM_S_OS;
}

static void
fake_parsed_version(nvrm_backend *be, nvrm_version *out)
{
	(void)be;
	(void)nvrm_version_parse(NVRM_RM_VERSION, 10, out);
}

static int
fake_list_gpus(nvrm_backend *be, uint32_t *ids, unsigned max, unsigned *n,
    char *err, size_t errlen)
{
	unsigned i;

	if (nvrm_fake_fail("list")) {
		snprintf(err, errlen,
		    "fake backend: listing failed (injected)");
		return (NVRM_E_IO);
	}
	*n = 0;
	if (nvrm_fake_fail("nogpu"))
		return (NVRM_OK);
	for (i = 0; i < be->nprofiles && i < max; i++)
		ids[(*n)++] = ((i + 1) << FAKE_GPU_ID_INDEX_SHIFT) | (uint32_t)(be->sel[i] - nvrm_fake_profiles);
	return (NVRM_OK);
}

static int
fake_gpu_open(nvrm_backend *be, uint32_t id, nvrm_gpu **gpu, char *err,
    size_t errlen)
{
	nvrm_gpu *g;

	if (nvrm_fake_fail("gpu_open")) {
		snprintf(err, errlen, "fake backend: attaching the GPU "
		    "failed (injected)");
		return (NVRM_E_IO);
	}
	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	g->be = be;
	g->id = id;
	g->p = &nvrm_fake_profiles[id & FAKE_GPU_ID_PROFILE_MASK];
	*gpu = g;
	return (NVRM_OK);
}

static void
fake_gpu_close(nvrm_gpu *g)
{
	free(g);
}

/* One real ioctl on the owned descriptor: the Capsicum canary. */
int
nvrm_fake_roundtrip(nvrm_gpu *g)
{
	int n;

	return (ioctl(g->be->fd, FIONREAD,
	    &n) == 0 ? 0 : NVRM_R_OS_CALL_FAILED);
}

static int
fake_gpu_u64(nvrm_gpu *g, enum nvrm_prop p, uint32_t arg, uint64_t *out)
{
	const fake_profile *fp = g->p;

	if (nvrm_fake_roundtrip(g) != 0)
		return (NVRM_R_OS_CALL_FAILED);
	if (inject_fail[p] != 0)
		return (inject_fail[p]);
	if (fp->fail[p] != 0)
		return (fp->fail[p]);
	if (p == NVRM_P_RM_GPU_ID) {
		*out = g->id;
		return (0);
	}
	if (p == NVRM_P_TPC_MASK) {
		if (arg >= NVRM_MAX_GPCS || (int)arg == inject_tpc_fail_gpc)
			return (NVRM_R_RM_FAILED);
		*out = fp->tpc_mask[arg];
		return (0);
	}
	*out = inject_has_val[p] ? inject_val[p] : fp->val[p];
	return (0);
}

static int
fake_gpu_str(nvrm_gpu *g, enum nvrm_sprop p, char *buf, size_t len)
{
	const char *value;

	buf[0] = '\0';
	if (nvrm_fake_roundtrip(g) != 0)
		return (NVRM_R_OS_CALL_FAILED);
	switch (p) {
	case NVRM_SP_UUID:
		value = g->p->uuid;
		break;
	case NVRM_SP_VBIOS:
		value = g->p->vbios;
		break;
	case NVRM_SP_GSP_FIRMWARE:
		value = g->p->gsp_firmware;
		break;
	case NVRM_SP_DEVICE_NAME:
		value = g->p->device_name;
		break;
	default:
		return (NVRM_R_BACKEND_NONE);
	}
	if (p == NVRM_SP_UUID && inject_uuid_fail != 0)
		return (inject_uuid_fail);
	if (inject_str_fail[p] != 0)
		return (inject_str_fail[p]);
	if (g->p->sfail[p] != 0)
		return (g->p->sfail[p]);
	if (value == NULL)
		return (NVRM_R_RM_FAILED);
	snprintf(buf, len, "%s", value);
	return (0);
}

static int
fake_gpu_classes(nvrm_gpu *g, uint32_t *list, unsigned max, unsigned *n)
{
	const uint32_t *cls;
	unsigned i, nc;

	if (nvrm_fake_roundtrip(g) != 0)
		return (NVRM_R_OS_CALL_FAILED);
	if (inject_classes_fail != 0)
		return (inject_classes_fail);
	if (g->p->classes_fail != 0 && inject_classes == NULL)
		return (g->p->classes_fail);
	cls = inject_classes != NULL ? inject_classes : g->p->classes;
	nc = inject_classes != NULL ? inject_nclasses : g->p->nclasses;
	*n = 0;
	for (i = 0; i < nc && i < max; i++)
		list[(*n)++] = cls[i];
	return (0);
}

static int
fake_gpu_zcull(nvrm_gpu *g, nvrm_zcull_info *out)
{
	if (nvrm_fake_roundtrip(g) != 0)
		return (NVRM_R_OS_CALL_FAILED);
	if (inject_zcull_fail != 0)
		return (inject_zcull_fail);
	if (g->p->zcull_fail != 0)
		return (g->p->zcull_fail);
	*out = g->p->zcull;
	return (0);
}

static int
fake_host_atom_size(nvrm_gpu *g, uint64_t *out)
{
	if (inject_atom_fail != 0)
		return (inject_atom_fail);
	if (g->p->atom_fail != 0)
		return (g->p->atom_fail);
	*out = inject_atom_size != 0 ? inject_atom_size : g->p->atom_size;
	return (0);
}

uint64_t
nvrm_fake_gpu_vram_kb(const nvrm_gpu *g)
{
	return (g->p->fail[NVRM_P_VRAM_KB] != 0 ? 0 :
	    g->p->val[NVRM_P_VRAM_KB]);
}

unsigned
nvrm_fake_gpu_va_bits(const nvrm_gpu *g)
{
	return (g->p->va_bits != 0 ? g->p->va_bits : 49);
}

/*
 * What the RM asks of a fixed reservation on a part: the larger of the big
 * page size and the compression page size of its VA space (gpu_vaspace.c
 * gvaspaceApplyDefaultAlignment).  The numbers are simulated, not a
 * measurement of a chip, except where a profile says that a card gave them:
 * the big page size of the Pascal and later GMMU formats (64 KiB,
 * gpu_vaspace.c bigPageSize) and a compression page size of 128 KiB.  A card
 * reports them through NV0080_CTRL_CMD_DMA_ADV_SCHED_GET_VA_CAPS (the library
 * reads it there).  A test may set the granule of a part.
 */
uint64_t
nvrm_fake_gpu_va_big_page(const nvrm_gpu *g)
{
	return (g->p->va_big_page != 0 ? g->p->va_big_page : FAKE_VA_BIG_PAGE);
}

uint64_t
nvrm_fake_gpu_va_granule(const nvrm_gpu *g)
{
	uint64_t big = nvrm_fake_gpu_va_big_page(g);
	uint64_t comp = g->p->va_comp_page != 0 ? g->p->va_comp_page :
	    FAKE_VA_COMP_PAGE;

	return (big > comp ? big : comp);
}

uint64_t
nvrm_fake_gpu_system_bytes(const nvrm_gpu *g)
{
	return (g->p->system_bytes);
}

uint32_t
nvrm_fake_gpu_id(const nvrm_gpu *g)
{
	return (g->id);
}

static int
fake_limit(nvrm_backend *be, int allow_alloc)
{
	static const unsigned long cmds[] = { FIONREAD };

	if (nvrm_fake_fail("limit"))
		return (NVRM_E_CAPSICUM);
	return (nvrm_cap_limit_fd(be->fd, cmds, 1));
}

/* CPD-OFF -- the backend operations table: one entry per operation, the same
 * shape in every backend */
const nvrm_backend_ops nvrm_backend_fake_ops = {
	.name = "fake",
	.score = 0,
	.probe = fake_probe,
	.open = fake_open,
	.close = fake_close,
	.running_version = fake_running_version,
	.driver_version = fake_parsed_version,
	.rm_api_version = fake_parsed_version,
	.list_gpus = fake_list_gpus,
	.gpu_open = fake_gpu_open,
	.gpu_close = fake_gpu_close,
	.gpu_u64 = fake_gpu_u64,
	.gpu_str = fake_gpu_str,
	.gpu_classes = fake_gpu_classes,
	.gpu_zcull = fake_gpu_zcull,
	.host_atom_size = fake_host_atom_size,
	.limit = fake_limit,
	.gpu_monitor = nvrm_fake_gpu_monitor,
	.gpu_memory = nvrm_fake_gpu_memory,
	.gpu_processes = nvrm_fake_gpu_processes,
	.mem = &nvrm_fake_mem_ops,
	.chan = &nvrm_fake_chan_ops,
	.event = &nvrm_fake_event_ops,
};
/* CPD-ON */
