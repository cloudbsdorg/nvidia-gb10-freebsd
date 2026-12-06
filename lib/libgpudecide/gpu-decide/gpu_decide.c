/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpu-decide - decide what to do with the display devices of this box.
 * See gpu-decide(8).
 *
 * The tool reads the device list of pciconf(8), asks the library to decide
 * every device, and prints the decision: as text, as one JSON document or
 * as JSON Lines.  It loads nothing: the loading is a later slice.
 */
#include <sys/cdefs.h>
#include <sys/utsname.h>

#include <errno.h>
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <gpudecide/gpudecide.h>

enum mode {
	M_TEXT,
	M_JSON,
	M_JSONL
};

/* The option values that are not letters. */
enum {
	OPT_ACT = 1000
};

static const struct option longopts[] = {
	{ "act",	no_argument,		NULL,	OPT_ACT },
	{ "arch",	required_argument,	NULL,	'a' },
	{ "help",	no_argument,		NULL,	'h' },
	{ "json",	no_argument,		NULL,	'j' },
	{ "jsonl",	no_argument,		NULL,	'l' },
	{ "pciconf",	required_argument,	NULL,	'p' },
	{ NULL,		0,			NULL,	0 }
};

static void
usage(FILE *fp)
{
	fprintf(fp,
	    "usage: gpu-decide [--json | --jsonl] [--pciconf file] "
	    "[--arch arch]\n"
	    "       gpu-decide --help\n"
	    "\n"
	    "  --json      one JSON document (schema gpu-decision/1)\n"
	    "  --jsonl     JSON Lines: a header record, one record per device,\n"
	    "              and an end record\n"
	    "  --pciconf   read this file instead of the output of pciconf -l\n"
	    "  --arch      the host architecture: amd64 or arm64\n"
	    "\n"
	    "Exit status: 0 every claimed device would be served, 1 the output\n"
	    "could not be written, 2 usage, 3 nothing claimed, 4 could not look,\n"
	    "6 partial, 7 no claimed device is served.\n");
}

/* The architecture of the running host, in the names the records use.  The
 * machine architecture of the kernel is "aarch64" on arm64 and "amd64" on
 * amd64; the records use "arm64" and "amd64". */
static const char *
host_arch(void)
{
	static char buf[16];
	struct utsname un;

	if (uname(&un) != 0)
		return (NULL);
	if (strcmp(un.machine, "amd64") == 0 ||
	    strcmp(un.machine, "x86_64") == 0)
		return (GPUDECIDE_ARCH_AMD64);
	if (strcmp(un.machine, "arm64") == 0 ||
	    strcmp(un.machine, "aarch64") == 0)
		return (GPUDECIDE_ARCH_ARM64);
	snprintf(buf, sizeof(buf), "%s", un.machine);
	return (buf);
}

/* What the command line says. */
struct options {
	int mode;				/* M_TEXT, M_JSON or M_JSONL */
	const char *arch;
	const char *pciconf;
};

/* Read the command line.  Returns 0, or -1 when it is not a usage this
 * tool understands: the message says why. */
static int
parse_args(int argc, char *argv[], struct options *o)
{
	int modes = 0;
	int ch;

	memset(o, 0, sizeof(*o));
	o->mode = M_TEXT;

	while ((ch = getopt_long(argc, argv, "a:hljp:", longopts, NULL)) != -1) {
		switch (ch) {
		case 'a':
			o->arch = optarg;
			break;
		case 'h':
			usage(stdout);
			exit(0);
		case 'j':
			o->mode = M_JSON;
			modes++;
			break;
		case 'l':
			o->mode = M_JSONL;
			modes++;
			break;
		case 'p':
			o->pciconf = optarg;
			break;
		case OPT_ACT:
			fprintf(stderr,
			    "gpu-decide: --act is not in this release "
			    "(slice 7)\n");
			return (-1);
		case '?':
		default:
			usage(stderr);
			return (-1);
		}
	}
	argc -= optind;
	argv += optind;
	if (argc > 0) {
		fprintf(stderr, "gpu-decide: too many arguments\n");
		usage(stderr);
		return (-1);
	}
	if (modes > 1) {
		fprintf(stderr, "gpu-decide: --json and --jsonl are "
		    "exclusive\n");
		usage(stderr);
		return (-1);
	}
	return (0);
}

int
main(int argc, char *argv[])
{
	struct gpudecide_config cfg;
	struct gpudecide_run run;
	struct options o;
	const char *arch;
	int rc, exit_code;

	/* A reader that is gone is not an error: the write fails with
	 * EPIPE instead of killing the tool. */
	signal(SIGPIPE, SIG_IGN);

	if (parse_args(argc, argv, &o) != 0)
		return (GPUDECIDE_EXIT_USAGE);

	arch = o.arch != NULL ? o.arch : host_arch();
	if (arch == NULL) {
		fprintf(stderr, "gpu-decide: the host architecture is "
		    "unknown\n");
		return (GPUDECIDE_EXIT_USAGE);
	}
	if (strcmp(arch, GPUDECIDE_ARCH_AMD64) != 0 &&
	    strcmp(arch, GPUDECIDE_ARCH_ARM64) != 0) {
		fprintf(stderr, "gpu-decide: unknown architecture %s "
		    "(amd64 or arm64)\n", arch);
		return (GPUDECIDE_EXIT_USAGE);
	}

	memset(&cfg, 0, sizeof(cfg));
	memset(&run, 0, sizeof(run));
	cfg.arch = arch;
	cfg.input_path = o.pciconf;

	if (gpudecide_run(&cfg, &run) != 0) {
		fprintf(stderr, "gpu-decide: %s\n", run.error_text);
		exit_code = run.exit_code;
		gpudecide_run_free(&run);
		return (exit_code);
	}
	exit_code = run.exit_code;

	switch (o.mode) {
	case M_JSON:
		rc = gpudecide_write_json(&run, stdout);
		break;
	case M_JSONL:
		rc = gpudecide_write_jsonl(&run, stdout);
		break;
	case M_TEXT:
	default:
		rc = gpudecide_write_text(&run, stdout);
		break;
	}
	if (rc != 0) {
		if (errno == EPIPE) {
			/* The reader is gone: the run is not a failure. */
			gpudecide_run_free(&run);
			return (0);
		}
		fprintf(stderr, "gpu-decide: the output failed: %s\n",
		    strerror(errno));
		gpudecide_run_free(&run);
		return (1);
	}
	if (fflush(stdout) != 0) {
		if (errno == EPIPE) {
			/* The reader is gone: the run is not a failure. */
			gpudecide_run_free(&run);
			return (0);
		}
		/* The stream failed after the last write (a full device, a
		 * closed pipe on another error): the output is not there. */
		fprintf(stderr, "gpu-decide: the output failed: %s\n",
		    strerror(errno));
		gpudecide_run_free(&run);
		return (1);
	}
	gpudecide_run_free(&run);
	return (exit_code);
}
