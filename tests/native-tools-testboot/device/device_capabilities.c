/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * device_capabilities.c - the compute capabilities that libnvrm knows, as the library says them: one number (major * 10 + minor) a line,
 * for every (architecture, implementation) pair of the compiled registry.  device_target_test.sh judges the device programs for each of
 * these and compares the set with device/device_target_capabilities.txt; the set is read from the registry, never from the text of the
 * chip files (their rows change form: COMPUTE, COMPUTE_ALL, COMPUTE_MEASURED, COMPUTE_PAIR).  Built by device_target_programs.sh against
 * the libnvrm.a of the tree it is run on.
 */
#include <stdint.h>
#include <stdio.h>
#include "nvrm_chip.h"
enum { PAIR_WORDS = 2, MAX_PAIRS = 512, CAPABILITY_MAJOR_UNIT = 10 };

int
main(void)
{
	uint64_t pairs[MAX_PAIRS * PAIR_WORDS];
	unsigned n = nvrm_compute_pairs(pairs, sizeof(pairs) / sizeof(*pairs));

	for (unsigned i = 0; i + 1 < n; i += PAIR_WORDS) {
		uint32_t major, minor;
		if (nvrm_compute_capability_for(pairs[i], pairs[i + 1], &major, &minor))
			printf("%u\n", major * CAPABILITY_MAJOR_UNIT + minor);
	}
	return 0;
}
