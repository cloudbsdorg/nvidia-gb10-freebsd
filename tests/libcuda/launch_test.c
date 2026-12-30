/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test.c - modules and kernel launches of libcuda: the module API on
 * the fake launch backend, the PTX scan, the compiler seam against a helper
 * script, and the nvrm launch backend against a scripted compute interface.
 *
 * The library sources are compiled into this program (CUDA_NATIVE_TESTING),
 * so the tests reach the internal seams: the executor of the fake backend,
 * the scan, the parser of the compiler's answer and the nvrm launch ops.
 *
 * Usage: launch_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.  Each negative case names the error path it drives.
 */
#include <sys/stat.h>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_compute.h"
#include "t.h"
#include "nv_image.h"
#include "fake_vecadd.h"

static const char vecadd_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    "// a comment with .entry fake { in it\n"
    "/* a block comment\n   .entry other */\n"
    ".visible .global .align 4 .b8 counter[16];\n"
    ".global .u32 flag;\n"
    ".extern .global .u32 elsewhere;\n"
    ".func (.param .b32 rv) helper(.param .b32 x) { ret; }\n"
    ".visible .entry vecadd(\n"
    "\t.param .u64 vecadd_param_0,\n"
    "\t.param .u64 vecadd_param_1,\n"
    "\t.param .u64 vecadd_param_2,\n"
    "\t.param .u32 vecadd_param_3\n"
    ")\n"
    ".maxntid 256, 1, 1\n"
    "{\n"
    "\t.reg .b32 %r<5>;\n"
    "\t.shared .align 4 .b8 tile[1024];\n"
    "\t{\n\t\tld.param.u64 %rd1, [vecadd_param_0];\n\t}\n"
    "\tret;\n"
    "}\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n"
    ".visible .entry packed(\n"
    "\t.param .align 16 .b8 pack[24],\n"
    "\t.param .u8 flag,\n"
    "\t.param .u64 .ptr .global .align 8 p\n"
    ")\n{\n\t.shared .b8 more[7];\n\t.shared .align 8 .b64 w[2];\n"
    "\t.extern .shared .align 16 .b8 dyn[];\n\tret;\n}\n";

/* The recording of the fake executor. */
static struct {
	unsigned calls;
	unsigned grid[3], block[3], shared;
	size_t param_bytes;
	unsigned char params[64];
	int run_vecadd;
	CUresult result;
} seen;

static CUresult
executor(const cuda_launch_request *r, void *user)
{
	(void)user;
	seen.calls++;
	memcpy(seen.grid, r->grid, sizeof(seen.grid));
	memcpy(seen.block, r->block, sizeof(seen.block));
	seen.shared = r->shared_bytes;
	seen.param_bytes = r->param_bytes;
	if (r->param_bytes <= sizeof(seen.params) && r->params != NULL)
		memcpy(seen.params, r->params, r->param_bytes);
	if (seen.run_vecadd && strcmp(r->entry->name, "vecadd") == 0) {
		CUresult result = fake_vecadd(r, 0);

		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (seen.result);
}

#define LAUNCH(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)                  \
	cuLaunchKernel(f, gx, gy, gz, bx, by, bz, sh, st, kp, ex)

#include "launch_scan.h"
#include "launch_compiler.h"
#include "launch_nvrm.h"
#include "launch_nvrm_checks.h"
#include "launch_initializers.h"
#include "launch_module.h"
#include "launch_refusals.h"
/* ---- a launch in flight ------------------------------------------------------ */

static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int entered, released, unloaded;
	CUcontext ctx;
	CUmodule module;
	CUfunction function;
	CUresult launch_result;
} fl = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, NULL,
    NULL, NULL, CUDA_ERROR_UNKNOWN };

/* The executor of a kernel that runs until the test lets it go. */
static CUresult
blocking_executor(const cuda_launch_request *r, void *user)
{
	(void)r;
	(void)user;
	pthread_mutex_lock(&fl.lock);
	fl.entered = 1;
	pthread_cond_broadcast(&fl.cond);
	while (!fl.released)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	return (CUDA_SUCCESS);
}

static void *
launch_thread(void *arg)
{
	(void)arg;
	cuCtxSetCurrent(fl.ctx);
	fl.launch_result = OK_LAUNCH(fl.function, NULL);
	return (NULL);
}

static void *
unload_thread(void *arg)
{
	(void)arg;
	cuModuleUnload(fl.module);
	pthread_mutex_lock(&fl.lock);
	fl.unloaded = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	return (NULL);
}

/* A long kernel blocks no other module call, and the unload of its module
 * waits for it. */
static void
check_launch_in_flight(void)
{
	pthread_t launcher, unloader;
	struct timespec pause = { 0, 200 * 1000 * 1000 };
	CUfunction other = NULL;
	CUdeviceptr g = 0;
	int unloaded_early;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&fl.ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fl.ctx), CUDA_SUCCESS);
	fl.module = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&fl.function, fl.module, "noargs"),
	    CUDA_SUCCESS);
	cuda_fake_set_executor(blocking_executor, NULL);
	CHECK_EQ(pthread_create(&launcher, NULL, launch_thread, NULL), 0);
	pthread_mutex_lock(&fl.lock);
	while (!fl.entered)
		pthread_cond_wait(&fl.cond, &fl.lock);
	pthread_mutex_unlock(&fl.lock);
	/* the kernel is running: other module calls do not wait for it */
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&g, NULL, fl.module, "counter"), CUDA_SUCCESS);
	CHECK_EQ(pthread_create(&unloader, NULL, unload_thread, NULL), 0);
	nanosleep(&pause, NULL);
	pthread_mutex_lock(&fl.lock);
	unloaded_early = fl.unloaded;
	fl.released = 1;
	pthread_cond_broadcast(&fl.cond);
	pthread_mutex_unlock(&fl.lock);
	CHECK_EQ(unloaded_early, 0);	/* the unload waited for the launch */
	pthread_join(launcher, NULL);
	pthread_join(unloader, NULL);
	CHECK_EQ(fl.launch_result, CUDA_SUCCESS);
	CHECK_EQ(fl.unloaded, 1);
	CHECK_EQ(cuModuleGetFunction(&other, fl.module, "vecadd"),
	    CUDA_ERROR_INVALID_HANDLE);
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(fl.ctx), CUDA_SUCCESS);
}

/* .reqntid is the exact block; a module-scope .shared counts toward every
 * kernel. */
static const char shape_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".shared .align 4 .b8 big[65536];\n"
    ".visible .entry reqk() .reqntid 64, 2, 1 { ret; }\n"
    ".visible .entry maxk() .maxntid 8 { ret; }\n";

static void
check_kernel_shape(void)
{
	CUcontext ctx = NULL;
	CUmodule m;
	CUfunction req = NULL, max = NULL;
	cuda_ptx_info info;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_ptx_scan(shape_ptx, sizeof(shape_ptx) - 1, &info), 0);
	CHECK_EQ(info.entries[0].static_shared, 65536);
	CHECK_EQ(info.entries[1].static_shared, 65536);
	CHECK(info.entries[0].have_req && !info.entries[1].have_req);
	CHECK_EQ(info.entries[0].req_block[0], 64);
	CHECK_EQ(info.entries[0].req_block[1], 2);
	CHECK_EQ(info.entries[0].req_block[2], 1);
	cuda_ptx_free(&info);
	m = load(shape_ptx);
	CHECK_EQ(cuModuleGetFunction(&req, m, "reqk"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&max, m, "maxk"), CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 64, 2, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* fewer threads is not the shape */
	CHECK(strstr(cudaNativeFailureReason(), ".reqntid is 64, 2, 1") != NULL);
	CHECK_EQ(LAUNCH(req, 1, 1, 1, 16, 8, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);	/* the same count, another shape */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 8, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 9, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "block has 9 threads") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "allows 8") != NULL);
	/* the module's 64 KiB plus the dynamic memory is over the device's */
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 40000, NULL, NULL, NULL),
	    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	CHECK(strstr(cudaNativeFailureReason(), "105536 bytes") != NULL);
	CHECK_EQ(LAUNCH(max, 1, 1, 1, 1, 1, 1, 30000, NULL, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A provider with no launch backend refuses a module and a launch. */
static void
check_no_backend(void)
{
	CUcontext ctx = NULL;
	CUmodule m = NULL;
	CUfunction f = NULL;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(cuModuleLoadData(&m, vecadd_ptx), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "cannot run kernels") != NULL);
	cuda_module_test_no_launch(0);
	m = load(vecadd_ptx);
	CHECK_EQ(cuModuleGetFunction(&f, m, "noargs"), CUDA_SUCCESS);
	cuda_module_test_no_launch(1);
	CHECK_EQ(LAUNCH(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	cuda_module_test_no_launch(0);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* The helper directory is flat: its files, then it. */
static void
remove_helpers(void)
{
	char path[1100];
	struct dirent *e;
	DIR *d = opendir(helper_dir);

	while (d != NULL && (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		snprintf(path, sizeof(path), "%s/%s", helper_dir, e->d_name);
		unlink(path);
	}
	if (d != NULL)
		closedir(d);
	rmdir(helper_dir);
}

int
main(int argc, char **argv)
{
	const char *tmp = getenv("TMPDIR");

	if (argc < 2) {
		fprintf(stderr, "usage: launch_test preinit|main\n");
		return (2);
	}
	if (strcmp(argv[1], "preinit") == 0) {
		check_preinit();
		return (t_done("launch_test preinit"));
	}
	if (tmp == NULL || *tmp != '/') {
		fprintf(stderr, "launch_test: TMPDIR must be absolute\n");
		return (2);
	}
	snprintf(helper_dir, sizeof(helper_dir), "%s/launch-test.XXXXXX", tmp);
	if (mkdtemp(helper_dir) == NULL) {
		perror("mkdtemp");
		return (2);
	}
	check_names_and_errors();
	check_scan();
	check_scan_refusals();
	check_code_parse();
	check_compiler();
	check_nvrm_launch();
	check_module_api();
	check_no_backend();
	check_launch_in_flight();
	check_kernel_shape();
	remove_helpers();
	return (t_done("launch_test"));
}
