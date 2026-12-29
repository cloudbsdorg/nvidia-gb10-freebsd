/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cn_clang.c - find the clang the SDK is built by and for; see cn_clang.h.
 */

#include <sys/param.h>
#include <sys/wait.h>
#include <sys/sysctl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cn_clang.h"

#define CN_CLANG_BASE "/usr/bin/clang++"
#define CN_CLANG_TARGETS_MARK "nvptx64"
/* The ports prefixes, lowest major first. */
static const char *const ports_candidates[] = {
	"/usr/local/llvm21/bin/clang++",
	"/usr/local/llvm22/bin/clang++",
	"/usr/local/llvm23/bin/clang++",
};
/* The most output of a clang query that is read; more is cut off. */
#define CN_CLANG_OUTPUT_MAX 65536
/* The most of --version that is read, and the size of one read that only
 * empties the pipe. */
#define CN_CLANG_VERSION_MAX 4096
#define CN_CLANG_DRAIN_CHUNK 512
/* The status of a child that could not run the program. */
#define CN_CLANG_EXEC_FAILED 127

static const char fix_text[] =
    "the compiler must recognize this SDK CUDA version; on FreeBSD install "
    "devel/llvm23 (pkg install llvm23), or set CUDA_NATIVE_CLANG to a "
    "clang++ with the NVPTX target";

const char *
cn_clang_fix(void)
{
	return (fix_text);
}

/* The installed tools live in SDK/bin. Use the running executable even
 * when invoked through a symlink. Time and space: O(PATH_MAX). */
static void
probe_sdk(const char *program)
{
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	char path[PATH_MAX], option[sizeof("--cuda-path=") + PATH_MAX];
	size_t len = sizeof(path);
	char *slash;

	if (sysctl(mib, nitems(mib), path, &len, NULL, 0) != 0 || len == 0)
		_exit(CN_CLANG_EXEC_FAILED);
	slash = strrchr(path, '/');
	if (slash == NULL)
		_exit(CN_CLANG_EXEC_FAILED);
	*slash = 0;
	slash = strrchr(path, '/');
	if (slash == NULL)
		_exit(CN_CLANG_EXEC_FAILED);
	*slash = 0;
	snprintf(option, sizeof(option), "--cuda-path=%s", path);
	execl(program, program, "-fdriver-only", "-Werror", "-x", "cuda",
	    option, "-nocudalib", "--cuda-device-only", "-fsyntax-only", "/dev/null",
	    (char *)NULL);
	_exit(CN_CLANG_EXEC_FAILED);
}

/*
 * Run PROGRAM with one argument (NULL probes the SDK) and read what it writes to standard
 * output, up to size-1 bytes, into buf.  No shell is involved: the path of
 * the program comes from the environment.  Returns 0 when the program ran
 * and exited with status 0.
 * Time: O(program run + output).  Space: O(1).
 */
static int
capture(const char *program, const char *arg, char *buf, size_t size)
{
	int fds[2];
	pid_t pid;
	size_t used = 0;
	ssize_t n;
	char drain[CN_CLANG_DRAIN_CHUNK];
	int status;

	buf[0] = '\0';
	if (pipe(fds) != 0)
		return (-1);
	pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return (-1);
	}
	if (pid == 0) {
		close(fds[0]);
		if (dup2(fds[1], STDOUT_FILENO) < 0)
			_exit(CN_CLANG_EXEC_FAILED);
		close(fds[1]);
		if (freopen("/dev/null", "w", stderr) == NULL)
			_exit(CN_CLANG_EXEC_FAILED);
		if (arg == NULL)
			probe_sdk(program);
		execl(program, program, arg, (char *)NULL);
		_exit(CN_CLANG_EXEC_FAILED);
	}
	close(fds[1]);
	while (used + 1 < size &&
	    (n = read(fds[0], buf + used, size - 1 - used)) > 0)
		used += (size_t)n;
	buf[used] = '\0';
	/* A clang that writes more than the buffer holds still must exit. */
	while (read(fds[0], drain, sizeof(drain)) > 0)
		;
	close(fds[0]);
	if (waitpid(pid, &status, 0) < 0)
		return (-1);
	return (WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1);
}

/*
 * True when CLANG runs and lists the nvptx64 target: a line of its
 * --print-targets output that starts, after blanks, with the name of the
 * target and a blank.
 * Time: O(clang start + output).  Space: O(CN_CLANG_OUTPUT_MAX).
 */
static int
has_nvptx(const char *clang)
{
	static char out[CN_CLANG_OUTPUT_MAX];
	const char *line;
	size_t mark = sizeof(CN_CLANG_TARGETS_MARK) - 1;

	if (access(clang, X_OK) != 0)
		return (0);
	if (capture(clang, "--print-targets", out, sizeof(out)) != 0)
		return (0);
	for (line = out; line != NULL && *line != '\0';) {
		const char *p = line + strspn(line, " ");

		if (strncmp(p, CN_CLANG_TARGETS_MARK, mark) == 0 &&
		    p[mark] == ' ')
			return (1);
		line = strchr(line, '\n');
		if (line != NULL)
			line++;
	}
	return (0);
}

/*
 * Read "clang version A.B.C" from the first lines of --version.
 * Time: O(clang start).  Space: O(1).
 */
static int
read_version(struct cn_clang *found)
{
	char out[CN_CLANG_VERSION_MAX];
	const char *at;

	if (capture(found->path, "--version", out, sizeof(out)) != 0)
		return (-1);
	at = strstr(out, "clang version ");
	if (at == NULL)
		return (-1);
	at += strlen("clang version ");
	if (sscanf(at, "%d.%d.%d", &found->major, &found->minor, &found->patch) != 3 ||
	    found->major < 0 || found->minor < 0 || found->patch < 0)
		return (-1);
	snprintf(found->version, sizeof(found->version), "%d.%d.%d", found->major,
	    found->minor, found->patch);
	return (0);
}

/* Time: O(1).  Space: O(1). */
static int
privileged(void)
{
	return (getuid() != geteuid() || getgid() != getegid());
}

/*
 * Judge one candidate that lists the target: fill found, and say whether it is
 * new enough.
 * Time: O(clang start).  Space: O(1).
 */
static enum cn_clang_result
accept(const char *candidate, struct cn_clang *found)
{
	char output[CN_CLANG_DRAIN_CHUNK];

	if (strlcpy(found->path, candidate, sizeof(found->path)) >= sizeof(found->path))
		return (CN_CLANG_NONE);
	if (read_version(found) != 0)
		return (CN_CLANG_UNREADABLE);
	if (found->major < CN_CLANG_MIN_MAJOR)
		return (CN_CLANG_TOO_OLD);
	if (capture(candidate, NULL, output, sizeof(output)) != 0)
		return (CN_CLANG_NONE);
	return (CN_CLANG_OK);
}

enum cn_clang_result
cn_clang_find(struct cn_clang *out)
{
	const char *env;
	size_t i;

	memset(out, 0, sizeof(*out));
	env = privileged() ? NULL : getenv("CUDA_NATIVE_CLANG");
	if (env != NULL && *env != '\0') {
		strlcpy(out->path, env, sizeof(out->path));
		if (!has_nvptx(env))
			return (CN_CLANG_NONE);
		return (accept(env, out));
	}
	strlcpy(out->path, CN_CLANG_BASE, sizeof(out->path));
	if (has_nvptx(CN_CLANG_BASE) && accept(CN_CLANG_BASE, out) == CN_CLANG_OK)
		return (CN_CLANG_OK);
	for (i = 0; i < sizeof(ports_candidates) / sizeof(ports_candidates[0]);
	    i++) {
		strlcpy(out->path, ports_candidates[i], sizeof(out->path));
		if (has_nvptx(ports_candidates[i]) &&
		    accept(ports_candidates[i], out) == CN_CLANG_OK)
			return (CN_CLANG_OK);
	}
	return (CN_CLANG_NONE);
}

void
cn_clang_describe(enum cn_clang_result result, const struct cn_clang *found,
    char *buf, size_t size)
{
	switch (result) {
	case CN_CLANG_OK:
		snprintf(buf, size, "clang %s at %s", found->version, found->path);
		break;
	case CN_CLANG_TOO_OLD:
		snprintf(buf, size,
		    "no clang %d or later with the NVPTX target: %s is "
		    "version %d; %s", CN_CLANG_MIN_MAJOR, found->path, found->major,
		    fix_text);
		break;
	case CN_CLANG_UNREADABLE:
		snprintf(buf, size,
		    "no clang %d or later with the NVPTX target: the version "
		    "of %s is not readable; %s", CN_CLANG_MIN_MAJOR, found->path,
		    fix_text);
		break;
	default:
		snprintf(buf, size,
		    "no clang %d with the NVPTX target (looked at: %s); %s",
		    CN_CLANG_MIN_MAJOR,
		    found->path[0] != '\0' ? found->path : "nothing", fix_text);
		break;
	}
}
