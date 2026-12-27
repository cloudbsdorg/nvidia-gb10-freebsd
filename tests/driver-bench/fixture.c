// SPDX-License-Identifier: BSD-2-Clause
#include "api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define DECL(name, args) int name args;
API(DECL)
static int planted(const char *s)
{
	return getenv("FAULT") && !strcmp(getenv("FAULT"), s);
}
int cuInit(unsigned flags)
{
	return flags;
}
int cuDeviceGet(int *dev, int ordinal)
{
	*dev = ordinal;
	return ordinal;
}
static const char *const addresses[] = {"0000:0d:00.0", "0000:0d:01.0"};
int cuDeviceGetByPCIBusId(int *dev, const char *bus)
{
	for (size_t i = 0; i < sizeof(addresses) / sizeof(*addresses); i++) {
		if (!strcmp(addresses[i], bus)) {
			*dev = i;
			return 0;
		}
	}
	return 1;
}
int cuDeviceGetName(char *name, int len, int dev)
{
	(void)dev;
	return snprintf(name, len, "NVIDIA Test Graphics Adapter") >= len;
}
int cuDeviceGetPCIBusId(char *bus, int len, int dev)
{
	return snprintf(bus, len, "%s", addresses[dev]) >= len;
}
static char token;
int cuDevicePrimaryCtxRetain(handle *ctx, int dev)
{
	(void)dev;
	*ctx = &token;
	return 0;
}
int cuCtxSetCurrent(handle ctx)
{
	return ctx != &token;
}
int cuDevicePrimaryCtxRelease_v2(int dev)
{
	(void)dev;
	return 0;
}
int cuLinkCreate_v2(unsigned n, int *opt, void **v, handle *out)
{
	*out = &token;
	return n || opt || v;
}
int cuLinkAddData_v2(handle link, int type, void *data, size_t size,
		     const char *name, unsigned n, int *opt, void **v)
{
	return link != &token || type != ptx_input || !size || !name || n ||
	       opt || v || !strstr(data, ".entry affine(");
}
int cuLinkComplete(handle link, void **image, size_t *size)
{
	*image = "fixture";
	*size = sizeof("fixture");
	return link != &token;
}
int cuLinkDestroy(handle link)
{
	return link != &token;
}
int cuModuleLoadData(handle *out, const void *data)
{
	*out = &token;
	return strcmp(data, "fixture");
}
int cuModuleGetFunction(handle *out, handle module, const char *name)
{
	*out = module;
	return strcmp(name, "affine");
}
int cuMemAlloc_v2(device_ptr *p, size_t size)
{
	*p = (device_ptr)malloc(size);
	return !*p;
}
int cuMemFree_v2(device_ptr p)
{
	free((void *)p);
	return !p;
}
int cuMemcpyHtoD_v2(device_ptr p, const void *src, size_t n)
{
	return memcpy((void *)p, src, n) != (void *)p;
}
int cuMemcpyDtoH_v2(void *dst, device_ptr p, size_t n)
{
	return memcpy(dst, (void *)p, n) != dst;
}
int cuMemcpyDtoD_v2(device_ptr dst, device_ptr src, size_t n)
{
	if (dst == src || !n)
		return 1;
	memcpy((void *)dst, (void *)src, n);
	if (planted("byte"))
		((char *)dst)[n - 1] ^= 1;
	return !src;
}
static unsigned sequence, completed;
int cuEventCreate(handle *event, unsigned flags)
{
	*event = calloc(1, sizeof(unsigned));
	return !*event || flags != disable_timing;
}
int cuEventRecord(handle event, handle stream)
{
	*(unsigned *)event = ++sequence;
	if (!planted("missing") && !(sequence > 1 && planted("stale")))
		completed = sequence;
	return stream != NULL;
}
int cuEventQuery(handle event)
{
	unsigned want = *(unsigned *)event;
	if (want && completed >= want)
		return 0;
	static int warned;
	if (completed && !warned++)
		fprintf(stderr, "stale point %u\n", completed);
	return not_ready;
}
int cuEventDestroy_v2(handle event)
{
	free(event);
	return !event;
}
int cuLaunchKernelEx(const CUlaunchConfig *c, handle f, void **args,
		     void **extra)
{
	if (!c || f != &token || !args || extra || c->sharedMemBytes ||
	    c->hStream || c->attrs || c->numAttrs)
		return 1;
	if (c->gridDimY != 1 || c->gridDimZ != 1 || c->blockDimY != 1 ||
	    c->blockDimZ != 1)
		return 1;
	enum { count = 1 << 20, block = 256 };
	if (c->gridDimX != count / block || c->blockDimX != block)
		return 1;
	float *data = (float *)*(device_ptr *)args[0];
	unsigned n = *(unsigned *)args[1];
	for (unsigned i = 0; i < count; i++)
		data[i] = 2 * data[i] + 2 + n;
	if (planted("element"))
		((unsigned char *)data)[count * sizeof(float) - 1] ^= 1;
	return 0;
}
