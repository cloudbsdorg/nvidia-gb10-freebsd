/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The launch with attributes.  A launch of this library is synchronous and
 * runs on one multiprocessor array of one device, so an attribute that only
 * advises the hardware (a priority, a window of the cache, a policy of
 * synchronization, the serialization of the next launch) changes nothing the
 * program can see and is accepted and ignored; an attribute that asks for
 * more than a launch does here (a cooperative grid, a cluster of blocks, an
 * event the launch signals) is refused with its name.  The launch itself is
 * cuLaunchKernel.
 */
#include <stddef.h>

#include "cuda_internal.h"

/* The shape of a cluster of one block: the only one a launch here has. */
#define CLUSTER_ONE	1U

/* What the library does with an attribute. */
enum attribute_rule {
	RULE_IGNORE,		/* advice: taken, changes nothing */
	RULE_COOPERATIVE,	/* taken when it asks for nothing */
	RULE_CLUSTER,		/* taken when the cluster is one block */
	RULE_EVENT,		/* refused: no event is signalled */
	RULE_NODE		/* refused: no kernel node */
};

static const struct {
	CUlaunchAttributeID id;
	enum attribute_rule rule;
} rules[] = {
	{ CU_LAUNCH_ATTRIBUTE_IGNORE, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_ACCESS_POLICY_WINDOW, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_COOPERATIVE, RULE_COOPERATIVE },
	{ CU_LAUNCH_ATTRIBUTE_SYNCHRONIZATION_POLICY, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_CLUSTER_DIMENSION, RULE_CLUSTER },
	{ CU_LAUNCH_ATTRIBUTE_CLUSTER_SCHEDULING_POLICY_PREFERENCE, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_STREAM_SERIALIZATION, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_EVENT, RULE_EVENT },
	{ CU_LAUNCH_ATTRIBUTE_PRIORITY, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN_MAP, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN, RULE_IGNORE },
	{ CU_LAUNCH_ATTRIBUTE_PREFERRED_CLUSTER_DIMENSION, RULE_CLUSTER },
	{ CU_LAUNCH_ATTRIBUTE_LAUNCH_COMPLETION_EVENT, RULE_EVENT },
	{ CU_LAUNCH_ATTRIBUTE_DEVICE_UPDATABLE_KERNEL_NODE, RULE_NODE },
	{ CU_LAUNCH_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, RULE_IGNORE }
};

static CUresult
attribute_refuse(const char *reason)
{
	cuda_reason_set(reason);
	return (CUDA_ERROR_NOT_SUPPORTED);
}

/* One attribute of a launch: accepted, ignored or refused. */
static CUresult
attribute_check(const CUlaunchAttribute *attribute)
{
	const CUlaunchAttributeValue *value = &attribute->value;
	size_t i;

	/* Time: O(rules); Space: O(1). */
	for (i = 0; i < sizeof(rules) / sizeof(rules[0]); i++)
		if (rules[i].id == attribute->id)
			break;
	if (i == sizeof(rules) / sizeof(rules[0])) {
		cuda_reason_set("the launch attribute is not one of the "
		    "CUlaunchAttributeID values");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	switch (rules[i].rule) {
	case RULE_IGNORE:
		return (CUDA_SUCCESS);
	case RULE_COOPERATIVE:
		if (value->cooperative == 0)
			return (CUDA_SUCCESS);
		return (attribute_refuse("a cooperative launch is not "
		    "implemented: CU_LAUNCH_ATTRIBUTE_COOPERATIVE must be zero"));
	case RULE_CLUSTER:
		if (value->clusterDim.x == CLUSTER_ONE &&
		    value->clusterDim.y == CLUSTER_ONE &&
		    value->clusterDim.z == CLUSTER_ONE)
			return (CUDA_SUCCESS);
		return (attribute_refuse("thread block clusters are not "
		    "implemented: the cluster dimension must be 1, 1, 1"));
	case RULE_EVENT:
		return (attribute_refuse("a launch signals no event: "
		    "record an event on the stream after the launch"));
	case RULE_NODE:
		break;
	}
	return (attribute_refuse("kernel nodes of graphs are not "
	    "implemented"));
}

CUresult
cuLaunchKernelEx(const CUlaunchConfig *config, CUfunction f,
    void **kernelParams, void **extra)
{
	CUresult result;
	unsigned int i;

	if (config == NULL) {
		cuda_reason_set("the launch configuration is null");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	if (config->numAttrs != 0 && config->attrs == NULL) {
		cuda_reason_set("the launch names attributes and has no list of "
		    "them");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	for (i = 0; i < config->numAttrs; i++) {
		result = attribute_check(&config->attrs[i]);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (cuLaunchKernel(f, config->gridDimX, config->gridDimY,
	    config->gridDimZ, config->blockDimX, config->blockDimY,
	    config->blockDimZ, config->sharedMemBytes, config->hStream,
	    kernelParams, extra));
}
