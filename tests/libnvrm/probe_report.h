/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * probe_report.h - how the native probes of the test-boot kit report: one
 * line per step ("PASS gpu N (dddd:bb:ss.f) STEP: detail", "FAIL ...",
 * "INFO ..."), the same steps kept for the --json document, the name of a GPU
 * and the enumeration of the GPUs with its two refusals.  One copy, so that
 * the channel probe and the launch probe say things the same way.  Include
 * once per probe, after probe_util.h's includes (stdio, stdlib, stdint).
 *
 * A probe's own record of a GPU starts with PROBE_GPU_COMMON (the PCI
 * address and the steps) and adds its own numbers after it.
 */
#ifndef _PROBE_REPORT_H_
#define _PROBE_REPORT_H_

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <nvrm/nvrm.h>

#define PROBE_MAX_STEPS		40
#define PROBE_DETAIL_LEN	768
#define PROBE_FAILS_MAX		100	/* the exit status counts up to here */
#define PROBE_EXIT_NO_GPU	101	/* nothing could be enumerated */

/* One step of a probe: its name, its verdict and the detail of the line. */
typedef struct probe_step {
	char	name[24];
	char	status[8];
	char	detail[PROBE_DETAIL_LEN];
} probe_step;

#define PROBE_GPU_COMMON			\
	char		pci[32];		\
	probe_step	steps[PROBE_MAX_STEPS];	\
	unsigned	nsteps

typedef struct probe_gpu {
	PROBE_GPU_COMMON;
} probe_gpu;

static int probe_fails;		/* the FAIL lines so far */
static int probe_json;		/* --json: the lines are not printed */
static char probe_gpu_name[64];	/* "gpu N (dddd:bb:ss.f vvvv:dddd)" */
static probe_gpu *probe_cur;	/* the GPU whose steps are being kept */
static char probe_backend[16];	/* the name of the backend in use */
/* A member of the JSON document before "gpus", or NULL. */
static void (*probe_json_member)(void);

/* One step, kept for the JSON document. */
static void
probe_record(const char *name, const char *status, const char *detail)
{
	probe_step *s;

	if (probe_cur == NULL || probe_cur->nsteps >= PROBE_MAX_STEPS)
		return;
	s = &probe_cur->steps[probe_cur->nsteps++];
	snprintf(s->name, sizeof(s->name), "%s", name);
	snprintf(s->status, sizeof(s->status), "%s", status);
	snprintf(s->detail, sizeof(s->detail), "%s", detail);
}

/* One line of the output: the verdict of a step and its detail. */
static int
probe_line(int ok, const char *what, const char *fmt, ...)
{
	va_list ap;
	char detail[PROBE_DETAIL_LEN];

	va_start(ap, fmt);
	(void)vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	if (!probe_json)
		printf("%s %s %s: %s\n", ok ? "PASS" : "FAIL", probe_gpu_name,
		    what, detail);
	probe_record(what, ok ? "pass" : "fail", detail);
	probe_fails += !ok;
	return (ok);
}

/* One line of the output that tells, it does not judge. */
static void
probe_info(const char *what, const char *fmt, ...)
{
	va_list ap;
	char detail[PROBE_DETAIL_LEN];

	va_start(ap, fmt);
	(void)vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	if (!probe_json)
		printf("INFO %s %s: %s\n", probe_gpu_name, what, detail);
	probe_record(what, "info", detail);
}

/* One JSON string, with the escapes the document needs. */
static void
probe_json_string(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	putchar('"');
	/* Time: O(len(s)); Space: O(1). */
	for (; *p != '\0'; p++) {
		switch (*p) {
		case '"':
			fputs("\\\"", stdout);
			break;
		case '\\':
			fputs("\\\\", stdout);
			break;
		case '\n':
			fputs("\\n", stdout);
			break;
		case '\r':
			fputs("\\r", stdout);
			break;
		case '\t':
			fputs("\\t", stdout);
			break;
		default:
			if (*p < 0x20)
				(void)printf("\\u%04x", *p);
			else
				(void)putchar(*p);
		}
	}
	putchar('"');
}

/* The PCI address and the steps of a GPU, as the first members of its JSON
 * object: "pci":"...","steps":[...] */
static void
probe_json_steps(const probe_gpu *g)
{
	unsigned s;

	(void)printf("\"pci\":");
	probe_json_string(g->pci);
	(void)printf(",\"steps\":[");
	/* Time: O(steps); Space: O(1). */
	for (s = 0; s < g->nsteps; s++) {
		if (s != 0)
			(void)printf(",");
		(void)printf("{\"name\":");
		probe_json_string(g->steps[s].name);
		(void)printf(",\"status\":");
		probe_json_string(g->steps[s].status);
		(void)printf(",\"detail\":");
		probe_json_string(g->steps[s].detail);
		(void)printf("}");
	}
	(void)printf("]");
}

/* Name GPU number k by its PCI address (no index is assumed), for the lines
 * and for the record g. */
static void
probe_name_gpu(const nvrm_device *dev, unsigned k, probe_gpu *g)
{
	const nvrm_device_info *i = nvrm_device_info_get(dev);

	snprintf(probe_gpu_name, sizeof(probe_gpu_name),
	    "gpu %u (%04jx:%02jx:%02jx.%jx %04jx:%04jx)", k,
	    (uintmax_t)i->pci_domain.value, (uintmax_t)i->pci_bus.value,
	    (uintmax_t)i->pci_slot.value, (uintmax_t)i->pci_function.value,
	    (uintmax_t)i->pci_vendor.value, (uintmax_t)i->pci_device.value);
	snprintf(g->pci, sizeof(g->pci), "%04jx:%02jx:%02jx.%jx",
	    (uintmax_t)i->pci_domain.value, (uintmax_t)i->pci_bus.value,
	    (uintmax_t)i->pci_slot.value, (uintmax_t)i->pci_function.value);
}

/*
 * Enumerate the GPUs.  Returns 0 and the count in *np, or 101 after the FAIL
 * line of the refusal (with --json the document is printed by the caller's
 * print_json instead of the line).
 */
static int
probe_enumerate(nvrm_ctx **ctxp, unsigned *np, void (*print_json)(void))
{
	char err[300];

	if (nvrm_enumerate(ctxp, NULL, err, sizeof(err)) != NVRM_OK) {
		if (!probe_json)
			printf("FAIL enumerate: %s\n", err);
		else
			print_json();
		return (PROBE_EXIT_NO_GPU);
	}
	snprintf(probe_backend, sizeof(probe_backend), "%s",
	    nvrm_backend_name(*ctxp));
	*np = nvrm_device_count(*ctxp);
	return (0);
}

/* No GPU is a failure, not a pass. */
static int
probe_no_gpu(nvrm_ctx *ctx, void (*print_json)(void))
{
	if (!probe_json)
		printf("FAIL enumerate: no GPU: no NVIDIA GPU that nvidia.ko "
		    "drives was found (is it loaded and attached?)\n");
	else
		print_json();
	nvrm_close(ctx);
	return (PROBE_EXIT_NO_GPU);
}

/* Order of two samples, for the percentiles. */
static inline int
probe_cmp_u64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;

	return (x < y ? -1 : x > y ? 1 : 0);
}

/* The steps after the one named, which are not reached; the cleanup step is
 * left out unless cleanup_too. */
static inline void
probe_not_reached(const char *const *names, unsigned n, const char *from,
    int cleanup_too)
{
	unsigned i;
	int seen = 0;

	/* Time: O(n); Space: O(1). */
	for (i = 0; i < n; i++) {
		if (seen && (cleanup_too || strcmp(names[i], "cleanup") != 0))
			probe_line(0, names[i], "not reached");
		if (!seen && strcmp(names[i], from) == 0)
			seen = 1;
	}
}

/* The class bound to each subchannel, the nonzero ones only: "1=3 2=5". */
static inline const char *
probe_classes_text(const uint32_t classes[8])
{
	static char buf[128];
	size_t n = 0;
	unsigned i;

	/* Time: O(1) (eight subchannels); Space: O(1) (a fixed buffer). */
	for (i = 0; i < 8 && n < sizeof(buf); i++) {
		if (classes[i] == 0)
			continue;
		n += (size_t)snprintf(buf + n, sizeof(buf) - n, "%s%u=%u",
		    n != 0 ? " " : "", i, classes[i]);
	}
	return (buf[0] == '\0' ? "none" : buf);
}

/* The cleanup step: nothing the probe made is left on the client. */
static int
probe_cleanup_line(nvrm_client *cl)
{
	nvrm_client_stats st = { 0 };
	int rc = nvrm_client_stats_get(cl, &st);

	return (probe_line(rc == NVRM_OK && st.live_channels == 0 &&
	    st.live_mem == 0 && st.live_bytes == 0 &&
	    st.live_reservations == 0 && st.live_gpu_maps == 0 &&
	    st.live_cpu_maps == 0 && st.failed_releases == 0, "cleanup",
	    "live_channels %ju, live_mem %ju, live_bytes %ju, "
	    "live_reservations %ju, live_gpu_maps %ju, live_cpu_maps %ju, "
	    "failed_releases %ju", (uintmax_t)st.live_channels,
	    (uintmax_t)st.live_mem, (uintmax_t)st.live_bytes,
	    (uintmax_t)st.live_reservations, (uintmax_t)st.live_gpu_maps,
	    (uintmax_t)st.live_cpu_maps, (uintmax_t)st.failed_releases));
}

/* Open the probe's client on a GPU (with the mapping the probes need) and
 * start keeping the steps of its record.  On a refusal the FAIL line is
 * printed and the client is NULL. */
static nvrm_client *
probe_client(nvrm_device *dev, probe_gpu *g)
{
	nvrm_open_opts o = { 0, NVRM_OPEN_ALLOW_MAP, 4, 4 };
	nvrm_client *cl = NULL;
	char err[PROBE_DETAIL_LEN];

	probe_cur = g;
	if (nvrm_client_open(dev, &o, &cl, err, sizeof(err)) != NVRM_OK) {
		probe_line(0, "client_open", "%s", err);
		return (NULL);
	}
	return (cl);
}

/* The JSON document of a probe: the schema name, and for each GPU record
 * (recsize bytes apart) its steps and then what tail prints (the members
 * after the steps, each starting with a comma). */
static void
probe_json_doc(const char *schema, const void *recs, unsigned n,
    size_t recsize, void (*tail)(const void *rec))
{
	const char *r = recs;
	unsigned i;

	(void)printf("{\"schema\":\"%s\",\"version\":1,", schema);
	if (probe_json_member != NULL) {
		probe_json_member();
		(void)printf(",");
	}
	(void)printf("\"gpus\":[");
	/* Time: O(gpus x steps); Space: O(1) beyond the records. */
	for (i = 0; i < n; i++, r += recsize) {
		if (i != 0)
			(void)printf(",");
		(void)printf("{");
		probe_json_steps((const probe_gpu *)r);
		tail(r);
		(void)printf("}");
	}
	(void)printf("]}\n");
}

/* The command line of a probe: nothing, or --json.  Returns 0, or 2 after
 * the usage line. */
static int
probe_args(int argc, char **argv)
{
	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--json") != 0)) {
		fprintf(stderr, "usage: %s [--json]\n", argv[0]);
		return (2);
	}
	probe_json = argc == 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	return (0);
}

/* Run a probe on every GPU, the records recsize bytes apart (at most max).
 * Returns the number of records used. */
static unsigned
probe_run_gpus(nvrm_ctx *ctx, unsigned n, void *recs, size_t recsize,
    unsigned max, void (*run)(nvrm_device *dev, void *rec))
{
	char *r = recs;
	unsigned k;

	/* Time: O(gpus x steps); Space: O(gpus x steps). */
	for (k = 0; k < n && k < max; k++, r += recsize) {
		probe_name_gpu(nvrm_device_get(ctx, k), k, (probe_gpu *)r);
		run(nvrm_device_get(ctx, k), r);
	}
	/* GPUs the probe has no record for are not covered: say so, and fail,
	 * so that "every GPU passed" is never said of a part of them. */
	if (n > max) {
		fprintf(stderr, "FAIL probe: %u GPUs enumerated, %u probed: "
		    "the other %u were not covered\n", n, max, n - max);
		probe_fails++;
	}
	return (k);
}

/* The exit status of a probe: the FAIL lines, capped at 100. */
static int
probe_status(void)
{
	return (probe_fails > PROBE_FAILS_MAX ? PROBE_FAILS_MAX :
	    probe_fails);
}

/* The main of a probe, after its own settings: enumerate, say the banner,
 * run on every GPU, print the document in --json mode, and give the exit
 * status (101 when nothing could be enumerated). */
static int
probe_main(void (*banner)(nvrm_ctx *ctx, unsigned n), void (*print_json)(void),
    void *recs, size_t recsize, unsigned max, unsigned *nrecs,
    void (*run)(nvrm_device *dev, void *rec))
{
	nvrm_ctx *ctx;
	unsigned n;

	if (probe_enumerate(&ctx, &n, print_json) != 0)
		return (PROBE_EXIT_NO_GPU);
	if (!probe_json)
		banner(ctx, n);
	if (n == 0)
		return (probe_no_gpu(ctx, print_json));
	*nrecs = probe_run_gpus(ctx, n, recs, recsize, max, run);
	nvrm_close(ctx);
	if (probe_json)
		print_json();
	return (probe_status());
}

#endif
