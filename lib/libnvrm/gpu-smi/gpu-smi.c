/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpu-smi - what the GPUs are doing now: utilization, memory, clocks, power,
 * temperature, ECC, Xid errors and the processes on them, as text, one JSON
 * document (--json) or a JSON Lines stream (--jsonl).  See gpu-smi(8).
 *
 * The numbers come from the GPU provider of libnvrm (the RM backend talks to
 * the driver; the fake backend is for the tests).  A value that is not there
 * says why it is not there; nothing is invented to fill it.
 *
 * After the descriptors are open the program enters capability mode, then
 * queries the GPUs again through them: what it prints was read in capability
 * mode.
 */
#include <sys/types.h>
#include <sys/capsicum.h>

#include <err.h>
#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_monitor.h>

#include "nvrm_tool.h"

/* The watch mode stops on a signal; the flag says so. */
static volatile sig_atomic_t stop_now;

static void
on_signal(int sig)
{
	(void)sig;
	stop_now = 1;
}

static void
usage(FILE *fp)
{
	fprintf(fp,
	    "usage: gpu-smi [--backend name] [--json | --jsonl]\n"
	    "                [--watch [--interval seconds]]\n"
	    "       gpu-smi --schema\n"
	    "       gpu-smi --help\n"
	    "\n"
	    "  (none)      text, one block per GPU\n"
	    "  --json      one JSON document (schema gpu-smi.v1); versions are\n"
	    "              strings plus integer parts\n"
	    "  --jsonl     JSON Lines: a header record, one sample record per\n"
	    "              reading and, without --watch, an end record\n"
	    "  --watch     keep reading, one sample record per interval; needs\n"
	    "              --jsonl\n"
	    "  --interval  the seconds between two readings (1 to 3600,\n"
	    "              default 1); only with --watch\n"
	    "  --schema    print the JSON Schema of every output\n"
	    "  --backend   rm (the kernel driver) or fake (no hardware);\n"
	    "              default: NVRM_BACKEND, else rm\n"
	    "Exit status: 0 success (including no GPU attached), 1 failure\n"
	    "(a JSON error record is printed in the JSON modes), 2 usage.\n");
}

/* ---- text -------------------------------------------------------------- */

static void
text_value(const char *name, const char *unit, const nvrm_u64 *v)
{
	printf("  %-22s ", name);
	if (NVRM_HAVE(*v))
		printf("%ju%s%s (%s)\n", (uintmax_t)v->value,
		    unit[0] != '\0' ? " " : "", unit,
		    nvrm_source_name(v->source));
	else
		printf("unavailable: %s\n", nvrm_reason_text(v->reason));
}

/* Print one GPU.  Returns 0, or the error of the provider. */
static int
text_device(const nvrm_device *dev, unsigned index)
{
	const nvrm_device_info *info = nvrm_device_info_get(dev);
	nvrm_monitor_stats st;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0, i;
	int reason = NVRM_R_NOT_QUERIED, rc;

	memset(&st, 0, sizeof(st));
	rc = nvrm_monitor_query(dev, &st);
	printf("GPU %u\n", index);
	if (rc != NVRM_OK && rc != NVRM_E_NOTSUP) {
		/* No number of a failed read is printed: the structure holds
		 * nothing the provider vouched for. */
		printf("  %-22s unavailable: the provider failed\n",
		    "statistics");
		fprintf(stderr, "gpu-smi: GPU %u: the provider failed to read "
		    "the statistics (%s)\n", index, nvrm_error_id(rc));
		return (-1);
	}
	if (NVRM_HAVE(info->uuid))
		printf("  %-22s %s\n", "uuid", info->uuid.value);
	text_value("utilization graphics", "%", &st.utilization[NVRM_ENGINE_GRAPHICS]);
	text_value("utilization memory", "%", &st.utilization[NVRM_ENGINE_MEMORY]);
	text_value("utilization video enc", "%",
	    &st.utilization[NVRM_ENGINE_VIDEO_ENCODER]);
	text_value("utilization video dec", "%",
	    &st.utilization[NVRM_ENGINE_VIDEO_DECODER]);
	text_value("memory total", "bytes", &st.memory_total);
	text_value("memory used", "bytes", &st.memory_used);
	text_value("memory free", "bytes", &st.memory_free);
	text_value("clock sm", "MHz", &st.clock_sm);
	text_value("clock memory", "MHz", &st.clock_memory);
	text_value("clock video", "MHz", &st.clock_video);
	text_value("power draw", "mW", &st.power_draw);
	text_value("power limit", "mW", &st.power_limit);
	text_value("temperature gpu", "C", &st.temperature_gpu);
	text_value("temperature memory", "C", &st.temperature_memory);
	text_value("ecc corrected", "", &st.ecc_corrected);
	text_value("ecc uncorrected", "", &st.ecc_uncorrected);
	text_value("xid last", "", &st.xid_last);
	text_value("xid count", "", &st.xid_count);
	text_value("performance state", "", &st.pstate);

	rc = nvrm_monitor_processes(dev, list, NVRM_MONITOR_MAX_PROCESSES, &n,
	    &reason);
	if (rc != NVRM_OK && rc != NVRM_E_NOTSUP) {
		/* A provider that failed has not seen "no process". */
		printf("  %-22s unavailable: %s\n", "processes",
		    nvrm_reason_text(reason));
		fprintf(stderr, "gpu-smi: GPU %u: the provider failed to read "
		    "the processes (%s)\n", index, nvrm_error_id(rc));
		return (-1);
	}
	if (n == 0) {
		printf("  %-22s none (%s)\n", "processes",
		    nvrm_reason_text(reason));
	} else {
		printf("  %-22s %u\n", "processes", n);
		for (i = 0; i < n; i++)
			printf("    pid %d %s on %s, %ju %% busy\n",
			    (int)list[i].pid,
			    list[i].name[0] != '\0' ? list[i].name : "(no name)",
			    nvrm_engine_name(list[i].engine) != NULL ?
			    nvrm_engine_name(list[i].engine) : "unknown",
			    (uintmax_t)list[i].utilization.value);
	}
	return (0);
}

/* ---- the modes --------------------------------------------------------- */

/* A failed write to a closed pipe is not an error of ours. */
static int
out_failed(void)
{
	return (errno == EPIPE ? 0 : 1);
}

static int
emit_text(nvrm_ctx *ctx)
{
	unsigned i, n = nvrm_device_count(ctx);
	int failed = 0;

	printf("backend %s, built for RM %s, running RM %s\n",
	    nvrm_backend_name(ctx), NVRM_RM_VERSION,
	    nvrm_rm_running_version(ctx)->value);
	if (n == 0)
		printf("no GPU is attached\n");
	for (i = 0; i < n; i++)
		if (text_device(nvrm_device_get(ctx, i), i) != 0)
			failed = 1;
	if (fflush(stdout) != 0)
		return (-1);
	return (failed ? NVRM_MONITOR_JSON_PROVIDER : 0);
}

/* Report a failure in the chosen mode; the exit status is always 1. */
static int
report_failure(enum nvrm_tool_mode mode, const char *code, const char *msg)
{
	if (mode == NVRM_TOOL_TEXT)
		fprintf(stderr, "gpu-smi: %s\n", msg);
	else
		(void)nvrm_monitor_json_error(code, msg, stdout);
	return (1);
}

/* The seconds of --interval: 1 to 3600, else 0. */
static unsigned
parse_interval(const char *arg)
{
	char *end;
	long value = strtol(arg, &end, 10);

	if (*arg == '\0' || *end != '\0' || value < 1 || value > 3600)
		return (0);
	return ((unsigned)value);
}

/* The options only gpu-smi has.  Returns -1 to go on, else the exit status. */
static int
own_option(int ch, const char *arg, int *watch, unsigned *interval)
{
	switch (ch) {
	case 'w':
		*watch = 1;
		return (-1);
	case 'i':
		*interval = parse_interval(arg);
		if (*interval == 0) {
			fprintf(stderr, "gpu-smi: --interval wants a "
			    "number of seconds between 1 and 3600\n");
			return (2);
		}
		return (-1);
	case 'h':
		usage(stdout);
		return (0);
	default:
		usage(stderr);
		return (2);
	}
}

/* Parse the options.  Returns -1 to go on, else the exit status. */
static int
parse_args(int argc, char **argv, enum nvrm_tool_mode *mode,
    nvrm_enum_opts *opts, int *watch, unsigned *interval)
{
	static const struct option longopts[] = {
		{ "json", no_argument, NULL, 'j' },
		{ "jsonl", no_argument, NULL, 'l' },
		{ "watch", no_argument, NULL, 'w' },
		{ "interval", required_argument, NULL, 'i' },
		{ "schema", no_argument, NULL, 's' },
		{ "backend", required_argument, NULL, 'b' },
		{ "help", no_argument, NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int ch, rc, nmodes = 0;

	*watch = 0;
	*interval = 0;
	while ((ch = getopt_long(argc, argv, "h", longopts, NULL)) != -1) {
		if (nvrm_tool_option(ch, optarg, mode, &nmodes, opts))
			continue;
		rc = own_option(ch, optarg, watch, interval);
		if (rc >= 0)
			return (rc);
	}
	if (argc != optind || nvrm_tool_modes_fit("gpu-smi", *mode, nmodes,
	    opts) != 0) {
		usage(stderr);
		return (2);
	}
	/* The interval is the pause between two readings of --watch. */
	if (*interval != 0 && !*watch) {
		fprintf(stderr, "gpu-smi: --interval needs --watch\n");
		usage(stderr);
		return (2);
	}
	if (*interval == 0)
		*interval = 1;
	/* The watch mode is a stream of readings: it needs --jsonl. */
	if (*watch && *mode != NVRM_TOOL_JSONL) {
		fprintf(stderr, "gpu-smi: --watch needs --jsonl\n");
		usage(stderr);
		return (2);
	}
	return (-1);
}

/* The JSON Lines stream: a header, then samples until a signal (--watch)
 * or one sample and the end record. */
static int
emit_jsonl(nvrm_ctx *ctx, int watch, unsigned interval)
{
	struct sigaction sa;
	sigset_t block, old;
	struct timespec ts;
	unsigned long seq = 0;
	int rc = nvrm_monitor_json_header(ctx, stdout);

	if (rc != 0)
		return (rc);
	if (!watch) {
		rc = nvrm_monitor_json_sample(ctx, stdout, ++seq);
		if (rc == 0)
			rc = nvrm_monitor_json_end(nvrm_device_count(ctx),
			    stdout);
		return (rc);
	}
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigemptyset(&block);
	sigaddset(&block, SIGINT);
	sigaddset(&block, SIGTERM);
	while (!stop_now) {
		/* The signals stay open while the provider is read, so an
		 * interrupt is never held back by a slow read. */
		rc = nvrm_monitor_json_sample(ctx, stdout, ++seq);
		if (rc != 0)
			break;
		/* Block them to check the flag and wait: ppoll() opens them
		 * atomically, so one that arrives between the check and the
		 * sleep is not lost. */
		sigprocmask(SIG_BLOCK, &block, &old);
		if (!stop_now) {
			ts.tv_sec = interval;
			ts.tv_nsec = 0;
			(void)ppoll(NULL, 0, &ts, &old);
		}
		sigprocmask(SIG_SETMASK, &old, NULL);
	}
	return (rc);
}

int
main(int argc, char **argv)
{
	nvrm_enum_opts opts = { .backend = NULL };	/* no flags: least privilege */
	nvrm_ctx *ctx;
	enum nvrm_tool_mode mode = NVRM_TOOL_TEXT;
	char msg[512];
	const char *code;
	unsigned interval;
	int rc, watch, wrote;

	rc = parse_args(argc, argv, &mode, &opts, &watch, &interval);
	if (rc >= 0)
		return (rc);
	signal(SIGPIPE, SIG_IGN);

	if (mode == NVRM_TOOL_SCHEMA)
		return (nvrm_monitor_json_schema(stdout) == 0 ? 0 : out_failed());
	if (nvrm_tool_open(&ctx, &opts, "gpu-smi", &code, msg, sizeof(msg)))
		return (report_failure(mode, code, msg));

	switch (mode) {
	case NVRM_TOOL_JSON:
		rc = nvrm_monitor_json_document(ctx, stdout);
		break;
	case NVRM_TOOL_JSONL:
		rc = emit_jsonl(ctx, watch, interval);
		break;
	default:
		rc = emit_text(ctx);
		break;
	}
	if (rc == NVRM_MONITOR_JSON_PROVIDER) {
		/* The provider failed to read a GPU: nothing of that record
		 * was printed, the failure is. */
		nvrm_close(ctx);
		return (report_failure(mode, nvrm_error_id(NVRM_E_IO),
		    "a GPU could not be read: the provider failed (check "
		    "that the nvidia module is loaded and the GPU is healthy)"));
	}
	wrote = rc == 0 ? 0 : out_failed();	/* before close changes errno */
	nvrm_close(ctx);
	return (wrote);
}
