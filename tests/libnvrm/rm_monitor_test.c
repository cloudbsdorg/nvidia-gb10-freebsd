/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_monitor_test.c - tests of the NVIDIA provider of the monitor against a
 * scripted kernel: the RM controls the monitor sends, the values the RM
 * answers with and the reasons the values carry when the RM refuses.  It
 * proves the marshalling and the call order without a driver; the live proof
 * is gpu-smi on the real card.
 */
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/filio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvmisc.h>
#include <nvos.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <class/cl0000.h>
#include <class/cl0080.h>
#include <class/cl2080.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrl2080/ctrl2080bios.h>
#include <ctrl/ctrl2080/ctrl2080bus.h>
#include <ctrl/ctrl2080/ctrl2080ecc.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpumon.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>
#include <ctrl/ctrl2080/ctrl2080perf.h>

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"
#include "nvrm_rm_sys.h"
#include "t.h"
#include "monitor_check.h"

#include "fault_calloc.h"

#include "rm_monitor_test/rm_monitor_test_values_cases.h"

#include "rm_monitor_test/rm_monitor_test_stale_cases.h"

