/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The helper process of the compiler seam: the program that reads PTX on
 * its standard input and writes the code of the GPU on its standard output.
 * The helper is started per module, given the PTX and waited for; it gets
 * nothing else of ours.  When the call gives up, the helper is killed; a
 * helper that starts a process of its own leaves that one behind.
 *
 * The format of the answer of the helper is read in cuda_compiler.c.  The
 * exit status of the helper is 0 when it succeeded; anything else is a
 * refusal, and the first lines of its standard error are the diagnostic.
 */
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../cuda-native/ptxas/ptx_lower.h"
#include "cuda_compiler_internal.h"
#include "cuda_internal.h"

extern char **environ;

#define COMPILER_DEFAULT "/usr/local/libexec/cuda-native/nvptx-compile"
#define COMPILER_OUTPUT_MAX (64UL * 1024 * 1024)
#define COMPILER_TIMEOUT_MS 120000
#define COMPILER_TIMEOUT_CEILING_MS 3600000

static const char *
compiler_path(void)
{
	const char *path = getenv("CUDA_NATIVE_PTX_COMPILER");

	/* A privileged process runs the installed compiler and no other. */
	if (issetugid())
		return (COMPILER_DEFAULT);
	return (path != NULL && *path != '\0' ? path : COMPILER_DEFAULT);
}

/* The time the helper gets, in milliseconds: CUDA_NATIVE_PTX_TIMEOUT_MS or
 * two minutes. */
static long
compiler_timeout_ms(void)
{
	const char *text = getenv("CUDA_NATIVE_PTX_TIMEOUT_MS");
	char *end;
	long value;

	if (text == NULL || *text == '\0' || issetugid())
		return (COMPILER_TIMEOUT_MS);
	value = strtol(text, &end, 10);
	if (*end != '\0' || value < 1 || value > COMPILER_TIMEOUT_CEILING_MS)
		return (COMPILER_TIMEOUT_MS);
	return (value);
}

static long
elapsed_ms(const struct timespec *start)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return ((now.tv_sec - start->tv_sec) * 1000 +
	    (now.tv_nsec - start->tv_nsec) / 1000000);
}

/* The helper process and the descriptors we hold to it: one socket for its
 * standard input and output, one pipe for its standard error. */
typedef struct helper {
	pid_t pid;
	int sock;
	int err;
} helper;

static void
helper_close(helper *h)
{
	int status;

	if (h->pid > 0) {
		kill(h->pid, SIGKILL);
		(void)waitpid(h->pid, &status, 0);
		h->pid = -1;
	}
	if (h->sock >= 0)
		close(h->sock);
	if (h->err >= 0)
		close(h->err);
	h->sock = h->err = -1;
}

static int
helper_start(helper *h, const char *path, unsigned sm)
{
	posix_spawn_file_actions_t actions;
	char sm_text[16];
	char *argv[4];
	int sock[2], err[2], rc;

	snprintf(sm_text, sizeof(sm_text), "%u", sm);
	argv[0] = (char *)path;
	argv[1] = (char *)"--sm";
	argv[2] = sm_text;
	argv[3] = NULL;
	/* Close-on-exec from the start: a helper that another thread starts
	 * at the same time does not inherit what we hold. */
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sock) != 0)
		return (-1);
	if (pipe2(err, O_CLOEXEC) != 0) {
		close(sock[0]);
		close(sock[1]);
		return (-1);
	}
	/* The dup2 below clears the flag on the three the child keeps. */
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, sock[1], 0);
	posix_spawn_file_actions_adddup2(&actions, sock[1], 1);
	posix_spawn_file_actions_adddup2(&actions, err[1], 2);
	/* The helper gets nothing else of ours: not the RM client, not a
	 * device descriptor. */
	posix_spawn_file_actions_addclosefrom_np(&actions, 3);
	rc = posix_spawn(&h->pid, path, &actions, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&actions);
	close(sock[1]);
	close(err[1]);
	h->sock = sock[0];
	h->err = err[0];
	if (rc != 0) {
		h->pid = -1;
		helper_close(h);
		return (-1);
	}
	(void)fcntl(h->sock, F_SETFL, O_NONBLOCK);
	(void)fcntl(h->err, F_SETFL, O_NONBLOCK);
	return (0);
}

/* What flows between us and the helper. */
typedef struct io {
	const char *in;
	size_t in_len, sent;
	int input_open, out_open, err_open;
	unsigned char *out;
	size_t out_len, out_cap;
	char err_text[CUDA_COMPILER_MESSAGE_MAX];
	size_t err_len;
	/* The deadline of the whole run, and the helper's name for the
	 * messages. */
	struct timespec start;
	long timeout_ms;
	const char *path;
} io;

static void
io_send(helper *h, io *s)
{
	ssize_t w = send(h->sock, s->in + s->sent, s->in_len - s->sent,
	    MSG_NOSIGNAL);

	if (w > 0)
		s->sent += (size_t)w;
	else if (w < 0 && errno != EAGAIN && errno != EINTR)
		s->input_open = 0;	/* the helper stopped reading */
	if (s->sent == s->in_len) {
		shutdown(h->sock, SHUT_WR);
		s->input_open = 0;
	}
}

/* Append bytes to the answer; 0, or a CUDA result on failure. */
static CUresult
io_append(io *s, const unsigned char *buf, size_t n, char *diag,
    size_t diag_size)
{
	size_t cap = s->out_cap;
	unsigned char *g;

	if (s->out_len + n > COMPILER_OUTPUT_MAX) {
		cuda_compiler_diag_set(diag, diag_size,
		    "the PTX compiler's answer is too large");
		return (CUDA_ERROR_UNKNOWN);
	}
	if (s->out_len + n > cap) {
		cap = cap ? cap * 2 : 65536;
		while (cap < s->out_len + n)
			cap *= 2;
		g = realloc(s->out, cap);
		if (g == NULL) {
			cuda_compiler_diag_set(diag, diag_size,
			    "out of memory");
			return (CUDA_ERROR_OUT_OF_MEMORY);
		}
		s->out = g;
		s->out_cap = cap;
	}
	memcpy(s->out + s->out_len, buf, n);
	s->out_len += n;
	return (CUDA_SUCCESS);
}

static CUresult
io_recv_out(helper *h, io *s, char *diag, size_t diag_size)
{
	unsigned char buf[8192];
	ssize_t r = recv(h->sock, buf, sizeof(buf), 0);

	if (r > 0)
		return (io_append(s, buf, (size_t)r, diag, diag_size));
	if (r == 0 || (errno != EAGAIN && errno != EINTR))
		s->out_open = 0;
	return (CUDA_SUCCESS);
}

static void
io_recv_err(helper *h, io *s)
{
	char buf[512];
	ssize_t r = read(h->err, buf, sizeof(buf));
	size_t room = sizeof(s->err_text) - 1 - s->err_len;

	if (r > 0) {
		if ((size_t)r > room)
			r = (ssize_t)room;
		memcpy(s->err_text + s->err_len, buf, (size_t)r);
		s->err_len += (size_t)r;
	} else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
		s->err_open = 0;
	}
}

/* One round of the poll loop: the descriptors that are ready are served. */
static CUresult
io_round(helper *h, io *s, int timeout_ms, char *diag, size_t diag_size)
{
	struct pollfd fds[2];
	int nfds = 0, i_sock = -1, i_err = -1;
	CUresult result = CUDA_SUCCESS;

	if (s->out_open) {
		fds[nfds].fd = h->sock;
		fds[nfds].events = POLLIN | (s->input_open ? POLLOUT : 0);
		i_sock = nfds++;
	}
	if (s->err_open) {
		fds[nfds].fd = h->err;
		fds[nfds].events = POLLIN;
		i_err = nfds++;
	}
	if (poll(fds, nfds, timeout_ms) < 0) {
		if (errno == EINTR)
			return (CUDA_SUCCESS);	/* the loop asks again */
		cuda_compiler_diag_set(diag, diag_size, "poll failed");
		return (CUDA_ERROR_UNKNOWN);
	}
	if (i_sock >= 0 && (fds[i_sock].revents & POLLOUT) && s->input_open)
		io_send(h, s);
	if (i_sock >= 0 && (fds[i_sock].revents & (POLLIN | POLLHUP | POLLERR)))
		result = io_recv_out(h, s, diag, diag_size);
	if (result == CUDA_SUCCESS && i_err >= 0 &&
	    (fds[i_err].revents & (POLLIN | POLLHUP | POLLERR)))
		io_recv_err(h, s);
	return (result);
}

/* Feed the helper its input and collect its answer and its complaints. */
static CUresult
io_pump(helper *h, io *s, char *diag, size_t diag_size)
{
	CUresult result;
	long left;

	s->input_open = 1;
	s->out_open = s->err_open = 1;
	if (s->in_len == 0) {
		shutdown(h->sock, SHUT_WR);
		s->input_open = 0;
	}
	while (s->out_open || s->err_open) {
		left = s->timeout_ms - elapsed_ms(&s->start);
		if (left <= 0) {
			snprintf(s->err_text, sizeof(s->err_text), "the PTX "
			    "compiler %s did not finish within %ld ms: raise "
			    "CUDA_NATIVE_PTX_TIMEOUT_MS", s->path,
			    s->timeout_ms);
			cuda_compiler_diag_set(diag, diag_size, s->err_text);
			return (CUDA_ERROR_UNKNOWN);
		}
		result = io_round(h, s, (int)left, diag, diag_size);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	return (CUDA_SUCCESS);
}

/* Wait for the helper to exit, until the deadline; it is killed by the
 * caller when this gives up. */
static int
helper_wait(helper *h, const io *s, int *status)
{
	struct timespec pause = { 0, 5 * 1000 * 1000 };
	pid_t r;

	for (;;) {
		r = waitpid(h->pid, status, WNOHANG);
		if (r == h->pid) {
			h->pid = -1;
			return (0);
		}
		if (r < 0 && errno != EINTR) {
			h->pid = -1;	/* gone: nothing left to kill */
			return (-1);
		}
		if (elapsed_ms(&s->start) >= s->timeout_ms)
			return (-1);
		nanosleep(&pause, NULL);
	}
}

/* The helper is done talking: its exit status and, if it succeeded, its
 * answer. */
static CUresult
helper_result(helper *h, io *s, cuda_code *code, char *diag, size_t diag_size)
{
	char *nl;
	int status;

	s->err_text[s->err_len] = '\0';
	nl = strchr(s->err_text, '\n');
	if (nl != NULL && nl[1] == '\0')
		*nl = '\0';
	if (helper_wait(h, s, &status) != 0) {
		snprintf(s->err_text, sizeof(s->err_text), "the PTX compiler "
		    "%s closed its output and did not exit within %ld ms: "
		    "raise CUDA_NATIVE_PTX_TIMEOUT_MS", s->path,
		    s->timeout_ms);
		cuda_compiler_diag_set(diag, diag_size, s->err_text);
		return (CUDA_ERROR_UNKNOWN);
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		cuda_compiler_diag_set(diag, diag_size, s->err_text[0] != '\0' ?
		    s->err_text : "the PTX compiler refused the module");
		return (CUDA_ERROR_INVALID_PTX);
	}
	return (cuda_compiler_read_answer(s->out, s->out_len, s->path, code,
	    diag, diag_size));
}

CUresult
cuda_compiler_compile(const char *ptx, size_t len, unsigned sm,
    cuda_code *code, char *diag, size_t diag_size)
{
	const char *path = compiler_path();
	char *lowered;
	helper h = { -1, -1, -1 };
	io s;
	CUresult result;

	memset(code, 0, sizeof(*code));
	if (access(path, X_OK) != 0) {
		snprintf(s.err_text, sizeof(s.err_text), errno == ENOENT ?
		    "the PTX compiler %s is not installed: install it or set "
		    "CUDA_NATIVE_PTX_COMPILER" : "the PTX compiler %s is not "
		    "executable: check its permissions", path);
		cuda_compiler_diag_set(diag, diag_size, s.err_text);
		return (CUDA_ERROR_JIT_COMPILER_NOT_FOUND);
	}
	memset(&s, 0, sizeof(s));
	lowered = ptx_lower(ptx, len, &s.in_len);
	if (lowered == NULL) {
		cuda_compiler_diag_set(diag, diag_size,
		    "out of memory preparing PTX, try a smaller module");
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	s.in = lowered;
	s.path = path;
	s.timeout_ms = compiler_timeout_ms();
	clock_gettime(CLOCK_MONOTONIC, &s.start);
	if (helper_start(&h, path, sm) != 0) {
		free(lowered);
		cuda_compiler_diag_set(diag, diag_size, "the PTX compiler "
		    "could not be started");
		return (CUDA_ERROR_UNKNOWN);
	}
	result = io_pump(&h, &s, diag, diag_size);
	free(lowered);
	if (result == CUDA_SUCCESS)
		result = helper_result(&h, &s, code, diag, diag_size);
	helper_close(&h);
	free(s.out);
	return (result);
}
