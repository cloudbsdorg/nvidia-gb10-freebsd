/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test.c - the managed session on the
 * fake UVM transport: the order of the calls, ownership, a missing node, the
 * two kinds of failure (the system call and the module's rmStatus) told
 * apart, collisions and overflow, a failure after each acquired resource,
 * repeated cleanup, and ordinary RM allocations next to the session.  Built
 * with the library sources and coverage.
 */
#include <sys/types.h>
#include <sys/mman.h>

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm_managed.h>

#include "nvrm_internal.h"
#include "nvrm_chan_priv.h"
#include "nvrm_managed_priv.h"
#include "nvrm_uvm_abi.h"
#include "nvrm_fake.h"
#include "nvrm_support.h"
#include "t.h"
#include "fault_calloc.h"
#include "managed_strerror.h"

#include "managed_test/managed_test_support.h"

#include "managed_test/managed_test_open_cases.h"

#include "managed_test/managed_test_gpu_cases.h"

#include "managed_test/managed_test_multi_cases.h"

#include "managed_test/managed_test_range_cases.h"

#include "managed_test/managed_test_close_cases.h"

#include "managed_test/managed_test_fault_cases.h"

#include "managed_test/managed_test_review_cases.h"

#include "managed_test/managed_test_followup_cases.h"

#include "managed_test/managed_test_gate_cases.h"

#include "managed_test/managed_test_lock_cases.h"

#define MANAGED_TESTS(X, N)						\
	X("open", test_no_transport)					\
	X("open", test_open_order)					\
	X("open", test_open_arguments)					\
	X("open", test_open_node_missing)				\
	X("open", test_open_step_failures)				\
	X("open", test_status_translation)				\
	X("gpu", test_gpu_order)					\
	X("gpu", test_gpu_failures)					\
	X("gpu", test_gpu_refusals)					\
	X("gpu", test_handover)						\
	X("gpu", test_chan_register)					\
	X("gpu", test_chan_bounds)					\
	X("gpu", test_ownership)					\
	X("gpu", test_list_order)					\
	X("gpu", test_handover_kinds)					\
	X("gpu", test_add_rollback_message)				\
	X("range", test_three_gpus)					\
	X("range", test_alloc_basic)					\
	X("range", test_alloc_invalid)					\
	X("range", test_alloc_overflow)					\
	X("range", test_alloc_collisions)				\
	X("range", test_alloc_failures)					\
	X("range", test_free_cases)					\
	X("range", test_multi_gpu)					\
	X("range", test_coexist)					\
	X("close", test_close_order)					\
	X("close", test_close_repeated)					\
	X("close", test_close_failures)					\
	X("close", test_close_drain)					\
	X("close", test_client_close_first)				\
	X("close", test_chan_destroy)					\
	X("close", test_child_close)					\
	X("fault", test_fake_order)					\
	X("fault", test_fake_ranges)					\
	X("fault", test_fake_node)					\
	X("fault", test_core_nomem)					\
	X("review", test_close_message)					\
	X("review", test_close_query)					\
	X("review", test_messages)					\
	X("review", test_sizes_and_children)				\
	X("review", test_free_drains)					\
	X("review", test_remove_retry)					\
	X("review", test_release_races)					\
	X("review", test_dead_channel)					\
	X("review", test_references)					\
	X("followup", test_close_descriptor_failures)			\
	X("followup", test_unregister_drains)				\
	X("followup", test_alloc_clears_skip_message)			\
	X("followup", test_busy_module)					\
	X("followup", test_init_flags)					\
	X("followup", test_close_closed_message)			\
	X("followup", test_uuid_holds_client)				\
	X("followup", test_drain_gates_submits)				\
	X("followup", test_queued_submit_refused)			\
	X("followup", test_holds_are_counted)				\
	X("lock", test_snap_lock_order)					\
	X("lock", test_pin_holds_destroy)				\
	X("lock", test_pin_self_destroy)				\
	X("lock", test_close_waits_for_walker)			\
	X("lock", test_pin_nomem)

T_TABLE(tests, MANAGED_TESTS);

int
main(void)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("managed_test"));
}
