// SPDX-License-Identifier: BSD-2-Clause
#include "../../lib/libnvrm/nvrm_methods.h"
#include "../libnvrm/lk_params.h"
#include "common.h"
#include <stdbool.h>
#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>
#include <nvrm/nvrm_monitor.h>

static nvrm_client *client;
static nvrm_chan *channel;
static nvrm_compute *queue;
static nvrm_compute_kernel *kernel;
static nvrm_mem *buffer;
static nvrm_gp_entry nop;
static uint64_t address, previous;
#define CHECK(call)                                                            \
	do {                                                                   \
		int rc = (call);                                               \
		if (rc)                                                        \
			errx(1, "%s: %s", #call, nvrm_error_id(rc));           \
	} while (0)

// launch_probe_mem.h's system-memory setup, one reusable mapping.
static void allocate(void)
{
	nvrm_va_params vp = {.bytes = sizeof(data)};
	nvrm_mem_params mp = {.kind = NVRM_MEM_SYSMEM, .bytes = sizeof(data)};
	nvrm_gpu_map_params gp = {0};
	void *cpu;
	CHECK(nvrm_va_reserve(client, &vp, &address));
	CHECK(nvrm_mem_alloc(client, &mp, &buffer));
	gp.va = address;
	CHECK(nvrm_mem_map_gpu(buffer, &gp));
	CHECK(nvrm_mem_map_cpu(buffer, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu));
}
static uint64_t submit(unsigned batch)
{
	nvrm_submit_opts opts = {.timeout_ns = second};
	int stale = fault("stale");
	uint64_t start = now();
	for (unsigned i = 0; i < batch; i++) {
		nvrm_submit_result r = {0};
		CHECK(nvrm_chan_submit(channel, &nop, 1, &opts, &r));
		if (previous && stale)
			r.point = previous;
		if (r.accepted != 1 || r.point <= previous)
			errx(1, "stale point");
		previous = r.point;
	}
	if (nvrm_chan_wait(channel, previous, second))
		errx(1, "missing completion");
	return now() - start;
}
static uint64_t launch(unsigned n)
{
	kparams args = {address, n};
	nvrm_compute_launch_params lp = {.grid = {elements / threads, 1, 1},
					 .block = {threads, 1, 1},
					 .params = &args,
					 .param_bytes = sizeof(args)};
	fill();
	if (fixture)
		lp.grid[0] = lp.block[0] = 1;
	CHECK(nvrm_mem_write(buffer, 0, data, sizeof(data)));
	uint64_t start = now();
	CHECK(nvrm_compute_launch(queue, kernel, &lp));
	CHECK(nvrm_compute_wait(queue, second));
	uint64_t elapsed = now() - start;
	CHECK(nvrm_mem_read(buffer, 0, data, sizeof(data)));
	if (fault("byte"))
		((unsigned char *)data)[0] ^= 1;
	if (!fixture)
		verify(n);
	else if (memcmp(data, &n, sizeof(n)))
		errx(1, "wrong byte in store");
	return elapsed;
}
static void run_compute(void)
{
	nvrm_compute_kernel_params p = kernel_params();
	size_t bytes;
	if (!fixture) {
		FILE *f = fopen("sass", "rb");
		if (!f || fscanf(f, "%zu %u", &bytes, &p.gprs) != 2 ||
		    getc(f) != '\n')
			errx(1, "bad sass");
		void *code = malloc(bytes);
		if (!code || fread(code, 1, bytes, f) != bytes)
			errx(1, "short sass");
		fclose(f);
		p.name = "affine";
		p.code = code;
		p.code_bytes = bytes;
	}
	image(p.code, p.code_bytes);
	CHECK(nvrm_compute_open(client, NULL, &queue));
	CHECK(
	    nvrm_compute_kernel_create_in(queue, NVRM_MEM_SYSMEM, &p, &kernel));
	if (fixture)
		measure("store", 1, launch);
	else
		compute(launch);
	nvrm_compute_kernel_destroy(kernel);
	CHECK(nvrm_compute_close(queue));
	if (!fixture)
		free((void *)p.code);
}
static void telemetry(nvrm_device *dev, const nvrm_device_info *info)
{
	nvrm_monitor_stats stats = {0};
	char firmware[NVRM_STR_MAX];
	puts(nvrm_version_format(&info->gsp_firmware.version, firmware,
				 sizeof(firmware))
		 ? "unknown"
		 : firmware);
	if (nvrm_monitor_query(dev, &stats) == NVRM_OK &&
	    NVRM_HAVE(stats.clock_sm) && NVRM_HAVE(stats.clock_memory))
		printf("%ju/%ju MHz SM/memory\n",
		       (uintmax_t)stats.clock_sm.value,
		       (uintmax_t)stats.clock_memory.value);
	else
		puts("unknown");
}
// The device that runs the benchmark: the one at the requested PCI address, or
// the first one this worker supports.  A card it does not support is skipped
// unless the address names it.
static nvrm_device *select_device(nvrm_ctx *ctx, const char *requested,
				  char *bus, size_t bus_size,
				  const nvrm_device_info **chosen)
{
	for (size_t i = 0; i < nvrm_device_count(ctx); i++) {
		nvrm_device *dev = nvrm_device_get(ctx, i);
		const nvrm_device_info *info = nvrm_device_info_get(dev);
		if (!NVRM_HAVE(info->pci_domain) || !NVRM_HAVE(info->pci_bus) ||
		    !NVRM_HAVE(info->pci_slot) || !NVRM_HAVE(info->pci_function))
			continue;
		snprintf(bus, bus_size, "%04jx:%02jx:%02jx.%jx",
			 (uintmax_t)info->pci_domain.value, (uintmax_t)info->pci_bus.value,
			 (uintmax_t)info->pci_slot.value, (uintmax_t)info->pci_function.value);
		if (*requested && strcmp(bus, requested))
			continue;
		if (!NVRM_HAVE(info->pci_device) || !NVRM_HAVE(info->pci_vendor) ||
		    !NVRM_HAVE(info->cls_compute) ||
		    info->cls_compute.value != LK_CLASS) {
			if (*requested)
				errx(1, "unsupported compute class");
			continue;
		}
		*chosen = info;
		return dev;
	}
	errx(1, "no supported GPU, or none at the requested PCI address");
}
// The compiler target of the chosen GPU, major * 10 + minor.
static unsigned compiler_target(const nvrm_device_info *info)
{
	if (!NVRM_HAVE(info->compute_capability_major) ||
	    !NVRM_HAVE(info->compute_capability_minor))
		errx(1, "unknown compute capability");
	return (unsigned)(info->compute_capability_major.value * 10 +
			  info->compute_capability_minor.value);
}
int main(int argc, char **argv)
{
	nvrm_ctx *ctx;
	char error[512];
	nvrm_open_opts opts = {0, NVRM_OPEN_ALLOW_MAP, 4, 4};
	nvrm_chan_params cp = {.engines = NVRM_ENG_COMPUTE};
	uint32_t words[] = {
	    nvrm_method_header(0, NVRM_MTHD_NOP, 1, NVRM_MTHD_OP_INC), 0};
	if (argc != 4 && argc != 5)
		errx(1, "use bench.py");
	bool probe = argc == 5 && !strcmp(argv[4], "probe");
	if (argc == 5 && !probe)
		errx(1, "use bench.py");
	fixture = atoi(argv[1]);
	loops = atoi(argv[2]);
	if (fault("missing"))
		setenv("NVRM_FAKE_FAIL", "stall", 1);
	CHECK(nvrm_enumerate(&ctx, NULL, error, sizeof(error)));
	if (strcmp(nvrm_backend_name(ctx), fixture ? "fake" : "rm") ||
	    !nvrm_device_count(ctx))
		errx(1, "wrong backend or no GPU");
	char bus[pci_address_size];
	const nvrm_device_info *info;
	nvrm_device *dev = select_device(ctx, argv[3], bus, sizeof(bus), &info);
	if (probe) {
		// Which GPU the run would use, and what compiles for it.
		printf("%u %s\n", compiler_target(info), bus);
		return 0;
	}
	printf("%04jx:%04jx %s\n", (uintmax_t)info->pci_vendor.value,
	       (uintmax_t)info->pci_device.value, info->device_name.value);
	puts(bus);
	telemetry(dev, info);
	CHECK(nvrm_client_open(dev, &opts, &client, error, sizeof(error)));
	allocate();
	CHECK(nvrm_chan_create(client, &cp, &channel));
	CHECK(nvrm_mem_write(buffer, 0, words, sizeof(words)));
	nop = (nvrm_gp_entry){address, sizeof(words) / sizeof(*words), 0};
	submissions(submit);
	nvrm_chan_destroy(channel);
	run_compute();
	nvrm_mem_free(buffer);
	CHECK(nvrm_va_release(client, address));
	nvrm_client_close(client);
	nvrm_close(ctx);
}
