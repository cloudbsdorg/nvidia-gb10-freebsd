/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The image of a fat binary that a device loads, for the device the fake provider presents (CUDA_NATIVE_FAKE_PROFILE: ga106 is
 * sm_86, ad102 sm_89, gb206 sm_120): the cubin of the capability of the device, or PTX of its capability or of an older one, and
 * never an image made for another generation.  When no member fits, the load is refused by name: the error is NO_BINARY_FOR_GPU
 * and the reason names the device and the members.
 */
#include <cuda.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cncubin.h"
#include "cnfatbin.h"
#include "t.h"

enum {
	OLDEST_SM = 75, AMPERE_SM = 86, ADA_SM = 89, BLACKWELL_SM = 120, EMBEDDED_CAPACITY = 32768,
	PTX_MAJOR = 7, PTX_MINOR = 8, MEMBERS_MAX = 20, LONG_LIST = 14
};

static const uint8_t ptx_old[] = ".version 7.8\n.target sm_75\n.address_size 64\n.visible .entry kernel()\n{\n ret;\n}\n";
static const uint8_t ptx_new[] = ".version 7.8\n.target sm_120\n.address_size 64\n.visible .entry kernel()\n{\n ret;\n}\n";
static uint8_t embedded[EMBEDDED_CAPACITY];

struct set {
	struct cnfatbin_input in[MEMBERS_MAX];
	uint8_t *cubin[MEMBERS_MAX];
	unsigned n;
};

static void
add_ptx(struct set *set, unsigned sm, const uint8_t *text, size_t length)
{
	set->in[set->n++] = (struct cnfatbin_input){ CNFATBIN_KIND_PTX, sm, 0, text, length };
}

static void
add_ptx_suffixed(struct set *set, unsigned sm, char suffix, const uint8_t *text, size_t length)
{
	set->in[set->n++] = (struct cnfatbin_input){ CNFATBIN_KIND_PTX, sm, suffix, text, length };
}

static int
ends_with(const char *text, const char *tail)
{
	size_t n = strlen(text), t = strlen(tail);

	return (n >= t && strcmp(text + n - t, tail) == 0);
}

/* A cubin for the capability sm (a cubin the loader accepts for that device alone). */
static void
add_cubin(struct set *set, unsigned sm)
{
	struct cncubin_info info = { .compiler = "nvptx-compile", .ptx_major = PTX_MAJOR, .ptx_minor = PTX_MINOR };
	size_t length = 0;

	snprintf(info.arch, sizeof(info.arch), "sm_%u", sm);
	CHECK_EQ(cncubin_write(&info, NULL, 0, ptx_old, sizeof(ptx_old) - 1, &set->cubin[set->n], &length), CNCUBIN_OK);
	set->in[set->n] = (struct cnfatbin_input){ CNFATBIN_KIND_CUBIN, sm, 0, set->cubin[set->n], length };
	set->n++;
}

static CUresult
load(struct set *set)
{
	uint8_t *blob = NULL;
	size_t size = 0;
	CUmodule module = NULL;
	CUresult result = CUDA_ERROR_INVALID_IMAGE;

	CHECK_EQ(cnfatbin_write(set->in, set->n, &blob, &size), CNFATBIN_OK);
	if (blob != NULL && size <= sizeof(embedded)) {
		memcpy(embedded, blob, size);
		result = cuModuleLoadFatBinary(&module, embedded);
		if (module != NULL)
			CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	}
	cnfatbin_buffer_free(blob, size);
	for (unsigned i = 0; i < set->n; i++)
		free(set->cubin[i]);
	return (result);
}

/* The load fits the device or is refused by name: the reason has the device and the members. */
static void
expect(struct set *set, int device_sm, int fits, const char *what)
{
	CUresult result = load(set);
	const char *reason = cudaNativeFailureReason();
	char device[24];

	snprintf(device, sizeof(device), "(sm_%d)", device_sm);
	if (fits) {
		if (result != CUDA_SUCCESS)
			printf("# %s on sm_%d: %d, %s\n", what, device_sm, (int)result, reason);
		CHECK_EQ(result, CUDA_SUCCESS);
		return;
	}
	if (result != CUDA_ERROR_NO_BINARY_FOR_GPU || strstr(reason, device) == NULL || strstr(reason, "holds [") == NULL ||
	    strstr(reason, "another generation") == NULL)
		printf("# %s on sm_%d: %d, '%s'\n", what, device_sm, (int)result, reason);
	CHECK_EQ(result, CUDA_ERROR_NO_BINARY_FOR_GPU);
	CHECK(strstr(reason, device) != NULL);
	CHECK(strstr(reason, "holds [") != NULL);
	CHECK(strstr(reason, "another generation") != NULL);
}

/*
 * What NVIDIA's public documentation says of the images, quoted from "CUDA Programming Guide", 1.3.4 (Binary Compatibility and PTX
 * Compatibility, docs.nvidia.com/cuda/cuda-programming-guide/01-introduction/cuda-platform.html):
 *
 *   "within a major version of compute capability, GPUs with minor compute capability greater than or equal to the targeted version
 *    of cubin can load and execute that cubin. [...] NVIDIA GPUs are not binary compatible between major compute capability
 *    versions."
 *   "that PTX can be JIT compiled at application runtime for any compute capability equal or higher to the compute capability of
 *    the PTX code."
 *
 * The rule of cnfatbin_select is narrower than the first sentence on purpose (a cubin of ours is for the capability it was made for:
 * the promise is "only for binaries created by NVIDIA tools such as nvcc"), and it is the second sentence for PTX.  Over every
 * capability of the chip tables as cubin and as card, a cubin is chosen only where the first sentence allows it, PTX only for a card
 * of its capability or higher, and with the set that the BLAS libraries carry (cubins 75, 86, 120 and 121, PTX 75) no card of the
 * tables is left without an image.
 */
static const unsigned tables[] = { 75, 80, 86, 87, 89, 90, 100, 120, 121 };

static int
doc_allows_cubin(unsigned cubin, unsigned card)
{
	return (cubin / 10 == card / 10 && card % 10 >= cubin % 10);
}

static void
check_documented_rule(void)
{
	static const unsigned shipped_cubins[] = { 75, 86, 120, 121 };
	struct cnfatbin_candidate one[2], set[5];

	for (size_t c = 0; c < sizeof(tables) / sizeof(tables[0]); c++) {
		for (size_t d = 0; d < sizeof(tables) / sizeof(tables[0]); d++) {
			size_t chosen;

			one[0] = (struct cnfatbin_candidate){ 1, tables[c], 0 };
			one[1] = (struct cnfatbin_candidate){ 0, tables[c], 0 };
			chosen = cnfatbin_select(one, 1, tables[d]);
			CHECK(chosen == CNFATBIN_NO_CANDIDATE || doc_allows_cubin(tables[c], tables[d]));
			CHECK((chosen == 0) == (c == d));
			chosen = cnfatbin_select(one + 1, 1, tables[d]);
			CHECK((chosen == 0) == (tables[c] <= tables[d]));
		}
	}
	for (size_t i = 0; i < 4; i++)
		set[i] = (struct cnfatbin_candidate){ 1, shipped_cubins[i], 0 };
	set[4] = (struct cnfatbin_candidate){ 0, OLDEST_SM, 0 };
	for (size_t d = 0; d < sizeof(tables) / sizeof(tables[0]); d++) {
		size_t chosen = cnfatbin_select(set, 5, tables[d]);
		int own = tables[d] == 75 || tables[d] == 86 || tables[d] == 120 || tables[d] == 121;

		CHECK(chosen != CNFATBIN_NO_CANDIDATE);
		/* a cubin for the cards that have one, the PTX of sm_75 for the others */
		CHECK(own ? (chosen < 4 && set[chosen].sm == tables[d]) : chosen == 4);
	}
}

/* The refusal says why a PTX is no image, and its advice at the end is never cut (#3071 review): a suffixed target is for its exact
 * capability and no other card, an older or equal capability of the device is the card's own, and a long list of members is shortened
 * by the list and not by the advice. */
static void
reasons_in_words(int sm)
{
	static const char advice[] = "and never an image of another generation";
	struct set set;
	CUresult result;

	/* PTX of sm_75a on a card that is not sm_75: for exactly that capability */
	memset(&set, 0, sizeof(set));
	add_ptx_suffixed(&set, OLDEST_SM, 'a', ptx_old, sizeof(ptx_old) - 1);
	result = load(&set);
	CHECK_EQ(result, sm == OLDEST_SM ? CUDA_SUCCESS : CUDA_ERROR_NO_BINARY_FOR_GPU);
	if (sm != OLDEST_SM) {
		CHECK(strstr(cudaNativeFailureReason(), "exactly that capability") != NULL);
		CHECK(strstr(cudaNativeFailureReason(), "ptx sm_75a") != NULL);
		CHECK(strstr(cudaNativeFailureReason(), "newer capability") == NULL);
		CHECK(ends_with(cudaNativeFailureReason(), advice));
	}
	/* a newer PTX says so */
	memset(&set, 0, sizeof(set));
	add_ptx(&set, 130, ptx_new, sizeof(ptx_new) - 1);
	CHECK_EQ(load(&set), CUDA_ERROR_NO_BINARY_FOR_GPU);
	CHECK(strstr(cudaNativeFailureReason(), "is for a newer capability") != NULL);
	CHECK(ends_with(cudaNativeFailureReason(), advice));
	/* many members: the list is cut with "...", the advice stays */
	memset(&set, 0, sizeof(set));
	for (unsigned i = 0; i < LONG_LIST; i++)
		add_cubin(&set, 30 + i * 2 == (unsigned)sm ? 31 : 30 + i * 2);
	add_ptx_suffixed(&set, OLDEST_SM, 'a', ptx_old, sizeof(ptx_old) - 1);
	add_ptx(&set, 130, ptx_new, sizeof(ptx_new) - 1);
	CHECK_EQ(load(&set), CUDA_ERROR_NO_BINARY_FOR_GPU);
	CHECK(strstr(cudaNativeFailureReason(), "...") != NULL);
	CHECK(ends_with(cudaNativeFailureReason(), advice));
	CHECK(strstr(cudaNativeFailureReason(), "exactly that capability") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "is for a newer capability") != NULL);
}

int
main(void)
{
	CUcontext context;
	int major = 0, minor = 0, sm;
	struct set set;

	check_documented_rule();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetAttribute(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetAttribute(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 0), CUDA_SUCCESS);
	sm = major * 10 + minor;

	/* PTX of the oldest capability runs on every card. */
	memset(&set, 0, sizeof(set));
	add_ptx(&set, OLDEST_SM, ptx_old, sizeof(ptx_old) - 1);
	expect(&set, sm, 1, "ptx of the oldest capability");

	/* PTX of a newer capability does not run on an older card: it is refused by name. */
	memset(&set, 0, sizeof(set));
	add_ptx(&set, BLACKWELL_SM, ptx_new, sizeof(ptx_new) - 1);
	expect(&set, sm, sm >= BLACKWELL_SM, "ptx of sm_120");

	/* The older PTX is the one a card takes when the newer is not for it. */
	memset(&set, 0, sizeof(set));
	add_ptx(&set, BLACKWELL_SM, ptx_new, sizeof(ptx_new) - 1);
	add_ptx(&set, OLDEST_SM, ptx_old, sizeof(ptx_old) - 1);
	expect(&set, sm, 1, "ptx of sm_120 and of sm_75");

	/* A cubin is for one capability: another card does not take it, not even of the same family. */
	memset(&set, 0, sizeof(set));
	add_cubin(&set, AMPERE_SM);
	expect(&set, sm, sm == AMPERE_SM, "cubin of sm_86");
	memset(&set, 0, sizeof(set));
	add_cubin(&set, ADA_SM);
	expect(&set, sm, sm == ADA_SM, "cubin of sm_89");
	memset(&set, 0, sizeof(set));
	add_cubin(&set, BLACKWELL_SM);
	expect(&set, sm, sm == BLACKWELL_SM, "cubin of sm_120");

	/* One library for the three: the cubin of each card and the oldest PTX; every card finds its own. */
	memset(&set, 0, sizeof(set));
	add_cubin(&set, AMPERE_SM);
	add_cubin(&set, ADA_SM);
	add_cubin(&set, BLACKWELL_SM);
	add_ptx(&set, AMPERE_SM, ptx_old, sizeof(ptx_old) - 1);
	expect(&set, sm, 1, "cubins of sm_86, sm_89 and sm_120 with the PTX of sm_86");
	reasons_in_words(sm);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
	return (t_done("native fat binary images of the generations"));
}
