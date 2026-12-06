/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_probe.c - the live check of the compute launch calls (Track #2437)
 * for a test boot: on every GPU the library enumerates (no index is assumed;
 * each line names the GPU by its PCI address), open a client, create a compute
 * GPFIFO channel and a compute context, and launch a kernel: one thread that
 * stores a constant to a global address.  The kernel is SASS that NAK, the
 * compiler of our Mesa fork, wrote for the card's shader model
 * (launch_kernel.h, kernels/regen.sh).  The probe waits for the launch's
 * point and then reads the word back.  It needs the driver and nothing else
 * (no Linux layer); with NVRM_BACKEND=fake it runs on the software GPU (the
 * suite does that).
 *
 * Steps, per GPU: create (the channel and the context), launch_sys (the
 * program in system memory), launch_vid (the program in video memory), grid (a
 * grid of several blocks of several threads), repeat (a number of launches in a
 * row, with their latency), bad (a launch of a program at an address that is
 * not mapped kills one channel while the other keeps launching), cleanup.
 * A step that probe_fails says why in full: the word that was read and the one that
 * was wanted, the channel's state and error, where the ring stands, the
 * library's message, and the QMD the GPU was given.  After a failure that
 * killed the channel the later steps get a new one, so that one boot says
 * which steps work.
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
#include <nvrm/nvrm_compute.h>

#include "lk_params.h"
#include "probe_util.h"
#include "probe_report.h"

#include "launch_probe_parts/launch_probe_mem.h"

#include "launch_probe_parts/launch_probe_main.h"

