/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe.c - the live check of the managed session (nvrm_managed(3))
 * and the record of what the UVM module really answers.  On every GPU the
 * library enumerates (each line names it by its PCI address):
 *
 *   node_*   the device node by direct system calls, without the library:
 *            open, the refusals, initialize, the memory-map binding, mmap with
 *            the offset equal to the address, close.  Each line has the errno
 *            as it came back, and an ioctl's the rmStatus too.  They are not run on the fake
 *            backend, which has no node.
 *   subdev_* a second subdevice asked of a device that has one, on an RM
 *            client of the probe's own: the status of the refusal.  Not on
 *            the fake backend either.
 *   the rest the library's session: open, add the GPU without and with a
 *            channel, register, map, free, close, and the refusals of a taken
 *            address, a second free and a second close.
 *
 * Before the steps the loaded nvidia.ko and nvidia-uvm.ko are named, with the
 * version (when the module exposes one), the path and the SHA-256 of the file.
 *
 * Not covered: a CPU or GPU access to a managed range, and a busy module
 * (EAGAIN), which cannot be brought about on purpose.
 *
 * Output: one line per step, "PASS gpu N (dddd:bb:ss.f) STEP: detail",
 * "FAIL ..." or "INFO ..." (told, not judged).  Exit status: the number of
 * FAIL lines (capped at 100); 101 when nothing could be enumerated; 102 for
 * a bad command line.  With --json the same facts are one JSON document on
 * stdout (schema/managed-probe-1.schema.json) instead of the lines.
 */
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_managed.h>

#include "../../lib/libnvrm/nvrm_uvm_abi.h"
#include "probe_report.h"

#include "managed_probe_parts/managed_probe_steps.h"

#include "managed_probe_parts/managed_probe_modules.h"

#include "managed_probe_parts/managed_probe_subdev.h"

#include "managed_probe_parts/managed_probe_node.h"

#include "managed_probe_parts/managed_probe_session.h"

/* The exit status of a bad command line: no count of failed steps, and not
 * the status of an enumeration without a GPU. */
#define PROBE_EXIT_USAGE	102

static probe_gpu gpus[NVRM_MAX_GPUS];
static unsigned ngpus;

/* The whole probe of one GPU. */
static void
run_gpu(nvrm_device *dev, void *rec)
{
	probe_cur = rec;
	if (strcmp(probe_backend, FAKE_BACKEND) == 0)
		probe_info("node", "not run: the %s backend has no device node",
		    probe_backend);
	else {
		node_run();
		subdev_run(dev);
	}
	session_run(dev, rec);
}

/* What a GPU's JSON object has after its steps. */
static void
json_tail(const void *rec)
{
	(void)rec;
	(void)printf(",\"backend\":");
	probe_json_string(probe_backend);
}

static void
print_json(void)
{
	probe_json_doc("managed-probe/1", gpus, ngpus, sizeof(gpus[0]),
	    json_tail);
}

static void
banner(nvrm_ctx *ctx, unsigned n)
{
	printf("INFO backend %s, %u GPU(s)\n", nvrm_backend_name(ctx), n);
}

int
main(int argc, char **argv)
{
	if (probe_args(argc, argv) != 0)
		return (PROBE_EXIT_USAGE);
	modules_read();
	probe_json_member = modules_json;
	if (!probe_json)
		modules_print();
	return (probe_main(banner, print_json, gpus, sizeof(gpus[0]),
	    NVRM_MAX_GPUS, &ngpus, run_gpu));
}
