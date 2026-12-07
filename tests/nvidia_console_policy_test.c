/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "nvidia_console_test.h"

int
main(void)
{

	test_parse_enable();
	test_parse_mode();
	test_choose_mode();
	test_assign_heads();
	test_connector_name();
	test_pitch();
	test_rescan_policy();
	test_version_macros();
	test_slots();
	test_replay_after_refusal();
	test_lost_work();
	test_gate();
	test_gate_refusals();
	test_gate_threads();
	if (failures != 0) {
		printf("FAIL nvidia_console policy: %u failure(s)\n", failures);
		return (1);
	}
	printf("ok   nvidia_console policy behavior\n");
	return (0);
}
