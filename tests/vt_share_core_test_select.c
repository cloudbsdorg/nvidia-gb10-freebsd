/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

static char absent_seen[VSC_MAX_OUTPUTS][VSC_ID_MAX];

static unsigned int absent_seen_count;

static void
absent_callback(const char *id)
{

	if (absent_seen_count < VSC_MAX_OUTPUTS)
		snprintf(absent_seen[absent_seen_count], VSC_ID_MAX, "%s", id);
	absent_seen_count++;
}

void
test_absent(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output outs[2];

	vsc_config_default(&cfg);
	CHECK(vsc_parse_mode(&cfg, "list") == 0, "list mode for absent");
	CHECK(vsc_parse_outputs(&cfg,
	    "pci0:0:0:0/a,pci0:0:0:0/missing,pci0:0:0:0/b") == 0,
	    "list for absent");
	outs[0] = make_output("pci0:0:0:0/a");
	outs[1] = make_output("pci0:0:0:0/b");
	absent_seen_count = 0;
	CHECK(vsc_absent(&cfg, outs, 2, absent_callback) == 1, "one absent id");
	CHECK(absent_seen_count == 1 &&
	    strcmp(absent_seen[0], "pci0:0:0:0/missing") == 0,
	    "absent callback receives id");
	CHECK(vsc_absent(&cfg, outs, 2, NULL) == 1, "absent without callback");
	outs[1].registered = 0;
	CHECK(vsc_absent(&cfg, outs, 2, NULL) == 2,
	    "unregistered matching output is absent");
	group_ok(before, "absent id reporting");
}

void
test_selection_basic(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output outs[8];
	struct vsc_output *o;
	unsigned int i;
	char id[VSC_ID_MAX];

	vsc_config_default(&cfg);
	CHECK(vsc_select(&cfg, NULL, 0) == 0, "zero outputs");
	outs[0] = make_output("pci0:0:0:0/a");
	CHECK(vsc_select(&cfg, outs, 1) == 1 && outs[0].selected &&
	    outs[0].primary && strcmp(outs[0].state, "live") == 0,
	    "one output is live and primary");

	outs[0] = make_output("pci0:0:0:0/c");
	outs[1] = make_output("pci0:0:0:0/a");
	outs[2] = make_output("pci0:0:0:0/b");
	outs[2].firmware = 1;
	CHECK(vsc_select(&cfg, outs, 3) == 3, "three outputs live");
	CHECK(outs[2].primary && !outs[0].primary && !outs[1].primary,
	    "firmware output primary");
	/* Time: O(output count). Space: O(1). */
	for (i = 0; i < 3; i++)
		CHECK(outs[i].selected && strcmp(outs[i].state, "live") == 0,
		    "all three selected");

	/* Time: O(output count). Space: O(1). */
	for (i = 0; i < 8; i++) {
		snprintf(id, sizeof(id), "pci0:0:0:0/c%u", 7 - i);
		outs[i] = make_output(id);
	}
	CHECK(vsc_select(&cfg, outs, 8) == 8, "eight outputs live");
	o = find_output(outs, 8, "pci0:0:0:0/c0");
	CHECK(o != NULL && o->primary, "lexically first id is primary, not index 0");

	outs[0] = make_output("pci0:0:0:0/a");
	outs[1] = make_output("pci0:0:0:0/b");
	CHECK(vsc_parse_mode(&cfg, "primary") == 0, "primary-only mode");
	CHECK(vsc_parse_primary(&cfg, "pci0:0:0:0/b") == 0, "explicit selection");
	CHECK(vsc_select(&cfg, outs, 2) == 1 && !outs[0].selected &&
	    outs[1].selected && outs[1].primary &&
	    strcmp(outs[0].state, "idle") == 0 &&
	    strcmp(outs[1].state, "live") == 0, "primary-only selection");

	vsc_config_default(&cfg);
	outs[0] = make_output("pci0:0:0:0/a");
	outs[0].parked = 1;
	outs[1] = make_output("pci0:0:0:0/b");
	outs[1].failed = 1;
	outs[2] = make_output("pci0:0:0:0/c");
	outs[2].registered = 0;
	CHECK(vsc_select(&cfg, outs, 3) == 0, "parked, failed and unregistered not live");
	CHECK(strcmp(outs[0].state, "parked") == 0 && outs[0].selected,
	    "parked state");
	CHECK(strcmp(outs[1].state, "failed") == 0 && !outs[1].selected,
	    "failed state");
	CHECK(strcmp(outs[2].state, "idle") == 0 && !outs[2].selected,
	    "unregistered idle state");
	group_ok(before, "selection sizes, primary mode and states");
}

void
test_selection_retire(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output outs[2];
	int gpu_a, gpu_b;

	vsc_config_default(&cfg);
	outs[0] = make_output("efi/efifb");
	outs[0].firmware = 1;
	outs[0].dev_key = &gpu_a;
	outs[1] = make_output("pci0:0:0:0/a");
	outs[1].dev_key = &gpu_a;
	outs[1].firmware_gpu = 1;
	CHECK(vsc_select(&cfg, outs, 2) == 1, "same-GPU firmware retired");
	CHECK(outs[0].retired && !outs[0].selected &&
	    strcmp(outs[0].state, "retired") == 0 &&
	    strcmp(outs[0].reason, "the GPU's own provider registered an output") == 0,
	    "retire reason and state");
	CHECK(outs[1].selected && outs[1].primary, "replacement becomes primary");

	outs[0] = make_output("efi/efifb");
	outs[0].firmware = 1;
	outs[0].dev_key = &gpu_a;
	outs[1] = make_output("pci0:0:0:0/a");
	outs[1].dev_key = &gpu_b;
	CHECK(vsc_select(&cfg, outs, 2) == 2 && !outs[0].retired &&
	    outs[0].primary, "firmware kept on another GPU");

	outs[1].dev_key = &gpu_a;
	outs[1].registered = 0;
	CHECK(vsc_select(&cfg, outs, 2) == 1 && !outs[0].retired,
	    "unregistered provider does not retire firmware");
	outs[1].registered = 1;
	outs[1].failed = 1;
	CHECK(vsc_select(&cfg, outs, 2) == 1 && !outs[0].retired,
	    "failed provider does not retire firmware");

	outs[1] = make_output("pci0:0:0:0/a");
	outs[1].dev_key = &gpu_a;
	CHECK(vsc_parse_mode(&cfg, "list") == 0, "list keeps firmware");
	CHECK(vsc_parse_outputs(&cfg, "efi/efifb") == 0, "list names firmware");
	CHECK(vsc_select(&cfg, outs, 2) == 1 && !outs[0].retired &&
	    outs[0].selected && outs[0].primary && !outs[1].selected,
	    "listed firmware output is not retired");
	group_ok(before, "firmware retirement rules");
}

void
test_selection_firmware_gpu(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output outs[4];

	vsc_config_default(&cfg);
	outs[0] = make_output("pci0:0:0:0/other-a");
	outs[1] = make_output("pci0:0:0:0/other-b");
	outs[2] = make_output("pci0:0:0:0/gpu-second");
	outs[2].firmware_gpu = 1;
	outs[2].connector_order = 2;
	outs[3] = make_output("pci0:0:0:0/gpu-first");
	outs[3].firmware_gpu = 1;
	outs[3].connector_order = 1;
	CHECK(vsc_select(&cfg, outs, 4) == 4, "firmware-GPU outputs all live");
	CHECK(!outs[2].primary && outs[3].primary,
	    "lowest connector order wins at a high array position");
	group_ok(before, "firmware GPU primary priority");
}

void
test_selection_permutations(void)
{
	unsigned int before = failures;
	struct vsc_config cfg;
	struct vsc_output base[3], outs[3];
	unsigned int i, j, k, p;
	struct vsc_output *a, *b, *c;

	base[0] = make_output("pci0:0:0:0/a");
	base[0].firmware_gpu = 1;
	base[0].connector_order = 2;
	base[1] = make_output("pci0:0:0:0/b");
	base[1].firmware_gpu = 1;
	base[1].connector_order = 1;
	base[2] = make_output("pci0:0:0:0/c");
	base[2].failed = 1;
	/* Time: O(6 * output count); all six permutations. Space: O(output count). */
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++) {
			for (k = 0; k < 3; k++) {
				if (i == j || i == k || j == k)
					continue;
				vsc_config_default(&cfg);
				outs[0] = base[i];
				outs[1] = base[j];
				outs[2] = base[k];
				p = (i * 100 + j * 10 + k);
				CHECK(vsc_select(&cfg, outs, 3) == 2,
				    "permutation live count");
				a = find_output(outs, 3, "pci0:0:0:0/a");
				b = find_output(outs, 3, "pci0:0:0:0/b");
				c = find_output(outs, 3, "pci0:0:0:0/c");
				CHECK(a != NULL && b != NULL && c != NULL,
				    "permutation lookup");
				if (a == NULL || b == NULL || c == NULL)
					continue;
				CHECK(b->primary && !a->primary && !c->primary,
				    "permutation-independent primary");
				CHECK(a->selected && b->selected && !c->selected &&
				    strcmp(a->state, "live") == 0 &&
				    strcmp(b->state, "live") == 0 &&
				    strcmp(c->state, "failed") == 0,
				    "permutation-independent states");
				(void)p;
			}
		}
	}
	group_ok(before, "all six output permutations");
}
