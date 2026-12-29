/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_helper.c - the PTX compiler helper nvptx-compile, as ptxas runs it.
 * The contract is the one libcuda uses (lib/libcuda/cuda_compiler.c): the
 * helper is found at CUDA_NATIVE_PTX_COMPILER, or at the installed path
 * (the variable is ignored by a set-user-ID process), it reads PTX on its
 * standard input, writes an NVPTXIMG 1 answer on its standard output and
 * complains on its standard error; a status other than 0 is a refusal.
 * ptxas asks the helper what it can do by running "nvptx-compile --help"
 * and looking for the option names in the text it prints.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ptxas.h"
#include "ptx_lower.h"

extern char **environ;

/* The words of the command of a helper run, and the sizes around it. */
#define ARGV_MAX 10
#define IO_CHUNK 8192
#define NUMBER_TEXT_MAX 16
#define MS_PER_SECOND 1000L
#define NS_PER_MS 1000000L
#define POLL_FDS 3
#define HELP_TEXT_MAX 65536
#define WAIT_PAUSE_NS (5L * NS_PER_MS)

/* Time: O(1).  Space: O(1). */
const char *
ptxas_helper_path(void)
{
	const char *path = getenv(PTXAS_HELPER_ENV);

	if (issetugid())
		return PTXAS_HELPER_DEFAULT;
	return path != NULL && *path != '\0' ? path : PTXAS_HELPER_DEFAULT;
}

/* Time: O(1).  Space: O(1). */
static long
timeout_ms(void)
{
	const char *text = getenv(PTXAS_TIMEOUT_ENV);
	char *end;
	long value;

	if (text == NULL || *text == '\0' || issetugid())
		return PTXAS_TIMEOUT_DEFAULT_MS;
	value = strtol(text, &end, 10);
	if (*end != '\0' || value < 1 || value > PTXAS_TIMEOUT_CEILING_MS)
		return PTXAS_TIMEOUT_DEFAULT_MS;
	return value;
}

static long
elapsed_ms(const struct timespec *start)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (long)(now.tv_sec - start->tv_sec) * MS_PER_SECOND +
	    (now.tv_nsec - start->tv_nsec) / NS_PER_MS;
}

/* One run of the helper: its three pipes and what came back. */
struct run {
	pid_t pid;
	int in, out, err;	/* the parent's ends; -1 when closed */
	const char *input;
	size_t input_size, sent;
	uint8_t *answer;
	size_t answer_size, answer_cap;
	size_t answer_limit;
	char complaint[PTXAS_COMPLAINT_MAX];
	size_t complaint_size;
	struct timespec start;
	long limit_ms;
};

static void
close_fd(int *fd)
{
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
}

/* Time: O(1).  Space: O(1). */
static int
spawn_helper(struct run *r, const char *path, char *const argv[])
{
	posix_spawn_file_actions_t actions;
	int to_child[2], from_child[2], err_child[2], rc;

	if (pipe2(to_child, O_CLOEXEC) != 0)
		return -1;
	if (pipe2(from_child, O_CLOEXEC) != 0) {
		close(to_child[0]);
		close(to_child[1]);
		return -1;
	}
	if (pipe2(err_child, O_CLOEXEC) != 0) {
		close(to_child[0]);
		close(to_child[1]);
		close(from_child[0]);
		close(from_child[1]);
		return -1;
	}
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, to_child[0], 0);
	posix_spawn_file_actions_adddup2(&actions, from_child[1], 1);
	posix_spawn_file_actions_adddup2(&actions, err_child[1], 2);
	posix_spawn_file_actions_addclosefrom_np(&actions,
	    STDERR_FILENO + 1);
	rc = posix_spawn(&r->pid, path, &actions, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&actions);
	close(to_child[0]);
	close(from_child[1]);
	close(err_child[1]);
	r->in = to_child[1];
	r->out = from_child[0];
	r->err = err_child[0];
	if (rc != 0) {
		r->pid = -1;
		close_fd(&r->in);
		close_fd(&r->out);
		close_fd(&r->err);
		return -1;
	}
	(void)fcntl(r->in, F_SETFL, O_NONBLOCK);
	(void)fcntl(r->out, F_SETFL, O_NONBLOCK);
	(void)fcntl(r->err, F_SETFL, O_NONBLOCK);
	return 0;
}

/* Send what is left of the input. */
static void
pump_in(struct run *r)
{
	ssize_t w;

	if (r->sent < r->input_size) {
		w = write(r->in, r->input + r->sent, r->input_size - r->sent);
		if (w > 0)
			r->sent += (size_t)w;
		else if (w < 0 && errno != EAGAIN && errno != EINTR)
			r->sent = r->input_size;
	}
	if (r->sent >= r->input_size)
		close_fd(&r->in);
}

/* Read what the helper wrote; 0, or -1 when the answer is too large. */
static int
pump_out(struct run *r)
{
	uint8_t buf[IO_CHUNK];
	ssize_t n = read(r->out, buf, sizeof(buf));
	uint8_t *grown;
	size_t cap;

	if (n <= 0) {
		if (n == 0 || (errno != EAGAIN && errno != EINTR))
			close_fd(&r->out);
		return 0;
	}
	if (r->answer_size + (size_t)n > r->answer_limit)
		return -1;
	if (r->answer_size + (size_t)n > r->answer_cap) {
		cap = r->answer_cap != 0 ? r->answer_cap * 2 : IO_CHUNK * 8;
		while (cap < r->answer_size + (size_t)n)
			cap *= 2;
		grown = realloc(r->answer, cap);
		if (grown == NULL)
			return -1;
		r->answer = grown;
		r->answer_cap = cap;
	}
	memcpy(r->answer + r->answer_size, buf, (size_t)n);
	r->answer_size += (size_t)n;
	return 0;
}

static void
pump_err(struct run *r)
{
	char buf[IO_CHUNK];
	ssize_t n = read(r->err, buf, sizeof(buf));
	size_t room = sizeof(r->complaint) - 1 - r->complaint_size;

	if (n <= 0) {
		if (n == 0 || (errno != EAGAIN && errno != EINTR))
			close_fd(&r->err);
		return;
	}
	if ((size_t)n > room)
		n = (ssize_t)room;
	memcpy(r->complaint + r->complaint_size, buf, (size_t)n);
	r->complaint_size += (size_t)n;
}

/* Feed, read and wait until the helper closed its output and complaints.
 * Returns 0, or -1 with a text in r->complaint for a failure of ours. */
static int
pump(struct run *r)
{
	struct pollfd fds[POLL_FDS];

	if (r->input_size == 0)
		close_fd(&r->in);
	while (r->out >= 0 || r->err >= 0) {
		long left = r->limit_ms - elapsed_ms(&r->start);
		int n = 0, i_in = -1, i_out = -1, i_err = -1;

		if (left <= 0) {
			snprintf(r->complaint, sizeof(r->complaint), "the PTX "
			    "compiler did not finish within %ld ms: raise "
			    PTXAS_TIMEOUT_ENV, r->limit_ms);
			return -1;
		}
		if (r->in >= 0) {
			fds[n].fd = r->in;
			fds[n].events = POLLOUT;
			i_in = n++;
		}
		if (r->out >= 0) {
			fds[n].fd = r->out;
			fds[n].events = POLLIN;
			i_out = n++;
		}
		if (r->err >= 0) {
			fds[n].fd = r->err;
			fds[n].events = POLLIN;
			i_err = n++;
		}
		if (poll(fds, (nfds_t)n, (int)left) < 0 && errno != EINTR)
			return -1;
		if (i_in >= 0 && fds[i_in].revents != 0)
			pump_in(r);
		if (i_out >= 0 && fds[i_out].revents != 0 && pump_out(r) != 0) {
			snprintf(r->complaint, sizeof(r->complaint), "the PTX "
			    "compiler's answer is too large or memory ran out");
			return -1;
		}
		if (i_err >= 0 && fds[i_err].revents != 0)
			pump_err(r);
	}
	return 0;
}

/* The ways the helper ends. */
enum helper_end {
	END_TIMEOUT = -1,	/* it did not exit by the deadline */
	END_REFUSED = 0,	/* it exited with a status other than 0 */
	END_OK = 1,		/* it exited with status 0 */
	END_SIGNAL = 2		/* a signal ended it, or it could not be waited for */
};

/* Wait for the exit of the helper. */
static int
wait_exit(struct run *r)
{
	struct timespec pause = { 0, WAIT_PAUSE_NS };
	int status;
	pid_t w;

	for (;;) {
		w = waitpid(r->pid, &status, WNOHANG);
		if (w == r->pid) {
			r->pid = -1;
			if (!WIFEXITED(status))
				return END_SIGNAL;
			return WEXITSTATUS(status) == 0 ? END_OK : END_REFUSED;
		}
		if (w < 0 && errno != EINTR) {
			r->pid = -1;
			return END_SIGNAL;
		}
		if (elapsed_ms(&r->start) >= r->limit_ms)
			return END_TIMEOUT;
		nanosleep(&pause, NULL);
	}
}

static void
run_cleanup(struct run *r)
{
	int status;

	if (r->pid > 0) {
		kill(r->pid, SIGKILL);
		(void)waitpid(r->pid, &status, 0);
	}
	close_fd(&r->in);
	close_fd(&r->out);
	close_fd(&r->err);
}

/* Trim the complaint of the helper: the end of line and the blanks. */
static void
trim(char *text)
{
	size_t n = strlen(text);

	while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r' ||
	    text[n - 1] == ' '))
		text[--n] = '\0';
}

/* Run the helper with the words of argv (argv[0] is its path), the input on
 * its standard input.  A SIGPIPE from a helper that stops reading is
 * ignored by main(). */
static void
run_helper(char *const argv[], const char *input, size_t input_size,
    size_t answer_limit, struct ptxas_helper_result *result)
{
	struct run r;
	const char *path = argv[0];
	int exited;

	memset(&r, 0, sizeof(r));
	r.pid = r.in = r.out = r.err = -1;
	r.input = input;
	r.input_size = input_size;
	r.answer_limit = answer_limit;
	r.limit_ms = timeout_ms();
	clock_gettime(CLOCK_MONOTONIC, &r.start);
	snprintf(result->path, sizeof(result->path), "%s", path);
	result->status = PTXAS_HELPER_FAILED;
	if (access(path, X_OK) != 0) {
		snprintf(result->complaint, sizeof(result->complaint),
		    errno == ENOENT ? "the PTX compiler %s is not installed: "
		    "install it or set " PTXAS_HELPER_ENV :
		    "the PTX compiler %s is not executable: check its "
		    "permissions", path);
		return;
	}
	if (spawn_helper(&r, path, argv) != 0) {
		snprintf(result->complaint, sizeof(result->complaint),
		    "the PTX compiler %s could not be started", path);
		return;
	}
	if (pump(&r) != 0) {
		snprintf(result->complaint, sizeof(result->complaint), "%s",
		    r.complaint[0] != '\0' ? r.complaint : "reading the "
		    "PTX compiler failed");
		run_cleanup(&r);
		free(r.answer);
		return;
	}
	exited = wait_exit(&r);
	r.complaint[r.complaint_size] = '\0';
	trim(r.complaint);
	if (exited == END_TIMEOUT) {
		snprintf(result->complaint, sizeof(result->complaint), "the "
		    "PTX compiler %s closed its output and did not exit "
		    "within %ld ms: raise " PTXAS_TIMEOUT_ENV, path,
		    r.limit_ms);
	} else if (exited == END_SIGNAL) {
		snprintf(result->complaint, sizeof(result->complaint), "the "
		    "PTX compiler %s was ended by a signal: it crashed", path);
	} else if (exited == END_REFUSED) {
		snprintf(result->complaint, sizeof(result->complaint), "%s",
		    r.complaint[0] != '\0' ? r.complaint : "the PTX compiler "
		    "refused the module");
		result->status = PTXAS_HELPER_REFUSED;
	} else {
		result->status = PTXAS_HELPER_OK;
		result->answer = r.answer;
		result->answer_size = r.answer_size;
		r.answer = NULL;
	}
	run_cleanup(&r);
	free(r.answer);
}

/* Is the word one of the words of the text?  The words end at a blank or one
 * of the characters a usage line puts around an option. */
static int
has_word(const char *text, const char *word)
{
	static const char stops[] = " \t\r\n[]|,;:()<>=";
	size_t len = strlen(word);
	const char *p = text;

	while (*p != '\0') {
		size_t n;

		while (*p != '\0' && strchr(stops, *p) != NULL)
			p++;
		for (n = 0; p[n] != '\0' && strchr(stops, p[n]) == NULL; n++)
			;
		if (n == len && strncmp(p, word, len) == 0)
			return 1;
		p += n;
	}
	return 0;
}

/* Time: O(help text).  Space: O(help text). */
int
ptxas_helper_probe(struct ptxas_helper_caps *caps, char *complaint, size_t size)
{
	struct ptxas_helper_result result;
	char *argv[3];
	char *text;

	memset(&result, 0, sizeof(result));
	memset(caps, 0, sizeof(*caps));
	argv[0] = (char *)ptxas_helper_path();
	argv[1] = (char *)"--help";
	argv[2] = NULL;
	run_helper(argv, "", 0, HELP_TEXT_MAX, &result);
	if (result.status == PTXAS_HELPER_FAILED) {
		snprintf(complaint, size, "%s", result.complaint);
		free(result.answer);
		return -1;
	}
	/* The help text is what the helper writes on its standard output. */
	if (result.status == PTXAS_HELPER_OK && result.answer != NULL &&
	    (text = malloc(result.answer_size + 1)) != NULL) {
		memcpy(text, result.answer, result.answer_size);
		text[result.answer_size] = '\0';
		caps->opt = has_word(text, PTXAS_HELPER_OPT_FLAG);
		caps->maxreg = has_word(text, PTXAS_HELPER_MAXREG_FLAG);
		free(text);
	}
	free(result.answer);
	return 0;
}

/* Time: O(PTX bytes + answer bytes).  Space: O(answer bytes). */
void
ptxas_helper_run(const struct ptxas_input *input, unsigned sm,
    const struct ptxas_options *options, int pass_opt, int pass_maxreg,
    struct ptxas_helper_result *result)
{
	char sm_text[NUMBER_TEXT_MAX], opt_text[NUMBER_TEXT_MAX];
	char reg_text[NUMBER_TEXT_MAX];
	char *lowered;
	size_t length;
	char *argv[ARGV_MAX];
	int n = 0;

	memset(result, 0, sizeof(*result));
	snprintf(sm_text, sizeof(sm_text), "%u", sm);
	argv[n++] = (char *)ptxas_helper_path();
	argv[n++] = (char *)"--sm";
	argv[n++] = sm_text;
	if (pass_opt) {
		snprintf(opt_text, sizeof(opt_text), "%u", options->opt_level);
		argv[n++] = (char *)PTXAS_HELPER_OPT_FLAG;
		argv[n++] = opt_text;
	}
	if (pass_maxreg) {
		snprintf(reg_text, sizeof(reg_text), "%lu",
		    options->maxrregcount);
		argv[n++] = (char *)PTXAS_HELPER_MAXREG_FLAG;
		argv[n++] = reg_text;
	}
	argv[n] = NULL;
	lowered = ptx_lower(input->text, input->size, &length);
	if (lowered == NULL) {
		result->status = PTXAS_HELPER_FAILED;
		snprintf(result->complaint, sizeof(result->complaint),
		    "out of memory preparing PTX, try a smaller module");
		return;
	}
	run_helper(argv, lowered, length, PTXAS_ANSWER_MAX, result);
	free(lowered);
}
