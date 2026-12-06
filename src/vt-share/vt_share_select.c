/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

static const char retire_reason[] =
    "the GPU's own provider registered an output";

static int
vsc_selectable(const struct vsc_output *o)
{

	return (o->registered && !o->retired && !o->failed);
}

static int
vsc_listed(const struct vsc_config *cfg, const char *id)
{
	unsigned int i, count;

	count = cfg->noutputs;
	if (count > VSC_MAX_OUTPUTS)
		count = VSC_MAX_OUTPUTS;
	/* Time: O(configured output count). Space: O(1). */
	for (i = 0; i < count; i++) {
		if (strcmp(cfg->outputs[i], id) == 0)
			return (1);
	}
	return (0);
}

static int
vsc_connector_before(const struct vsc_output *a, const struct vsc_output *b)
{

	if (a->connector_order != b->connector_order)
		return (a->connector_order < b->connector_order);
	return (strcmp(a->id, b->id) < 0);
}

static void
vsc_select_reset(struct vsc_output *outs, unsigned int n)
{
	unsigned int i;

	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		outs[i].selected = 0;
		outs[i].primary = 0;
		outs[i].scale = 0;
		outs[i].off_x = 0;
		outs[i].off_y = 0;
		strcpy(outs[i].state, VSC_STATE_IDLE);
		if (outs[i].retired && strcmp(outs[i].reason, retire_reason) == 0) {
			outs[i].retired = 0;
			outs[i].reason[0] = '\0';
		}
	}
}

/* A firmware output is retired when its GPU's own provider has registered. */
static void
vsc_retire_shadowed(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n)
{
	unsigned int i, j;

	/* Time: O(n^2). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (!outs[i].firmware || outs[i].dev_key == NULL ||
		    (cfg->mode == VSC_MODE_LIST && vsc_listed(cfg, outs[i].id)))
			continue;
		for (j = 0; j < n; j++) {
			if (outs[j].registered && !outs[j].firmware &&
			    !outs[j].failed && outs[j].dev_key == outs[i].dev_key) {
				outs[i].retired = 1;
				strcpy(outs[i].reason, retire_reason);
				break;
			}
		}
	}
}

static void
vsc_select_by_mode(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n)
{
	unsigned int i;

	if (cfg->mode != VSC_MODE_ALL && cfg->mode != VSC_MODE_LIST)
		return;
	/* Time: O(n * configured outputs). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (!vsc_selectable(&outs[i]))
			continue;
		if (cfg->mode == VSC_MODE_ALL || vsc_listed(cfg, outs[i].id))
			outs[i].selected = 1;
	}
}

/* The primary output the configuration names, or -1. */
static int
vsc_primary_named(const struct vsc_config *cfg, const struct vsc_output *outs,
    unsigned int n)
{
	unsigned int i;

	if (cfg->primary[0] == '\0' || strcmp(cfg->primary, VSC_PRIMARY_FIRMWARE) == 0)
		return (-1);
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (vsc_selectable(&outs[i]) &&
		    strcmp(outs[i].id, cfg->primary) == 0)
			return ((int)i);
	}
	return (-1);
}

enum vsc_primary_class {
	VSC_PRIMARY_CLASS_FIRMWARE_OUTPUT,
	VSC_PRIMARY_CLASS_FIRMWARE_GPU
};

/* The first selectable output of a class in connector order, or -1. */
static int
vsc_primary_of_class(const struct vsc_output *outs, unsigned int n,
    enum vsc_primary_class class)
{
	unsigned int i;
	int candidate, member;

	candidate = -1;
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		member = class == VSC_PRIMARY_CLASS_FIRMWARE_OUTPUT ?
		    outs[i].firmware : outs[i].firmware_gpu;
		if (!vsc_selectable(&outs[i]) || !member)
			continue;
		if (candidate < 0 || vsc_connector_before(&outs[i],
		    &outs[candidate]))
			candidate = (int)i;
	}
	return (candidate);
}

/* The selectable output with the lowest id, or -1. */
static int
vsc_primary_lowest_id(const struct vsc_output *outs, unsigned int n)
{
	unsigned int i;
	int lowest;

	lowest = -1;
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (!vsc_selectable(&outs[i]))
			continue;
		if (lowest < 0 || strcmp(outs[i].id, outs[lowest].id) < 0)
			lowest = (int)i;
	}
	return (lowest);
}

static int
vsc_primary_pick(const struct vsc_config *cfg, const struct vsc_output *outs,
    unsigned int n)
{
	int primary;

	primary = vsc_primary_named(cfg, outs, n);
	if (primary < 0)
		primary = vsc_primary_of_class(outs, n,
		    VSC_PRIMARY_CLASS_FIRMWARE_OUTPUT);
	if (primary < 0)
		primary = vsc_primary_of_class(outs, n,
		    VSC_PRIMARY_CLASS_FIRMWARE_GPU);
	if (primary < 0)
		primary = vsc_primary_lowest_id(outs, n);
	return (primary);
}

/* Sets each output's state word; returns the number that are live. */
static int
vsc_set_states(struct vsc_output *outs, unsigned int n)
{
	unsigned int i;
	int live;

	live = 0;
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (outs[i].failed)
			strcpy(outs[i].state, VSC_STATE_FAILED);
		else if (outs[i].retired)
			strcpy(outs[i].state, VSC_STATE_RETIRED);
		else if (outs[i].selected && outs[i].parked)
			strcpy(outs[i].state, VSC_STATE_PARKED);
		else if (outs[i].selected)
			strcpy(outs[i].state, VSC_STATE_LIVE);
		else
			strcpy(outs[i].state, VSC_STATE_IDLE);
		if (outs[i].selected && !outs[i].parked)
			live++;
	}
	return (live);
}

int
vsc_select(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n)
{
	int primary;

	if (cfg == NULL || (outs == NULL && n != 0))
		return (0);
	vsc_select_reset(outs, n);
	vsc_retire_shadowed(cfg, outs, n);
	vsc_select_by_mode(cfg, outs, n);
	primary = vsc_primary_pick(cfg, outs, n);
	if (primary >= 0) {
		outs[primary].primary = 1;
		if (cfg->mode == VSC_MODE_PRIMARY)
			outs[primary].selected = 1;
	}
	return (vsc_set_states(outs, n));
}

int
vsc_absent(const struct vsc_config *cfg, const struct vsc_output *outs,
    unsigned int n, vsc_absent_cb cb)
{
	unsigned int i, j, count, absent;
	int found;

	if (cfg == NULL || (outs == NULL && n != 0))
		return (0);
	count = cfg->noutputs;
	if (count > VSC_MAX_OUTPUTS)
		count = VSC_MAX_OUTPUTS;
	absent = 0;
	/* Time: O(configured outputs * n). Space: O(1). */
	for (i = 0; i < count; i++) {
		found = 0;
		for (j = 0; j < n; j++) {
			if (outs[j].registered && strcmp(outs[j].id, cfg->outputs[i]) == 0) {
				found = 1;
				break;
			}
		}
		if (!found) {
			absent++;
			if (cb != NULL)
				cb(cfg->outputs[i]);
		}
	}
	return ((int)absent);
}
