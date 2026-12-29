// SPDX-License-Identifier: BSD-2-Clause
#include "api.h"
#include "common.h"
#include <dlfcn.h>
#define DECL(name, args) static int(*name) args;
API(DECL)
#define LOAD(name, args)                                                       \
	name = dlsym(lib, #name);                                              \
	if (!name)                                                             \
		errx(1, "missing %s", #name);
#define CHECK(call)                                                            \
	do {                                                                   \
		int rc = (call);                                               \
		if (rc)                                                        \
			errx(1, "%s: CUDA %d", #call, rc);                     \
	} while (0)
static handle function;
static device_ptr src, dst;
static unsigned char *input, *output;

static void load(void)
{
	void *lib = dlopen(fixture ? "libfixture.so" : "libcuda.so.1",
			   RTLD_NOW | RTLD_LOCAL);
	if (!lib)
		errx(1, "%s", dlerror());
	API(LOAD)
}
#ifdef __FreeBSD__
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/pciio.h>
#include <fcntl.h>
#include <unistd.h>

static struct pci_match_conf gpu_match(unsigned domain, unsigned bus,
				      unsigned slot, unsigned function)
{
	return (struct pci_match_conf){
	    .pc_sel = {domain, bus, slot, function},
	    .pc_vendor = 0x10de,
	    .flags = PCI_GETCONF_MATCH_DOMAIN | PCI_GETCONF_MATCH_BUS |
		PCI_GETCONF_MATCH_DEV | PCI_GETCONF_MATCH_FUNC | PCI_GETCONF_MATCH_VENDOR
	};
}

static unsigned device_id(struct pci_match_conf match)
{
	struct pci_conf device;
	struct pci_conf_io query = {
	    .num_patterns = 1, .pat_buf_len = sizeof(match), .patterns = &match,
	    .match_buf_len = sizeof(device), .matches = &device
	};
	int fd = open("/dev/pci", O_RDONLY);
	if (fd < 0 || ioctl(fd, PCIOCGETCONF, &query) < 0)
		err(1, "query /dev/pci");
	close(fd);
	if (query.num_matches != 1 || query.status == PCI_GETCONF_ERROR ||
	    query.status == PCI_GETCONF_LIST_CHANGED)
		errx(1, "PCI device id");
	return device.pc_device;
}
#endif

static void identify(int gpu)
{
	char name[256], bus[pci_address_size], extra;
	unsigned id, domain, bus_number, slot, pci_function;
	enum { pci_fields = 4 };
	CHECK(cuDeviceGetName(name, sizeof(name), gpu));
	CHECK(cuDeviceGetPCIBusId(bus, sizeof(bus), gpu));
	if (sscanf(bus, "%8x:%2x:%2x.%1x%c", &domain, &bus_number, &slot,
		   &pci_function, &extra) != pci_fields)
		errx(1, "invalid CUDA PCI address");
	snprintf(bus, sizeof(bus), "%04x:%02x:%02x.%x", domain, bus_number,
		 slot, pci_function);
	if (fixture)
		id = 0x2d04;
	else {
#ifdef __FreeBSD__
		id = device_id(gpu_match(domain, bus_number, slot, pci_function));
#else
		char path[256];
		snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/device",
			 bus);
		FILE *f = fopen(path, "r");
		if (!f || fscanf(f, "%x", &id) != 1)
			errx(1, "PCI device id");
		fclose(f);
#endif
	}
	printf("10de:%04x %s\n", id, name);
	puts(bus);
}
static void compile(void)
{
	handle link, module;
	void *binary;
	size_t size;
	char ptx[65536] = {0};
	FILE *f = fopen("affine.ptx", "rb");
	if (!f)
		err(1, "PTX");
	size_t len = fread(ptx, 1, sizeof(ptx), f);
	if (!len || !feof(f))
		errx(1, "PTX length");
	fclose(f);
	CHECK(cuLinkCreate_v2(0, NULL, NULL, &link));
	CHECK(cuLinkAddData_v2(link, ptx_input, ptx, len + 1, "affine.ptx", 0,
			       NULL, NULL));
	CHECK(cuLinkComplete(link, &binary, &size));
	image(binary, size);
	CHECK(cuModuleLoadData(&module, binary));
	CHECK(cuLinkDestroy(link));
	CHECK(cuModuleGetFunction(&function, module, "affine"));
}
static uint64_t finish(handle event, uint64_t start)
{
	int rc;
	while ((rc = cuEventQuery(event)) == not_ready)
		if (now() - start > second)
			errx(1, "missing completion");
	if (rc)
		errx(1, "event query: CUDA %d", rc);
	return now() - start;
}
static uint64_t submit(unsigned batch)
{
	handle events[max_batch];
	for (unsigned i = 0; i < batch; i++)
		CHECK(cuEventCreate(&events[i], disable_timing));
	uint64_t start = now();
	for (unsigned i = 0; i < batch; i++)
		CHECK(cuEventRecord(events[i], NULL));
	uint64_t elapsed = finish(events[batch - 1], start);
	for (unsigned i = 0; i < batch; i++)
		CHECK(cuEventDestroy_v2(events[i]));
	return elapsed;
}
// A pageable host upload may return before its device transfer ends.
static void drain_uploads(void)
{
	(void)submit(1);
}
static uint64_t copy(unsigned bytes)
{
	handle event;
	CHECK(cuEventCreate(&event, disable_timing));
	CHECK(cuMemcpyHtoD_v2(src, input, bytes));
	memset(output, 0, bytes);
	CHECK(cuMemcpyHtoD_v2(dst, output, bytes));
	drain_uploads();
	uint64_t start = now();
	CHECK(cuMemcpyDtoD_v2(dst, src, bytes));
	CHECK(cuEventRecord(event, NULL));
	uint64_t elapsed = finish(event, start);
	CHECK(cuEventDestroy_v2(event));
	CHECK(cuMemcpyDtoH_v2(output, dst, bytes));
	if (memcmp(input, output, bytes))
		errx(1, "wrong byte in copy");
	return elapsed;
}
static uint64_t launch(unsigned n)
{
	handle event;
	const CUlaunchConfig config = {
	    .gridDimX = elements / threads, .gridDimY = 1, .gridDimZ = 1,
	    .blockDimX = threads, .blockDimY = 1, .blockDimZ = 1};
	void *args[] = {&src, &n};
	fill();
	CHECK(cuEventCreate(&event, disable_timing));
	CHECK(cuMemcpyHtoD_v2(src, data, sizeof(data)));
	drain_uploads();
	uint64_t start = now();
	CHECK(cuLaunchKernelEx(&config, function, args, NULL));
	CHECK(cuEventRecord(event, NULL));
	uint64_t elapsed = finish(event, start);
	CHECK(cuEventDestroy_v2(event));
	CHECK(cuMemcpyDtoH_v2(data, src, sizeof(data)));
	verify(n);
	return elapsed;
}
int main(int argc, char **argv)
{
	int gpu;
	handle ctx;
	if (argc != 4)
		errx(1, "use bench.py");
	fixture = atoi(argv[1]);
	loops = atoi(argv[2]);
	load();
	CHECK(cuInit(0));
	if (*argv[3])
		CHECK(cuDeviceGetByPCIBusId(&gpu, argv[3]));
	else
		CHECK(cuDeviceGet(&gpu, 0));
	identify(gpu);
	CHECK(cuDevicePrimaryCtxRetain(&ctx, gpu));
	CHECK(cuCtxSetCurrent(ctx));
	compile();
	submissions(submit);
	CHECK(cuMemAlloc_v2(&src, max_copy));
	compute(launch);
	CHECK(cuMemAlloc_v2(&dst, max_copy));
	input = malloc(max_copy);
	output = malloc(max_copy);
	if (!input || !output)
		err(1, "host buffers");
	for (unsigned i = 0; i < max_copy; i++)
		input[i] = 1 + i % 255;
	for (unsigned bytes = min_copy; bytes <= max_copy; bytes *= 2)
		measure("copy", bytes, copy);
	CHECK(cuMemFree_v2(src));
	CHECK(cuMemFree_v2(dst));
	free(input);
	free(output);
	CHECK(cuDevicePrimaryCtxRelease_v2(gpu));
	return 0;
}
