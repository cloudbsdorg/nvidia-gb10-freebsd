/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_probe.c - the live check of the libnvrm channel calls
 * for a test boot: on every GPU the library enumerates (no index is assumed;
 * each line names the GPU by its PCI address), open a client, create a
 * compute GPFIFO channel and push a semaphore release through it: the GPU
 * writes a payload into a memory object of ours, the wait returns, and the
 * payload is read back.  Then the latency of a thousand releases, a stress
 * loop, the isolation of a dead channel from a live one, and the cleanup.
 * It needs the driver and nothing else (no Linux layer); with NVRM_BACKEND=fake
 * it runs on the software GPU (the suite does that).
 *
 * Output: one line per step, "PASS gpu N (dddd:bb:ss.f) STEP: detail" or
 * "FAIL ...", for results.txt of the boot kit.  Exit status: the number of
 * FAIL lines (capped at 100); 101 when nothing could be enumerated.  With
 * --json the same facts are one JSON document on stdout instead of the lines.
 */
#include <sys/types.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>

#include "probe_util.h"
#include "probe_report.h"

#include "chan_probe_parts/chan_probe_method.h"

#include "chan_probe_parts/chan_probe_release.h"

#include "chan_probe_parts/chan_probe_copy.h"

#include "chan_probe_parts/chan_probe_main.h"

