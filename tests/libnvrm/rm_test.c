/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test.c - tests of the RM backend against a scripted kernel: a stand-in
 * for /dev/nvidiactl that implements the RM escapes with NVIDIA's own
 * structures, checks every request (ioctl number, object handle and class,
 * parameter size, field values) and answers from a table shaped like the
 * RTX 5060 Ti (values as read from pciconf).  It proves the
 * marshalling and the call order without a driver; the live proof is
 * nvrm-info on the real driver.  Every error path of the backend is driven by making
 * the scripted kernel fail that one step.
 */
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/filio.h>
#include <sys/wait.h>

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
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"
#include "nvrm_rm_sys.h"
#include "t.h"
#include "t_version.h"

#include "fault_calloc.h"

#include "scripted_rm.h"

#include "rm_test/rm_test_pci_cases.h"

#include "rm_test/rm_test_device_cases.h"

#include "rm_test/rm_test_fork_cases.h"

#include "rm_test/rm_test_property_cases.h"

#include "rm_test/rm_test_memory_info_cases.h"

#include "rm_test/rm_test_engine_cases.h"

