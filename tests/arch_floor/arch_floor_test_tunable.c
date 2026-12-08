/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_tunable.c - the loader tunable and the verdict of the overflow
 */
/*
 * hw.nvidia.enforce_floor is a loader tunable: the module registers it when
 * it loads (the fake records the registration before main runs, as the
 * loader reads the environment before any probe), and the variable it sets
 * is the one the probe reads and the sysctl shows.
 */
static void
test_tunable(void)
{
	struct _device *dev;
	int *tunable = find_tunable("hw.nvidia.enforce_floor");

	check_true(tunable != NULL,
	    "hw.nvidia.enforce_floor is registered as a loader tunable");
	if (tunable == NULL)
		return;
	check_true(tunable == find_oid("enforce_floor")->int_ptr,
	    "the loader tunable sets the variable the sysctl shows");
	check_true(find_tunable("hw.nvidia.no_such_tunable") == NULL,
	    "an unknown tunable is not registered");
	*tunable = 0;
	dev = make_dev(0x10de, 0x1e84, 76, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("a tunable of 0 lets a below-floor GPU attach",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), 0);
	*tunable = 1;
	check_int("a tunable of 1 refuses the same GPU",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	release_dev(dev);
}

/*
 * A location past the published list keeps its verdict: the 17th refused
 * GPU is counted, and a re-probe of it with another verdict is recorded
 * and logged.
 */
static void
test_overflow_verdict(void)
{
	struct _device *dev[NV_ARCH_FLOOR_MAX_FLAGGED + 2];
	int i, before_count, before_log;

	before_count = get_int("flagged_count");
	before_log = fake_log_count;
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED + 2; i++) {
		dev[i] = make_dev(0x10de, 0x1e84, 60 + i, 0, 0, 0x164000a1,
		    BOOT42(0x16, 4), PCIM_CMD_MEMEN);
		/* the ones past the published list are unreadable */
		if (i >= NV_ARCH_FLOOR_MAX_FLAGGED)
			dev[i]->alloc_fails = 1;
		check_int("the overflow device refused", probe(dev[i], "NVIDIA T"),
		    ENXIO);
	}
	check_int("every overflow device counted", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 2);
	check_int("the published list is bounded", count_lines(get_flagged()),
	    NV_ARCH_FLOOR_MAX_FLAGGED);
	/* the 17th device: its verdict changes, and the change is logged */
	dev[NV_ARCH_FLOOR_MAX_FLAGGED]->alloc_fails = 0;
	check_int("the 17th device refused again",
	    probe(dev[NV_ARCH_FLOOR_MAX_FLAGGED], "NVIDIA T"), ENXIO);
	check_int("the changed verdict of the 17th device is logged",
	    fake_log_count, before_log + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	/* the 17th device was in the table: it is not counted a second time
	 * (a table of the published size only would count it again) */
	check_int("the 17th device is not counted twice", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 2);
	/* and a third probe with the same verdict logs nothing: the verdict
	 * was stored, not forgotten */
	check_int("the 17th device refused a third time",
	    probe(dev[NV_ARCH_FLOOR_MAX_FLAGGED], "NVIDIA T"), ENXIO);
	check_int("the same verdict of the 17th device is not logged again",
	    fake_log_count, before_log + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	check_has("the changed verdict is below-floor", last_log(),
	    "is TU10x");
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED + 2; i++)
		release_dev(dev[i]);
}
