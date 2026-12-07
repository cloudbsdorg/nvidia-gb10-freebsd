/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_drm_seat_mark_harness.c - user-space harness for the scanout mark
 * of nvidia-drm.ko (Track #2375).  The real nv_drm_cbsd_mark_scanout() is
 * cut out of the patched nvidia-drm-modeset.c (mark.inc) and run against
 * fakes of the DRM plane states and framebuffers.
 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>

typedef unsigned char NvBool;
#define NV_TRUE 1
#define NV_FALSE 0

#define MAX_FB_PLANES 4
#define MAX_STATE_PLANES 4
#define HARNESS_OBJECTS 8	/* the buffers the scenarios hand out */
#define PLANES_IN_UPDATE 3	/* a one-plane, a three-plane and a two-plane framebuffer */

struct drm_gem_object { int unused; };
struct nv_drm_gem_object {
	struct drm_gem_object base;
	NvBool cbsdScanout;
};
#define to_nv_gem_object(g) ((struct nv_drm_gem_object *)(g))

struct drm_format_info { int num_planes; };
struct drm_framebuffer {
	const struct drm_format_info *format;
	struct drm_gem_object *obj[MAX_FB_PLANES];
};
struct drm_plane { int unused; };
struct drm_plane_state { struct drm_framebuffer *fb; };

typedef struct {
	struct drm_plane planes[MAX_STATE_PLANES];
	struct drm_plane_state states[MAX_STATE_PLANES];
	int count;
} nv_drm_atomic_state_base_t;

#define for_each_new_plane_in_state(state, plane, pstate, i)		\
	for ((i) = 0; (i) < (state)->count &&				\
	    ((plane) = &(state)->planes[i], (pstate) = &(state)->states[i], 1); (i)++)

#include "mark.inc"

static int failures, checks;
#define CHECK(c, m) do { checks++; if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, m); failures++; } } while (0)

static struct nv_drm_gem_object obj[HARNESS_OBJECTS];
static const struct drm_format_info one = { 1 }, two = { 2 }, three = { 3 };

int
main(void)
{
	nv_drm_atomic_state_base_t st;
	struct drm_framebuffer fb1, fb2, fb3;
	int i;

	memset(obj, 0, sizeof(obj));
	memset(&st, 0, sizeof(st));
	fb1 = (struct drm_framebuffer){ &one, { &obj[0].base } };
	fb2 = (struct drm_framebuffer){ &three, { &obj[1].base, &obj[2].base, &obj[3].base } };
	fb3 = (struct drm_framebuffer){ &two, { &obj[4].base, NULL } };

	/* an update with no plane marks nothing */
	st.count = 0;
	nv_drm_cbsd_mark_scanout(&st);
	for (i = 0; i < HARNESS_OBJECTS; i++)
		CHECK(!obj[i].cbsdScanout, "an update without planes marks nothing");

	/* a plane with no framebuffer (a disabled plane) marks nothing and is skipped */
	st.count = 1;
	st.states[0].fb = NULL;
	nv_drm_cbsd_mark_scanout(&st);
	CHECK(!obj[0].cbsdScanout, "a disabled plane marks nothing");

	/* every object of every plane of every framebuffer is marked */
	st.count = PLANES_IN_UPDATE;
	st.states[0].fb = &fb1;
	st.states[1].fb = &fb2;
	st.states[2].fb = &fb3;
	nv_drm_cbsd_mark_scanout(&st);
	CHECK(obj[0].cbsdScanout, "the single object of a one-plane framebuffer");
	CHECK(obj[1].cbsdScanout && obj[2].cbsdScanout && obj[3].cbsdScanout,
	    "every object of a three-plane framebuffer");
	CHECK(obj[4].cbsdScanout, "the first object of a framebuffer with an empty second slot");
	CHECK(!obj[5].cbsdScanout && !obj[6].cbsdScanout && !obj[7].cbsdScanout,
	    "an object no plane shows stays unmarked");

	/* the mark is sticky: a later update that shows something else clears nothing */
	st.count = 1;
	st.states[0].fb = &fb1;
	obj[7].cbsdScanout = NV_FALSE;
	nv_drm_cbsd_mark_scanout(&st);
	CHECK(obj[1].cbsdScanout && obj[4].cbsdScanout, "an earlier mark is never cleared");

	/* slots past the plane count of the format are not read */
	memset(obj, 0, sizeof(obj));
	fb1.obj[1] = &obj[6].base;
	st.count = 1;
	st.states[0].fb = &fb1;
	nv_drm_cbsd_mark_scanout(&st);
	CHECK(obj[0].cbsdScanout && !obj[6].cbsdScanout, "only the planes of the format are marked");

	if (failures) {
		printf("seat mark harness: %d of %d checks failed\n", failures, checks);
		return 1;
	}
	printf("seat mark harness: %d checks passed\n", checks);
	return 0;
}
