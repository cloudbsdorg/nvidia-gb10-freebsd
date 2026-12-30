/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe.c - compile a small PTX kernel with our own compiler,
 * load it through libcuda, launch it and check every element it wrote.
 *
 * The chain it proves, with no Linux layer anywhere:
 *
 *   PTX text --nvptx-compile--> NVPTXIMG --libcuda--> QMD + cb0 --> GPU
 *
 * Two kernels run: "saxpy" (out[i] = a * in[i] + b over 1M floats) and
 * "revblock" (each block of 256 threads reverses its tile through shared
 * memory, around a bar.sync barrier).  A third, "privarr", gives every
 * thread a private array of 1 KiB (local memory), fills it with a pattern
 * of the thread's own, waits at a barrier and reads the array back: the grid
 * fills every SM, so two threads that share a local address show at once as
 * a wrong sum, and a function that reports less than 1 KiB of local memory
 * is a FAIL of its own.  Each kernel goes through the
 * driver API (cuInit, cuDeviceGet, cuCtxCreate, cuModuleLoadData,
 * cuModuleGetFunction, cuMemAlloc, cuMemcpyHtoD, cuLaunchKernel,
 * cuCtxSynchronize, cuMemcpyDtoH) and the same saxpy kernel goes through
 * the runtime (cudaMalloc, cudaMemcpy, cudaLaunchKernel) when --cudart is
 * given.
 *
 * Before the driver sees a kernel the probe compiles it itself with the
 * compiler named by --compiler (or CUDA_NATIVE_PTX_COMPILER): a compiler
 * that is missing or that refuses the kernel is a FAIL that names the
 * compiler, never a skipped step.
 *
 * --launch-only is for a backend that runs no kernel (the fake devices of
 * libcuda): every step up to and including the launch runs, the check of
 * the data does not, and the record says "not-run" with that reason.  It is
 * never a pass.
 *
 * Output: "PASS|FAIL|NOTRUN kernel step: detail" lines and a SUMMARY line;
 * --json one document; --jsonl one record per line (cuda_launch_probe(1),
 * schema/cuda-launch-probe-1.schema.json; times are whole microseconds).  Exit status: 0 every step
 * passed, 1 a step failed, 2 a wrong command line.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cuda.h>
#include <cuda_runtime_api.h>

#define SCHEMA_VERSION	1
#define VERSION_MAJOR	1
#define VERSION_MINOR	0
#define VERSION_PATCH	0
#define DEFAULT_SM	120
#define DEFAULT_COUNT	(1u << 20)
#define BLOCK		256u
#define PRIV_WORDS	256u	/* the private array of a thread, in words */
#define PRIV_WORD_BYTES	4u
#define MAX_RECORDS	128
#define IMG_MAX		(1u << 20)
#define COMPILE_TIMEOUT_MS	60000
#define TIMEOUT_MAX_MS		3600000
#define DEFAULT_CUDART	"libcudart-native.so.13"

#include "cuda_saxpy_ptx.h"

/* One private 1 KiB array in every thread, indexed by a loop counter so the
 * compiler cannot keep it in registers. */
static const char privarr_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n\n"
    ".visible .entry privarr(\n"
    "\t.param .u64 privarr_param_0,\n\t.param .u64 privarr_param_1\n)\n{\n"
    "\t.reg .pred %p<3>;\n\t.reg .b32 %r<12>;\n\t.reg .b64 %rd<12>;\n"
    "\t.local .align 4 .b8 arr[1024];\n\n"
    "\tld.param.u64 %rd1, [privarr_param_0];\n"
    "\tld.param.u64 %rd2, [privarr_param_1];\n"
    "\tcvta.to.global.u64 %rd3, %rd2;\n\tcvta.to.global.u64 %rd4, %rd1;\n"
    "\tmov.u32 %r1, %ctaid.x;\n\tmov.u32 %r2, %tid.x;\n"
    "\tshl.b32 %r3, %r1, 8;\n\tadd.s32 %r4, %r3, %r2;\n"
    "\tmul.wide.u32 %rd5, %r4, 4;\n\tadd.s64 %rd6, %rd3, %rd5;\n"
    "\tld.global.u32 %r5, [%rd6];\n"
    "\tmov.u64 %rd7, arr;\n\tmov.u32 %r6, 0;\n"
    "FILL:\n"
    "\tmul.wide.u32 %rd8, %r6, 4;\n\tadd.s64 %rd9, %rd7, %rd8;\n"
    "\tadd.s32 %r7, %r5, %r6;\n\tst.local.u32 [%rd9], %r7;\n"
    "\tadd.s32 %r6, %r6, 1;\n\tsetp.lt.u32 %p1, %r6, 256;\n"
    "\t@%p1 bra FILL;\n"
    "\tbar.sync 0;\n"
    "\tmov.u32 %r6, 0;\n\tmov.u32 %r8, 0;\n"
    "SUM:\n"
    "\tmul.wide.u32 %rd8, %r6, 4;\n\tadd.s64 %rd9, %rd7, %rd8;\n"
    "\tld.local.u32 %r9, [%rd9];\n\tadd.s32 %r8, %r8, %r9;\n"
    "\tadd.s32 %r6, %r6, 1;\n\tsetp.lt.u32 %p2, %r6, 256;\n"
    "\t@%p2 bra SUM;\n"
    "\tadd.s64 %rd10, %rd4, %rd5;\n\tst.global.u32 [%rd10], %r8;\n"
    "\tret;\n}\n";

static const char revblock_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n\n"
    ".visible .entry revblock(\n"
    "\t.param .u64 revblock_param_0,\n\t.param .u64 revblock_param_1\n)\n{\n"
    "\t.reg .b32 %r<8>;\n\t.reg .b64 %rd<14>;\n"
    "\t.shared .align 4 .b8 tile[1024];\n\n"
    "\tld.param.u64 %rd1, [revblock_param_0];\n"
    "\tld.param.u64 %rd2, [revblock_param_1];\n"
    "\tcvta.to.global.u64 %rd3, %rd2;\n\tcvta.to.global.u64 %rd4, %rd1;\n"
    "\tmov.u32 %r1, %ctaid.x;\n\tmov.u32 %r2, %tid.x;\n"
    "\tshl.b32 %r3, %r1, 8;\n\tadd.s32 %r4, %r3, %r2;\n"
    "\tmul.wide.u32 %rd5, %r4, 4;\n\tadd.s64 %rd6, %rd3, %rd5;\n"
    "\tld.global.u32 %r5, [%rd6];\n"
    "\tmov.u64 %rd7, tile;\n\tmul.wide.u32 %rd8, %r2, 4;\n"
    "\tadd.s64 %rd9, %rd7, %rd8;\n\tst.shared.u32 [%rd9], %r5;\n"
    "\tbar.sync 0;\n"
    "\tsub.s32 %r6, 255, %r2;\n\tmul.wide.u32 %rd10, %r6, 4;\n"
    "\tadd.s64 %rd11, %rd7, %rd10;\n\tld.shared.u32 %r7, [%rd11];\n"
    "\tadd.s64 %rd12, %rd4, %rd5;\n\tst.global.u32 [%rd12], %r7;\n"
    "\tret;\n}\n";

typedef struct record {
	char	kernel[16];
	char	step[24];
	char	status[8];	/* pass, fail or not-run */
	char	detail[400];
	double	ms;		/* < 0: no time */
} record;

static struct {
	int		json, jsonl, launch_only, cudart;
	const char	*cudart_path;
	const void	*rt_stub;
	int		device_index;
	unsigned	sm, count, timeout_ms;
	const char	*compiler;
	record		rec[MAX_RECORDS];
	int		nrec, nfail, nnotrun;
	char		gpu[128];
} P;

/* ---- reporting ------------------------------------------------------ */

static void
json_str(FILE *f, const char *s)
{
	fputc('"', f);
	for (; *s != '\0'; s++) {
		unsigned char c = (unsigned char)*s;

		if (c == '"' || c == '\\')
			fprintf(f, "\\%c", c);
		else if (c < 0x20 || c >= 0x7f)
			fprintf(f, "\\u%04x", c);
		else
			fputc(c, f);
	}
	fputc('"', f);
}

static void
json_record(FILE *f, const record *r)
{
	fprintf(f, "{\"schema_version\":%d,\"kernel\":", SCHEMA_VERSION);
	json_str(f, r->kernel);
	fputs(",\"step\":", f);
	json_str(f, r->step);
	fputs(",\"status\":", f);
	json_str(f, r->status);
	fputs(",\"detail\":", f);
	json_str(f, r->detail);
	if (r->ms >= 0)
		fprintf(f, ",\"us\":%lld", (long long)(r->ms * 1000.0 + 0.5));
	fputc('}', f);
}

/* One step of one kernel: kept for the end, printed now in text and jsonl. */
static int
step(const char *kernel, const char *name, const char *status, double ms,
    const char *fmt, ...)
{
	record *r;
	va_list ap;

	if (P.nrec == MAX_RECORDS)
		return (0);
	r = &P.rec[P.nrec++];
	snprintf(r->kernel, sizeof(r->kernel), "%s", kernel);
	snprintf(r->step, sizeof(r->step), "%s", name);
	snprintf(r->status, sizeof(r->status), "%s", status);
	r->ms = ms;
	va_start(ap, fmt);
	vsnprintf(r->detail, sizeof(r->detail), fmt, ap);
	va_end(ap);
	if (strcmp(status, "fail") == 0)
		P.nfail++;
	else if (strcmp(status, "not-run") == 0)
		P.nnotrun++;
	if (P.jsonl) {
		json_record(stdout, r);
		fputc('\n', stdout);
	} else if (!P.json) {
		printf("%s %s %s: %s", strcmp(status, "pass") == 0 ? "PASS" :
		    strcmp(status, "fail") == 0 ? "FAIL" : "NOTRUN",
		    kernel, name, r->detail);
		if (ms >= 0)
			printf(" (%.3f ms)", ms);
		fputc('\n', stdout);
	}
	return (strcmp(status, "fail") != 0);
}

#define PASS(k, n, ms, ...)	step(k, n, "pass", ms, __VA_ARGS__)
#define FAIL(k, n, ...)		step(k, n, "fail", -1.0, __VA_ARGS__)

static void
finish(void)
{
	int i;

	if (P.json) {
		printf("{\"schema_version\":%d,\"tool\":\"cuda-launch-probe\","
		    "\"version\":{\"string\":\"%d.%d.%d\",\"major\":%d,"
		    "\"minor\":%d,\"patch\":%d},\"sm\":%u,\"elements\":%u,"
		    "\"compiler\":", SCHEMA_VERSION, VERSION_MAJOR,
		    VERSION_MINOR, VERSION_PATCH, VERSION_MAJOR, VERSION_MINOR,
		    VERSION_PATCH, P.sm, P.count);
		json_str(stdout, P.compiler != NULL ? P.compiler : "");
		printf(",\"device\":");
		json_str(stdout, P.gpu);
		printf(",\"passed\":%d,\"failed\":%d,\"not_run\":%d,\"records\":[",
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun);
		for (i = 0; i < P.nrec; i++) {
			if (i > 0)
				fputc(',', stdout);
			json_record(stdout, &P.rec[i]);
		}
		printf("]}\n");
	} else if (P.jsonl) {
		printf("{\"schema_version\":%d,\"summary\":true,"
		    "\"tool\":\"cuda-launch-probe\",\"version\":{\"string\":"
		    "\"%d.%d.%d\",\"major\":%d,\"minor\":%d,\"patch\":%d},"
		    "\"passed\":%d,\"failed\":%d,\"not_run\":%d}\n",
		    SCHEMA_VERSION, VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH,
		    VERSION_MAJOR, VERSION_MINOR, VERSION_PATCH,
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun);
	} else {
		printf("SUMMARY: %d passed, %d failed, %d not run (device %s)\n",
		    P.nrec - P.nfail - P.nnotrun, P.nfail, P.nnotrun,
		    P.gpu[0] != '\0' ? P.gpu : "none");
	}
}

/* ---- helpers -------------------------------------------------------- */

static double
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6);
}

static const char *
result_name(CUresult r)
{
	const char *name = NULL;

	if (cuGetErrorName(r, &name) != CUDA_SUCCESS || name == NULL)
		return ("CUDA_ERROR_UNKNOWN");
	return (name);
}

/* A driver call that failed, as one FAIL record. */
static int
cu_fail(const char *kernel, const char *what, CUresult r)
{
	const char *text = NULL;

	if (cuGetErrorString(r, &text) != CUDA_SUCCESS || text == NULL)
		text = "no text";
	return (FAIL(kernel, what, "%s returned %s (%d): %s", what,
	    result_name(r), (int)r, text));
}

/*
 * The PTX of a kernel for the target of this run: the text above says
 * sm_120, and the line is rewritten to sm_<N> so that --sm names the target
 * of what is compiled, loaded and reported.
 */
static char saxpy_text[sizeof(saxpy_ptx) + 8], revblock_text[sizeof(revblock_ptx) + 8],
    privarr_text[sizeof(privarr_ptx) + 8];

static const char *
ptx_for_target(const char *src, char *dst, size_t dstsize)
{
	const char *at = strstr(src, "sm_120");

	if (at == NULL ||
	    snprintf(dst, dstsize, "%.*ssm_%u%s", (int)(at - src), src, P.sm,
	    at + 6) >= (int)dstsize)
		return (NULL);
	return (dst);
}

/* ---- the compiler --------------------------------------------------- */

/* The child that is the compiler: three pipes and the process. */
typedef struct child {
	pid_t	pid;
	int	in, out, err;	/* the parent's ends; -1 once closed */
} child;

static void
close_fd(int *fd)
{
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
}

static int
child_start(child *c, const char *sm)
{
	int in[2], out[2], err[2];

	if (pipe(in) != 0 || pipe(out) != 0 || pipe(err) != 0)
		return (-1);
	c->pid = fork();
	if (c->pid < 0)
		return (-1);
	if (c->pid == 0) {
		dup2(in[0], 0);
		dup2(out[1], 1);
		dup2(err[1], 2);
		closefrom(3);
		execl(P.compiler, P.compiler, "--sm", sm, (char *)NULL);
		_exit(127);
	}
	close(in[0]);
	close(out[1]);
	close(err[1]);
	c->in = in[1];
	c->out = out[0];
	c->err = err[0];
	fcntl(c->in, F_SETFL, O_NONBLOCK);
	return (0);
}

/* What the pump keeps: the input still to send and the two answers. */
typedef struct pump {
	const char	*input;
	size_t		len, sent;
	char		*img;
	size_t		img_used;
	char		errbuf[256];
	size_t		err_used;
	int		timed_out, write_failed;
} pump;

static void
pump_in(child *c, pump *p)
{
	ssize_t w = write(c->in, p->input + p->sent, p->len - p->sent);

	if (w > 0)
		p->sent += (size_t)w;
	if (w < 0 && errno != EAGAIN) {
		p->write_failed = 1;
		p->sent = p->len;
	}
	if (p->sent >= p->len)
		close_fd(&c->in);
}

static void
pump_out(child *c, pump *p)
{
	ssize_t r = read(c->out, p->img + p->img_used, IMG_MAX - p->img_used);

	if (r <= 0 || p->img_used + (size_t)r >= IMG_MAX)
		close_fd(&c->out);
	if (r > 0)
		p->img_used += (size_t)r;
}

static void
pump_err(child *c, pump *p)
{
	ssize_t r = read(c->err, p->errbuf + p->err_used,
	    sizeof(p->errbuf) - 1 - p->err_used);

	if (r <= 0 || p->err_used + (size_t)r >= sizeof(p->errbuf) - 1)
		close_fd(&c->err);
	if (r > 0)
		p->err_used += (size_t)r;
}

/*
 * Feed the compiler its input and collect its answer.  One absolute
 * deadline covers the whole exchange, whatever the compiler writes in the
 * meantime; at the deadline the compiler is killed, so the wait that
 * follows cannot hang.
 */
static void
child_pump(child *c, pump *p)
{
	struct pollfd pf[3];
	double deadline = now_ms() + P.timeout_ms, left;
	int n, io, oo, eo;

	while (c->in >= 0 || c->out >= 0 || c->err >= 0) {
		n = 0;
		io = oo = eo = -1;
		if (c->in >= 0) {
			pf[n] = (struct pollfd){ c->in, POLLOUT, 0 };
			io = n++;
		}
		if (c->out >= 0) {
			pf[n] = (struct pollfd){ c->out, POLLIN, 0 };
			oo = n++;
		}
		if (c->err >= 0) {
			pf[n] = (struct pollfd){ c->err, POLLIN, 0 };
			eo = n++;
		}
		left = deadline - now_ms();
		if (left <= 0) {
			p->timed_out = 1;
			kill(c->pid, SIGKILL);
			return;
		}
		if (poll(pf, (nfds_t)n, (int)left + 1) < 0 && errno != EINTR)
			return;
		if (io >= 0 && pf[io].revents != 0)
			pump_in(c, p);
		if (oo >= 0 && pf[oo].revents != 0)
			pump_out(c, p);
		if (eo >= 0 && pf[eo].revents != 0)
			pump_err(c, p);
	}
}

/* Wait for the compiler under the same deadline; kill it when it is over. */
static int
child_reap(const child *c, pump *p, double t0)
{
	int status = -1;
	pid_t r;

	for (;;) {
		r = waitpid(c->pid, &status, WNOHANG);
		if (r == c->pid)
			return (status);
		if (r < 0 && errno != EINTR)
			return (-1);
		if (now_ms() - t0 > P.timeout_ms) {
			p->timed_out = 1;
			kill(c->pid, SIGKILL);
			return (waitpid(c->pid, &status, 0) == c->pid ?
			    status : -1);
		}
		usleep(2000);
	}
}

/* Why the compiler did not make an image, as one FAIL record. */
static int
compile_failed(const char *kernel, const char *sm, int status, pump *p)
{
	const char *what = p->timed_out ? "was killed at the deadline" :
	    p->write_failed ? "stopped reading its input" :
	    !WIFEXITED(status) ? "did not exit" :
	    WEXITSTATUS(status) == 127 ? "could not be started" :
	    "refused the kernel";

	p->errbuf[p->err_used] = '\0';
	if (p->err_used > 0 && p->errbuf[p->err_used - 1] == '\n')
		p->errbuf[p->err_used - 1] = '\0';
	return (FAIL(kernel, "compile", "%s --sm %s %s: %s", P.compiler, sm,
	    what, p->errbuf));
}

/*
 * Compile the kernel with the compiler of this run and keep only its
 * verdict: the image must start with "NVPTXIMG 1".  The driver compiles it
 * again inside cuModuleLoadData; doing it here first gives a missing or
 * refusing compiler a clear reason of its own.
 */
static int
run_compiler(const char *kernel, const char *ptx)
{
	char sm[16];
	child c = { -1, -1, -1, -1 };
	pump p = { .input = ptx, .len = strlen(ptx) };
	int status = -1, ok;
	double t0;

	if (P.compiler == NULL || P.compiler[0] == '\0')
		return (FAIL(kernel, "compile", "no PTX compiler: give "
		    "--compiler PATH or set CUDA_NATIVE_PTX_COMPILER (the "
		    "staged nvptx-compile of the test-boot kit)"));
	if (access(P.compiler, X_OK) != 0)
		return (FAIL(kernel, "compile", "the PTX compiler %s is not "
		    "executable: %s (the staged build must carry "
		    "nvptx-compile)", P.compiler, strerror(errno)));
	snprintf(sm, sizeof(sm), "%u", P.sm);
	p.img = malloc(IMG_MAX);
	t0 = now_ms();
	if (p.img == NULL || child_start(&c, sm) != 0) {
		free(p.img);
		return (FAIL(kernel, "compile", "cannot start %s: %s",
		    P.compiler, strerror(errno)));
	}
	child_pump(&c, &p);
	close_fd(&c.in);
	close_fd(&c.out);
	close_fd(&c.err);
	status = child_reap(&c, &p, t0);
	ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && !p.timed_out &&
	    !p.write_failed;
	if (!ok) {
		ok = compile_failed(kernel, sm, status, &p);
	} else if (p.img_used < 10 || memcmp(p.img, "NVPTXIMG 1", 10) != 0) {
		ok = FAIL(kernel, "compile", "%s answered something that is "
		    "not NVPTXIMG 1", P.compiler);
	} else {
		ok = PASS(kernel, "compile", now_ms() - t0, "%s --sm %s made "
		    "%zu bytes of NVPTXIMG 1", P.compiler, sm, p.img_used);
	}
	free(p.img);
	return (ok);
}

/* ---- the driver run ------------------------------------------------- */

typedef struct run {
	const char	*name;
	const char	*ptx;		/* the text, with the target of this run */
	CUmodule	module;
	CUfunction	fn;
	CUdeviceptr	d_in, d_out;
	void		*h_in, *h_out;
	size_t		bytes;
	int		priv;		/* the kernel with a private array */
} run;

static int
verify_saxpy(const run *r, float a, float b)
{
	const float *in = r->h_in, *out = r->h_out;
	unsigned i, bad = 0, first = 0;

	for (i = 0; i < P.count; i++) {
		float want = fmaf(a, in[i], b);

		if (memcmp(&want, &out[i], sizeof(float)) != 0) {
			if (bad++ == 0)
				first = i;
		}
	}
	if (bad == 0)
		return (PASS(r->name, "verify", -1.0, "all %u elements equal "
		    "fmaf(%g, in[i], %g)", P.count, a, b));
	return (FAIL(r->name, "verify", "%u of %u elements wrong, the first "
	    "at %u: got %g, want %g", bad, P.count, first, out[first],
	    fmaf(a, in[first], b)));
}

/* Each thread wrote in[i] + k to word k of its own array and summed the
 * words back: 256 * in[i] + 0 + 1 + ... + 255.  A thread that shared its
 * array with another read that thread's words, and the sum shows it. */
static int
verify_priv(const run *r)
{
	const uint32_t *in = r->h_in, *out = r->h_out;
	unsigned i, bad = 0, first = 0;
	uint32_t want, first_want = 0;

	for (i = 0; i < P.count; i++) {
		want = PRIV_WORDS * in[i] + PRIV_WORDS * (PRIV_WORDS - 1) / 2;
		if (out[i] != want) {
			if (bad++ == 0) {
				first = i;
				first_want = want;
			}
		}
	}
	if (bad == 0)
		return (PASS(r->name, "verify", -1.0, "all %u threads read back "
		    "the %u-byte private array they wrote", P.count,
		    PRIV_WORDS * PRIV_WORD_BYTES));
	return (FAIL(r->name, "verify", "%u of %u threads read back a wrong "
	    "array, the first thread %u: got %#x, want %#x", bad, P.count,
	    first, out[first], first_want));
}

static int
verify_rev(const run *r)
{
	const uint32_t *in = r->h_in, *out = r->h_out;
	unsigned i, bad = 0, first = 0;

	for (i = 0; i < P.count; i++) {
		unsigned blk = i & ~(BLOCK - 1), t = i & (BLOCK - 1);

		if (out[i] != in[blk + (BLOCK - 1 - t)]) {
			if (bad++ == 0)
				first = i;
		}
	}
	if (bad == 0)
		return (PASS(r->name, "verify", -1.0, "all %u elements are "
		    "their block reversed through shared memory", P.count));
	return (FAIL(r->name, "verify", "%u of %u elements wrong, the first "
	    "at %u: got %#x, want %#x", bad, P.count, first, out[first],
	    in[(first & ~(BLOCK - 1)) + (BLOCK - 1 - (first & (BLOCK - 1)))]));
}

static void
fill_inputs(run *r, int is_float)
{
	unsigned i;

	for (i = 0; i < P.count; i++) {
		if (is_float)
			((float *)r->h_in)[i] = (float)(i % 4093) * 0.25f - 100.0f;
		else
			((uint32_t *)r->h_in)[i] = i * 2654435761u + 12345u;
	}
	memset(r->h_out, 0xa5, r->bytes);
}

static int
launch(run *r, int is_float)
{
	float a = 1.5f, b = -0.25f;
	unsigned n = P.count, blocks = (P.count + BLOCK - 1) / BLOCK;
	void *args_s[5] = { &r->d_out, &r->d_in, &a, &b, &n };
	void *args_r[2] = { &r->d_out, &r->d_in };
	double t0 = now_ms(), t1;
	CUresult res;

	res = cuLaunchKernel(r->fn, blocks, 1, 1, BLOCK, 1, 1, 0, NULL,
	    is_float ? args_s : args_r, NULL);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "launch", res));
	t1 = now_ms();
	PASS(r->name, "launch", t1 - t0, "cuLaunchKernel accepted %u blocks "
	    "of %u threads", blocks, BLOCK);
	res = cuCtxSynchronize();
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "synchronize", res));
	return (PASS(r->name, "synchronize", now_ms() - t0,
	    "cuCtxSynchronize returned (time: from the launch call)"));
}

/* The host side of a run: the buffers, the input and the 0xa5 output. */
static int
setup_host(run *r, int is_float)
{
	r->bytes = (size_t)P.count * 4;
	r->h_in = malloc(r->bytes);
	r->h_out = malloc(r->bytes);
	if (r->h_in == NULL || r->h_out == NULL)
		return (FAIL(r->name, "alloc_host", "malloc of %zu bytes "
		    "failed", r->bytes));
	fill_inputs(r, is_float);
	return (1);
}

static int
setup_buffers(run *r, int is_float)
{
	CUresult res;

	if (!setup_host(r, is_float))
		return (0);
	if ((res = cuMemAlloc(&r->d_in, r->bytes)) != CUDA_SUCCESS ||
	    (res = cuMemAlloc(&r->d_out, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemAlloc", res));
	if ((res = cuMemcpyHtoD(r->d_in, r->h_in, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemcpyHtoD", res));
	/* the output starts as the 0xa5 pattern, so an unwritten element shows */
	if ((res = cuMemcpyHtoD(r->d_out, r->h_out, r->bytes)) != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuMemcpyHtoD", res));
	return (PASS(r->name, "memory", -1.0, "2 x %zu bytes of video memory "
	    "allocated and the input copied in", r->bytes));
}

static int
load_function(run *r, const char *entry)
{
	CUresult res;
	double t0 = now_ms();

	res = cuModuleLoadData(&r->module, r->ptx);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuModuleLoadData", res));
	PASS(r->name, "module", now_ms() - t0, "cuModuleLoadData took %zu "
	    "bytes of PTX", strlen(r->ptx));
	res = cuModuleGetFunction(&r->fn, r->module, entry);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuModuleGetFunction", res));
	return (PASS(r->name, "function", -1.0, "cuModuleGetFunction found %s",
	    entry));
}

/* The function says how much local memory a thread needs: at least the
 * private array, or the compiled code did not keep it. */
static int
check_local(const run *r)
{
	int bytes = 0;
	CUresult res;

	res = cuFuncGetAttribute(&bytes, CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES,
	    r->fn);
	if (res != CUDA_SUCCESS)
		return (cu_fail(r->name, "cuFuncGetAttribute", res));
	if (bytes == 0 && P.launch_only) {
		step(r->name, "local_size", "not-run", -1.0, "the image of this "
		    "backend reports no local memory and runs no kernel "
		    "(--launch-only): the size was not checked");
		return (1);
	}
	if ((unsigned)bytes < PRIV_WORDS * PRIV_WORD_BYTES)
		return (FAIL(r->name, "local_size", "the function reports %d "
		    "bytes of local memory for each thread, the kernel needs "
		    "%u", bytes, PRIV_WORDS * PRIV_WORD_BYTES));
	return (PASS(r->name, "local_size", -1.0, "the function reports %d "
	    "bytes of local memory for each thread", bytes));
}

static void
run_cleanup(run *r)
{
	if (r->d_in != 0)
		cuMemFree(r->d_in);
	if (r->d_out != 0)
		cuMemFree(r->d_out);
	if (r->module != NULL)
		cuModuleUnload(r->module);
	free(r->h_in);
	free(r->h_out);
}

static int
run_kernel(run *r, const char *entry, int is_float)
{
	CUresult res;
	int ok;

	ok = run_compiler(r->name, r->ptx) && load_function(r, entry) &&
	    (!r->priv || check_local(r)) &&
	    setup_buffers(r, is_float) && launch(r, is_float);
	if (ok && P.launch_only) {
		step(r->name, "verify", "not-run", -1.0, "this backend runs no "
		    "kernel (--launch-only): the launch was accepted, the data "
		    "was not checked");
	} else if (ok) {
		res = cuMemcpyDtoH(r->h_out, r->d_out, r->bytes);
		if (res != CUDA_SUCCESS)
			ok = cu_fail(r->name, "cuMemcpyDtoH", res);
		else
			ok = is_float ? verify_saxpy(r, 1.5f, -0.25f) :
			    r->priv ? verify_priv(r) : verify_rev(r);
	}
	run_cleanup(r);
	return (ok);
}

/* ---- the runtime run ------------------------------------------------ */

/*
 * The runtime is loaded when asked for (--cudart), so that a stage without
 * it still runs the driver part.  The calls are the ones of
 * cuda_runtime_api.h; the library is dlopen'ed and each name resolved, and
 * a name that is missing is a FAIL that says which.  The kernel is
 * registered the way the generated code of clang's CUDA mode registers it:
 * a fat binary wrapper, then the host stub that stands for the kernel.
 */
typedef struct rt_api {
	void	*lib;
	void	**(*register_fatbin)(void *);
	void	(*unregister_fatbin)(void **);
	int	(*register_function)(void **, const void *, const char *,
		    const char *, int, void *, void *, void *, void *, int *);
	int	(*cuda_malloc)(void **, size_t);
	int	(*cuda_free)(void *);
	int	(*cuda_memcpy)(void *, const void *, size_t, int);
	int	(*launch)(const void *, dim3, dim3, void **, size_t, void *);
	int	(*sync)(void);
	const char *(*error_name)(int);
} rt_api;

#define RT_HOST_TO_DEVICE	1
#define RT_DEVICE_TO_HOST	2
#define FATBIN_WRAPPER_MAGIC	0x466243b1

struct fatbin_wrapper {
	int		magic;
	int		version;
	const void	*data;
	void		*unused;
};

static int
rt_load(rt_api *rt, const char *path)
{
	static const struct { const char *name; size_t off; } syms[] = {
		{ "__cudaRegisterFatBinary", offsetof(rt_api, register_fatbin) },
		{ "__cudaUnregisterFatBinary", offsetof(rt_api, unregister_fatbin) },
		{ "__cudaRegisterFunction", offsetof(rt_api, register_function) },
		{ "cudaMalloc", offsetof(rt_api, cuda_malloc) },
		{ "cudaFree", offsetof(rt_api, cuda_free) },
		{ "cudaMemcpy", offsetof(rt_api, cuda_memcpy) },
		{ "cudaLaunchKernel", offsetof(rt_api, launch) },
		{ "cudaDeviceSynchronize", offsetof(rt_api, sync) },
		{ "cudaGetErrorName", offsetof(rt_api, error_name) },
	};
	size_t i;

	memset(rt, 0, sizeof(*rt));
	rt->lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (rt->lib == NULL)
		return (FAIL("saxpy-rt", "dlopen", "the runtime %s did not "
		    "load: %s", path, dlerror()));
	for (i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
		void *sym = dlsym(rt->lib, syms[i].name);

		if (sym == NULL)
			return (FAIL("saxpy-rt", "dlsym", "the runtime %s has "
			    "no %s", path, syms[i].name));
		memcpy((char *)rt + syms[i].off, &sym, sizeof(sym));
	}
	return (PASS("saxpy-rt", "dlopen", -1.0, "%s loaded", path));
}

static int
rt_fail(const rt_api *rt, const char *what, int err)
{
	return (FAIL("saxpy-rt", what, "%s returned %s (%d)", what,
	    rt->error_name(err), err));
}

/* The container of this SDK (see lib/libcudart): one PTX member. */
static char *
rt_fatbin(const char *ptx)
{
	/* The container lives in the data of the program, a loaded object:
	 * the runtime reads a fat binary only where it knows the end.  One
	 * container at a time: the probe registers one and the kernel is
	 * small, so 16 KiB is the limit of its fixture. */
	static char buf[16384];
	size_t len = sizeof(buf);
	int n;

	if (strlen(ptx) + 512 > len)
		return (NULL);
	n = snprintf(buf, len, "CUDA-NATIVE-STUB-FATBIN 1\n"
	    "member kind=ptx sm=%u size=%zu sha256="
	    "0000000000000000000000000000000000000000000000000000000000000000\n"
	    "---\n", P.sm, strlen(ptx));
	memcpy(buf + n, ptx, strlen(ptx) + 1);
	return (buf);
}

static int
rt_register(rt_api *rt, void ***handle, char **image, struct fatbin_wrapper *w)
{
	static char host_stub;
	int err;

	*image = rt_fatbin(saxpy_text);
	if (*image == NULL)
		return (FAIL("saxpy-rt", "register", "malloc failed"));
	w->magic = FATBIN_WRAPPER_MAGIC;
	w->version = 1;
	w->data = *image;
	w->unused = NULL;
	*handle = rt->register_fatbin(w);
	if (*handle == NULL)
		return (FAIL("saxpy-rt", "register", "__cudaRegisterFatBinary "
		    "refused the fat binary (the reason is on standard error)"));
	err = rt->register_function(*handle, &host_stub, "saxpy", "saxpy",
	    -1, NULL, NULL, NULL, NULL, NULL);
	if (err != 0)
		return (rt_fail(rt, "__cudaRegisterFunction", err));
	P.rt_stub = &host_stub;
	return (PASS("saxpy-rt", "register", -1.0, "the fat binary and the "
	    "host stub of saxpy are registered"));
}

static int
rt_copy_in(const rt_api *rt, run *r)
{
	int err;

	if ((err = rt->cuda_malloc((void **)&r->d_in, r->bytes)) != 0 ||
	    (err = rt->cuda_malloc((void **)&r->d_out, r->bytes)) != 0)
		return (rt_fail(rt, "cudaMalloc", err));
	err = rt->cuda_memcpy((void *)r->d_in, r->h_in, r->bytes,
	    RT_HOST_TO_DEVICE);
	if (err == 0)
		err = rt->cuda_memcpy((void *)r->d_out, r->h_out, r->bytes,
		    RT_HOST_TO_DEVICE);
	if (err != 0)
		return (rt_fail(rt, "cudaMemcpy", err));
	return (PASS(r->name, "memory", -1.0, "cudaMalloc and cudaMemcpy: 2 x "
	    "%zu bytes", r->bytes));
}

static int
rt_launch(const rt_api *rt, run *r)
{
	float a = 1.5f, b = -0.25f;
	unsigned n = P.count;
	void *args[5] = { &r->d_out, &r->d_in, &a, &b, &n };
	dim3 grid = { (P.count + BLOCK - 1) / BLOCK, 1, 1 };
	dim3 block = { BLOCK, 1, 1 };
	double t0 = now_ms();
	int err;

	err = rt->launch(P.rt_stub, grid, block, args, 0, NULL);
	if (err != 0)
		return (rt_fail(rt, "cudaLaunchKernel", err));
	PASS(r->name, "launch", now_ms() - t0, "cudaLaunchKernel accepted %u "
	    "blocks of %u threads", grid.x, BLOCK);
	if ((err = rt->sync()) != 0)
		return (rt_fail(rt, "cudaDeviceSynchronize", err));
	return (PASS(r->name, "synchronize", now_ms() - t0,
	    "cudaDeviceSynchronize returned"));
}

static int
rt_body(rt_api *rt, run *r)
{
	void **handle = NULL;
	char *image = NULL;
	struct fatbin_wrapper wrapper;
	int ok, err;

	ok = rt_register(rt, &handle, &image, &wrapper) &&
	    setup_host(r, 1) && rt_copy_in(rt, r) && rt_launch(rt, r);
	if (ok && P.launch_only) {
		step(r->name, "verify", "not-run", -1.0, "this backend runs no "
		    "kernel (--launch-only): the launch was accepted, the data "
		    "was not checked");
	} else if (ok) {
		err = rt->cuda_memcpy(r->h_out, (void *)r->d_out, r->bytes,
		    RT_DEVICE_TO_HOST);
		ok = err != 0 ? rt_fail(rt, "cudaMemcpy", err) :
		    verify_saxpy(r, 1.5f, -0.25f);
	}
	if (r->d_in != 0)
		rt->cuda_free((void *)r->d_in);
	if (r->d_out != 0)
		rt->cuda_free((void *)r->d_out);
	if (handle != NULL)
		rt->unregister_fatbin(handle);
	return (ok);
}

static int
cudart_run(void)
{
	rt_api rt;
	run r = { .name = "saxpy-rt", .ptx = saxpy_text };
	int ok;

	if (!rt_load(&rt, P.cudart_path))
		return (0);
	ok = rt_body(&rt, &r);
	free(r.h_in);
	free(r.h_out);
	return (ok);
}

/* ---- main ----------------------------------------------------------- */

static void
usage(FILE *f)
{
	fputs("usage: cuda_launch_probe [--json | --jsonl] [--compiler PATH]\n"
	    "       [--sm N] [--count N] [--device N] [--launch-only]\n"
	    "       [--timeout MS]\n"
	    "       [--cudart [LIBRARY]]\n"
	    "       cuda_launch_probe --help\n"
	    "Compiles a saxpy kernel and a shared-memory kernel with the PTX\n"
	    "compiler, loads and launches them through libcuda and checks\n"
	    "every element they wrote.  --compiler (or\n"
	    "CUDA_NATIVE_PTX_COMPILER) names the nvptx-compile program; --sm\n"
	    "is major*10+minor (default 120) and the .target of the PTX;\n"
	    "--timeout is the most the compiler may take in milliseconds\n"
	    "(default 60000); --count is the number of\n"
	    "elements (default 1048576, a multiple of 256); --launch-only is\n"
	    "for a backend that runs no kernel: the data is not checked and\n"
	    "the record says so; --cudart also runs saxpy through the\n"
	    "runtime (LIBRARY defaults to libcudart-native.so.13).  Exit status: 0 all steps passed, 1 a step failed,\n"
	    "2 a wrong command line.  See cuda_launch_probe(1).\n", f);
}

#include "cuda_probe_args.h"

/* The options that take no value. */
static int
parse_flag(const char *a)
{
	if (strcmp(a, "--json") == 0)
		P.json = 1;
	else if (strcmp(a, "--jsonl") == 0)
		P.jsonl = 1;
	else if (strcmp(a, "--launch-only") == 0)
		P.launch_only = 1;
	else
		return (-1);
	return (0);
}

/* The options that take a number: --sm, --device and --count. */
static int
parse_number(const char *a, const char *value)
{
	unsigned v;

	if (strcmp(a, "--sm") == 0)
		return (parse_uint(value, 50, 999, &P.sm));
	if (strcmp(a, "--timeout") == 0)
		return (parse_uint(value, 1, TIMEOUT_MAX_MS, &P.timeout_ms));
	if (strcmp(a, "--device") == 0) {
		if (parse_uint(value, 0, 63, &v) != 0)
			return (-1);
		P.device_index = (int)v;
		return (0);
	}
	if (strcmp(a, "--count") == 0)
		return (parse_uint(value, BLOCK, 1u << 26, &P.count) == 0 &&
		    P.count % BLOCK == 0 ? 0 : -1);
	return (-1);
}

/* One option at argv[*i]; *i moves past a value it takes.  0: understood. */
static int
parse_option(int argc, char **argv, int *i)
{
	const char *a = argv[*i];
	int hasarg = *i + 1 < argc;

	if (parse_flag(a) == 0)
		return (0);
	if (strcmp(a, "--cudart") == 0) {
		P.cudart = 1;
		if (hasarg && argv[*i + 1][0] != '-')
			P.cudart_path = argv[++*i];
		return (0);
	}
	if (strcmp(a, "--compiler") == 0 && hasarg) {
		P.compiler = argv[++*i];
		return (0);
	}
	if (hasarg && parse_number(a, argv[*i + 1]) == 0) {
		++*i;
		return (0);
	}
	return (-1);
}

static int
parse_args(int argc, char **argv)
{
	int i;

	P.sm = DEFAULT_SM;
	P.count = DEFAULT_COUNT;
	P.timeout_ms = COMPILE_TIMEOUT_MS;
	P.compiler = getenv("CUDA_NATIVE_PTX_COMPILER");
	P.cudart_path = DEFAULT_CUDART;
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--help") == 0) {
			usage(stdout);
			exit(0);
		}
		if (parse_option(argc, argv, &i) != 0) {
			fprintf(stderr, "cuda_launch_probe: bad argument '%s'\n",
			    argv[i]);
			usage(stderr);
			return (2);
		}
	}
	if (P.json && P.jsonl) {
		fprintf(stderr, "cuda_launch_probe: --json and --jsonl "
		    "exclude each other\n");
		return (2);
	}
	return (0);
}

static int
open_device(CUcontext *ctx)
{
	CUdevice dev;
	CUresult res;
	int count = 0;

	if ((res = cuInit(0)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuInit", res));
	PASS("driver", "cuInit", -1.0, "cuInit returned CUDA_SUCCESS");
	if ((res = cuDeviceGetCount(&count)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGetCount", res));
	if ((res = cuDeviceGet(&dev, P.device_index)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGet", res));
	if ((res = cuDeviceGetName(P.gpu, sizeof(P.gpu), dev)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuDeviceGetName", res));
	PASS("driver", "cuDeviceGet", -1.0, "device %d of %d is %s",
	    P.device_index, count, P.gpu);
	if ((res = cuCtxCreate(ctx, CU_CTX_SCHED_AUTO, dev)) != CUDA_SUCCESS)
		return (cu_fail("driver", "cuCtxCreate", res));
	/* cuCtxCreate of this library does not make the context current */
	if ((res = cuCtxSetCurrent(*ctx)) != CUDA_SUCCESS) {
		cuCtxDestroy(*ctx);
		*ctx = NULL;
		return (cu_fail("driver", "cuCtxSetCurrent", res));
	}
	return (PASS("driver", "cuCtxCreate", -1.0, "a context on %s, made "
	    "current", P.gpu));
}

int
main(int argc, char **argv)
{
	run saxpy = { .name = "saxpy" };
	run rev = { .name = "revblock" };
	run priv = { .name = "privarr", .priv = 1 };
	CUcontext ctx = NULL;
	int rc;

	if ((rc = parse_args(argc, argv)) != 0)
		return (rc);
	saxpy.ptx = ptx_for_target(saxpy_ptx, saxpy_text, sizeof(saxpy_text));
	rev.ptx = ptx_for_target(revblock_ptx, revblock_text,
	    sizeof(revblock_text));
	priv.ptx = ptx_for_target(privarr_ptx, privarr_text,
	    sizeof(privarr_text));
	if (saxpy.ptx == NULL || rev.ptx == NULL || priv.ptx == NULL) {
		fprintf(stderr, "cuda_launch_probe: the PTX has no target line\n");
		return (2);
	}
	/* a compiler that exits before it reads its input is an error to
	 * report, not a signal that ends the probe */
	signal(SIGPIPE, SIG_IGN);
	/* libcuda starts the compiler the environment names: ours */
	if (P.compiler != NULL && P.compiler[0] != '\0')
		setenv("CUDA_NATIVE_PTX_COMPILER", P.compiler, 1);
	if (open_device(&ctx)) {
		run_kernel(&saxpy, "saxpy", 1);
		run_kernel(&rev, "revblock", 0);
		run_kernel(&priv, "privarr", 0);
		if (P.cudart)
			cudart_run();
		cuCtxDestroy(ctx);
	}
	finish();
	return (P.nfail > 0 || P.nrec == 0 ? 1 : 0);
}
