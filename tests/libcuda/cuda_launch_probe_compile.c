/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_compile.c - the PTX of the kernels and the compiler.
 *
 * The PTX of the two kernels is here, rewritten for the target of this run
 * (the .target line), and the compiler that makes the image of it: the
 * child process is fed the PTX and its answer is collected under one
 * deadline.  A compiler that is missing, that cannot be started, that
 * refuses the kernel or that does not answer in time is a FAIL that names
 * it, never a skipped step.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cuda_launch_probe_internal.h"

static const char saxpy_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n\n"
    ".visible .entry saxpy(\n"
    "\t.param .u64 saxpy_param_0,\n\t.param .u64 saxpy_param_1,\n"
    "\t.param .f32 saxpy_param_2,\n\t.param .f32 saxpy_param_3,\n"
    "\t.param .u32 saxpy_param_4\n)\n{\n"
    "\t.reg .pred %p<2>;\n\t.reg .b32 %r<6>;\n\t.reg .f32 %f<5>;\n"
    "\t.reg .b64 %rd<8>;\n\n"
    "\tld.param.u64 %rd1, [saxpy_param_0];\n"
    "\tld.param.u64 %rd2, [saxpy_param_1];\n"
    "\tld.param.f32 %f1, [saxpy_param_2];\n"
    "\tld.param.f32 %f2, [saxpy_param_3];\n"
    "\tld.param.u32 %r1, [saxpy_param_4];\n"
    "\tmov.u32 %r2, %ctaid.x;\n\tmov.u32 %r3, %ntid.x;\n"
    "\tmov.u32 %r4, %tid.x;\n\tmad.lo.s32 %r5, %r2, %r3, %r4;\n"
    "\tsetp.ge.u32 %p1, %r5, %r1;\n\t@%p1 bra DONE;\n"
    "\tcvta.to.global.u64 %rd3, %rd2;\n\tcvta.to.global.u64 %rd4, %rd1;\n"
    "\tmul.wide.u32 %rd5, %r5, 4;\n"
    "\tadd.s64 %rd6, %rd3, %rd5;\n\tadd.s64 %rd7, %rd4, %rd5;\n"
    "\tld.global.f32 %f3, [%rd6];\n"
    "\tmad.rn.f32 %f4, %f1, %f3, %f2;\n"
    "\tst.global.f32 [%rd7], %f4;\n"
    "DONE:\n\tret;\n}\n";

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
    "\tadd.s64 %rd11, %rd7, %rd10;\n"
    "\tld.shared.u32 %r7, [%rd11];\n"
    "\tadd.s64 %rd12, %rd4, %rd5;\n\tst.global.u32 [%rd12], %r7;\n"
    "\tret;\n}\n";

/*
 * The PTX of a kernel for the target of this run: the text above says
 * sm_120, and the line is rewritten to sm_<N> so that --sm names the target
 * of what is compiled, loaded and reported.
 */
static char saxpy_text[sizeof(saxpy_ptx) + 8], revblock_text[sizeof(revblock_ptx) + 8];
static const char *saxpy_ready, *revblock_ready;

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

/*
 * The PTX of both kernels, rewritten for the target of this run.  0 when
 * the text has no target line: the caller says so and stops.
 */
int
ptx_prepare(void)
{
	saxpy_ready = ptx_for_target(saxpy_ptx, saxpy_text, sizeof(saxpy_text));
	revblock_ready = ptx_for_target(revblock_ptx, revblock_text,
	    sizeof(revblock_text));
	if (saxpy_ready == NULL || revblock_ready == NULL)
		return (-1);
	return (0);
}

const char *
ptx_saxpy(void)
{
	return (saxpy_ready);
}

const char *
ptx_revblock(void)
{
	return (revblock_ready);
}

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
int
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
