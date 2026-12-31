/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * va_probe.c - the VA reservations of a CUDA context and of a module load,
 * and variants of them, for a test boot.  The RM refuses a fixed reservation
 * whose address is not a multiple of its alignment (the larger of the big
 * page size and the compression page size) or whose size, raised to a
 * multiple of the big page size, is not in free space; it answers
 * NV_ERR_INSUFFICIENT_RESOURCES (0x1a) whatever the cause.  This program
 * asks the same questions in different shapes and prints what each one
 * got, so that one boot says which shape the RM takes.
 *
 * Every set starts with a client of its own (so one refusal cannot change
 * another set) and is a list of steps:
 *   reserve   a reservation of bytes, aligned to align, below 2^limit_bits
 *             (0: no limit), served from the low window of the client when
 *             it has a limit of 2^40 or less
 *   channel   a compute channel (its ring is a reservation below 2^40)
 *   queue     the compute queue of a context (nvrm_compute_open)
 *   kernel    a kernel of the queue (the code is a reservation below 2^49)
 *
 * Output: one line per step, "PASS gpu N (...) set/step: detail" or
 * "FAIL ...": the detail has the address the step got, or the reason of the
 * refusal with the RM status.  A FAIL line of a variant is data, not a
 * defect: the exit status is the number of FAIL lines of the set named
 * "context" (the reservations of a CUDA context and a module load), capped
 * at 100; 101 when nothing could be enumerated.
 */
#include <sys/types.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>

#define KiB	1024ULL
#define MiB	(1024ULL * KiB)
#define NARROW_BITS	40	/* a QMD address and a GP entry hold 40 bits */
#define CODE_BITS	49	/* a program address holds 49 bits */
#define AREA_BYTES	(40 * KiB)	/* the launch area of a compute queue */
#define CODE_BYTES	128
#define CONTEXT_SET	"context"
#define RC_NO_GPU	101
#define RC_MAX_FAILS	100

enum kind { RESERVE, CHANNEL, QUEUE, KERNEL };

struct step {
	enum kind	kind;
	uint64_t	bytes, align;
	unsigned	limit_bits;
	const char	*name;
};

struct set {
	const char	*name;
	struct step	steps[6];
};

static const struct set sets[] = {
	{ CONTEXT_SET, { { QUEUE, 0, 0, 0, "queue" },
	    { KERNEL, 0, 0, 0, "kernel" } } },
	{ "area-then-ring", { { RESERVE, AREA_BYTES, 0, NARROW_BITS, "area" },
	    { CHANNEL, 0, 0, 0, "ring" } } },
	{ "ring-then-area", { { CHANNEL, 0, 0, 0, "ring" },
	    { RESERVE, AREA_BYTES, 0, NARROW_BITS, "area" } } },
	{ "area-no-limit-then-ring", { { RESERVE, AREA_BYTES, 0, 0, "area" },
	    { CHANNEL, 0, 0, 0, "ring" } } },
	{ "area-64k-then-ring", { { RESERVE, 64 * KiB, 64 * KiB, NARROW_BITS,
	    "area" }, { CHANNEL, 0, 0, 0, "ring" } } },
	{ "area-128k-then-ring", { { RESERVE, 128 * KiB, 128 * KiB,
	    NARROW_BITS, "area" }, { CHANNEL, 0, 0, 0, "ring" } } },
	{ "area-2m-then-ring", { { RESERVE, 2 * MiB, 2 * MiB, NARROW_BITS,
	    "area" }, { CHANNEL, 0, 0, 0, "ring" } } },
	{ "two-areas", { { RESERVE, AREA_BYTES, 0, NARROW_BITS, "first" },
	    { RESERVE, AREA_BYTES, 0, NARROW_BITS, "second" } } },
	{ "code-limit", { { RESERVE, 4 * KiB, 0, CODE_BITS, "code" },
	    { RESERVE, 4 * KiB, 0, 0, "plain" } } },
};

static int fails_context;
static int fails_all;
static char gpu_name[64];

static void
report(const char *set, const char *name, int rc, const char *detail)
{
	printf("%s %s %s/%s: %s\n", rc == NVRM_OK ? "PASS" : "FAIL", gpu_name,
	    set, name, detail);
	if (rc != NVRM_OK) {
		fails_all++;
		if (strcmp(set, CONTEXT_SET) == 0)
			fails_context++;
	}
}

static int
do_reserve(nvrm_client *cl, const struct step *s, char *out, size_t n)
{
	nvrm_va_params vp = { .size = sizeof(vp), .bytes = s->bytes,
	    .alignment = s->align };
	uint64_t va = 0;
	int rc;

	if (s->limit_bits != 0)
		vp.limit = 1ULL << s->limit_bits;
	rc = nvrm_va_reserve(cl, &vp, &va);
	if (rc == NVRM_OK)
		snprintf(out, n, "bytes 0x%jx align 0x%jx limit 2^%u at 0x%jx",
		    (uintmax_t)s->bytes, (uintmax_t)s->align, s->limit_bits,
		    (uintmax_t)va);
	else
		snprintf(out, n, "bytes 0x%jx align 0x%jx limit 2^%u: %s",
		    (uintmax_t)s->bytes, (uintmax_t)s->align, s->limit_bits,
		    nvrm_client_errmsg(cl));
	return (rc);
}

static int
do_channel(nvrm_client *cl, nvrm_chan **chp, char *out, size_t n)
{
	nvrm_chan_params cp = { .size = sizeof(cp), .engines = NVRM_ENG_COMPUTE };
	int rc;

	rc = nvrm_chan_create(cl, &cp, chp);
	snprintf(out, n, "%s", rc == NVRM_OK ? "a compute channel was made" :
	    nvrm_client_errmsg(cl));
	return (rc);
}

static int
do_queue(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **qp, char *out,
    size_t n)
{
	int rc = nvrm_compute_open(cl, dev, qp);

	snprintf(out, n, "%s", rc == NVRM_OK ? "the compute queue opened" :
	    nvrm_client_errmsg(cl));
	return (rc);
}

static int
do_kernel(nvrm_compute *q, char *out, size_t n)
{
	static const uint8_t code[CODE_BYTES];
	nvrm_compute_kernel_params kp = { .size = sizeof(kp), .name = "k",
	    .code = code, .code_bytes = sizeof(code), .gprs = 8 };
	nvrm_compute_kernel *k = NULL;
	int rc;

	if (q == NULL) {
		snprintf(out, n, "no queue to make a kernel on");
		return (NVRM_E_INVAL);
	}
	rc = nvrm_compute_kernel_create(q, &kp, &k);
	if (rc == NVRM_OK) {
		snprintf(out, n, "a kernel of %u bytes of code was made",
		    (unsigned)sizeof(code));
		(void)nvrm_compute_kernel_destroy(k);
	} else
		snprintf(out, n, "%s", nvrm_compute_errmsg(q));
	return (rc);
}

static void
run_set(const nvrm_device *dev, const struct set *set)
{
	nvrm_open_opts o = { 0, NVRM_OPEN_ALLOW_MAP, 4, 4 };
	nvrm_client *cl = NULL;
	nvrm_compute *q = NULL;
	nvrm_chan *ch = NULL;
	char err[200], out[300];
	unsigned i;
	int rc;

	rc = nvrm_client_open(dev, &o, &cl, err, sizeof(err));
	if (rc != NVRM_OK) {
		report(set->name, "client_open", rc, err);
		return;
	}
	for (i = 0; i < sizeof(set->steps) / sizeof(set->steps[0]) &&
	    set->steps[i].name != NULL; i++) {
		const struct step *s = &set->steps[i];

		switch (s->kind) {
		case RESERVE:
			rc = do_reserve(cl, s, out, sizeof(out));
			break;
		case CHANNEL:
			rc = do_channel(cl, &ch, out, sizeof(out));
			break;
		case QUEUE:
			rc = do_queue(cl, dev, &q, out, sizeof(out));
			break;
		default:
			rc = do_kernel(q, out, sizeof(out));
			break;
		}
		report(set->name, s->name, rc, out);
	}
	/* a channel stays live until the set is over: later steps see its ring */
	if (ch != NULL)
		(void)nvrm_chan_destroy(ch);
	if (q != NULL)
		(void)nvrm_compute_close(q);
	nvrm_client_close(cl);
}

static void
run_gpu(const nvrm_device *dev, unsigned k)
{
	const nvrm_device_info *info = nvrm_device_info_get(dev);
	unsigned s;

	snprintf(gpu_name, sizeof(gpu_name), "gpu %u (pci %jx:%jx, id %jx)", k,
	    (uintmax_t)info->pci_bus.value, (uintmax_t)info->pci_slot.value,
	    (uintmax_t)info->pci_device.value);
	for (s = 0; s < sizeof(sets) / sizeof(sets[0]); s++)
		run_set(dev, &sets[s]);
}

int
main(void)
{
	nvrm_ctx *ctx;
	char err[300];
	unsigned count, k;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (nvrm_enumerate(&ctx, NULL, err, sizeof(err)) != NVRM_OK) {
		printf("FAIL enumerate: %s\n", err);
		return (RC_NO_GPU);
	}
	count = nvrm_device_count(ctx);
	printf("INFO backend %s, %u GPU(s)\n", nvrm_backend_name(ctx), count);
	for (k = 0; k < count; k++)
		run_gpu(nvrm_device_get(ctx, k), k);
	if (count == 0)
		printf("FAIL enumerate: no GPU\n");
	else
		printf("INFO %d refused step(s) in all sets, %d in the set \"%s\"\n",
		    fails_all, fails_context, CONTEXT_SET);
	nvrm_close(ctx);
	return (count == 0 ? RC_NO_GPU : fails_context > RC_MAX_FAILS ?
	    RC_MAX_FAILS : fails_context);
}
