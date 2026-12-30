/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test.c - the native UVM transport
 * against a scripted /dev/nvidia-uvm and a scripted RM: the native request
 * word of every call, the parameters the module would read, the system call
 * and the module's rmStatus told apart, and the descriptors closed on every
 * failure.  No driver and no hardware: the real module meets the transport in
 * a test boot.
 */
#include <sys/param.h>
#include <sys/ioccom.h>
#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvos.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <nv-unix-nvos-params-wrappers.h>
#include <class/cl2080.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_rm_priv.h"
#include "nvrm_rm_chan_priv.h"
#include "nvrm_rm_uvm.h"
#include "nvrm_uvm_abi.h"
#include "t.h"
#include "fault_calloc.h"
#include "managed_strerror.h"

#include "managed_rm_test/managed_rm_test_script.h"

#include "managed_rm_test/managed_rm_test_cases.h"

#include "managed_rm_test/managed_rm_test_uuid_cases.h"

#include "managed_rm_test/managed_rm_test_errno_cases.h"

#include "managed_rm_test/managed_rm_test_close_cases.h"

#define RM_TESTS(X, N)							\
	X("word", test_native_words)					\
	X("open", test_node_open)					\
	X("open", test_initialize)					\
	X("open", test_mm_bind)						\
	X("uuid", test_gpu_uuid)					\
	X("uuid", test_gpu_uuid_refusals)				\
	X("uuid", test_gpu_uuid_with_channel)				\
	X("uuid", test_gpu_uuid_with_channel_refusals)			\
	X("uuid", test_gpu_uuid_then_channel)				\
	X("uuid", test_gpu_uuid_free_refused)				\
	X("uuid", test_client_release_free_refused)			\
	X("open", test_errno_read_first)				\
	X("reg", test_registrations)					\
	X("reg", test_registration_failures)				\
	X("map", test_range_map)					\
	X("map", test_range_map_failures)				\
	X("close", test_close_descriptors)				\
	X("real", test_real_sys)

T_TABLE(tests, RM_TESTS);

int
main(void)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("managed_rm_test"));
}
