/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_clang.c - the SDK nvcc belongs to, the clang it builds with, and the
 * programs it runs.  The SDK root is two levels above the real path of the
 * nvcc that runs, so an SDK can be moved or reached through a symbolic
 * link.  The compiler is the one the rest of the SDK uses (cn_clang.c).
 */

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cn_clang.h"
#include "nvcc.h"

/* The per-major --cuda-path views of the SDK: clang MAJOR is given
 * LIBDEVICE_VIEWS/MAJOR, whose libdevice was built by a clang of that major;
 * the libdevices themselves are LIBDEVICE_DIR/MAJOR/. */
#define LIBDEVICE_VIEWS "libexec/cuda-native/clang"
#define LIBDEVICE_DIR "nvvm/libdevice"
/* One more than the highest clang major the SDK can name. */
#define LIBDEVICE_MAJOR_LIMIT 1000

/* The status of a child that could not run its program. */
#define EXEC_FAILED 127
/* A program killed by signal N has the status 128 + N, as a shell says it. */
#define SIGNAL_STATUS_BASE 128
/* The most of --version that is read from a host compiler. */
#define VERSION_OUTPUT_MAX 4096
#define CLANG_VERSION_MARK "clang version"

int
nvcc_privileged(void)
{
	return (getuid() != geteuid() || getgid() != getegid());
}

/*
 * The path nvcc was started by: argv[0] when it has a slash, else the first
 * executable of that name in PATH.
 * Time: O(PATH).  Space: O(PATH_MAX).
 */
static int
locate_self(const char *argv0, char *out, size_t size)
{
	const char *path = getenv("PATH");
	char *copy, *save = NULL, *dir;
	char candidate[PATH_MAX];

	if (strchr(argv0, '/') != NULL)
		return (snprintf(out, size, "%s", argv0) < (int)size ? 0 : -1);
	if (path == NULL)
		return (-1);
	copy = nvcc_strdup(path);
	for (dir = strtok_r(copy, ":", &save); dir != NULL;
	    dir = strtok_r(NULL, ":", &save)) {
		snprintf(candidate, sizeof(candidate), "%s/%s", *dir != '\0' ? dir : ".", argv0);
		if (access(candidate, X_OK) == 0) {
			free(copy);
			return (snprintf(out, size, "%s", candidate) < (int)size ? 0 : -1);
		}
	}
	free(copy);
	return (-1);
}

/* Cut the last path component off.  Time: O(length).  Space: O(1). */
static void
parent_of(char *path)
{
	char *slash = strrchr(path, '/');

	if (slash == NULL)
		strcpy(path, ".");
	else if (slash == path)
		path[1] = '\0';
	else
		*slash = '\0';
}

void
nvcc_env_init(struct nvcc_env *env, const char *argv0)
{
	char self[PATH_MAX], real[PATH_MAX];

	memset(env, 0, sizeof(*env));
	if (locate_self(argv0, self, sizeof(self)) != 0 ||
	    realpath(self, real) == NULL)
		nvcc_fail("cannot find where nvcc is installed (started as '%s'); "
		    "start it by its path", argv0);
	parent_of(real);	/* the bin directory */
	parent_of(real);	/* the SDK root */
	snprintf(env->sdk, sizeof(env->sdk), "%s", real);
}

void
nvcc_clang_find(struct nvcc_env *env)
{
	struct cn_clang found;
	enum cn_clang_result res = cn_clang_find(&found);
	char text[PATH_MAX + 512];

	if (res != CN_CLANG_OK) {
		cn_clang_describe(res, &found, text, sizeof(text));
		nvcc_fail("%s", text);
	}
	snprintf(env->clang, sizeof(env->clang), "%s", found.path);
	env->clang_major = found.major;
}

/*
 * Run a program with its standard output captured, its standard error
 * discarded and no shell.  Returns 0 when the program ran and exited 0.
 * Time: O(run + output).  Space: O(size).
 */
int
nvcc_capture(const char *const *argv, char *buf, size_t size)
{
	int fds[2], status;
	pid_t pid;
	size_t used = 0;
	ssize_t n;
	char drain[512];

	buf[0] = '\0';
	if (pipe(fds) != 0)
		return (-1);
	fflush(NULL);
	pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return (-1);
	}
	if (pid == 0) {
		close(fds[0]);
		if (dup2(fds[1], STDOUT_FILENO) < 0 ||
		    freopen("/dev/null", "w", stderr) == NULL)
			_exit(EXEC_FAILED);
		close(fds[1]);
		execvp(argv[0], (char *const *)argv);
		_exit(EXEC_FAILED);
	}
	close(fds[1]);
	while (used + 1 < size && (n = read(fds[0], buf + used, size - 1 - used)) > 0)
		used += (size_t)n;
	buf[used] = '\0';
	while (read(fds[0], drain, sizeof(drain)) > 0)
		;
	close(fds[0]);
	if (waitpid(pid, &status, 0) < 0)
		return (-1);
	return (WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1);
}

/*
 * -ccbin names the host compiler; nvcc builds with clang only, so a clang
 * is accepted (and has no effect) and anything else is refused.
 * Time: O(run).  Space: O(VERSION_OUTPUT_MAX).
 */
void
nvcc_check_ccbin(const char *program)
{
	char out[VERSION_OUTPUT_MAX];
	const char *args[3];

	args[0] = program;
	args[1] = "--version";
	args[2] = NULL;
	if (nvcc_capture(args, out, sizeof(out)) != 0 ||
	    strstr(out, CLANG_VERSION_MARK) == NULL)
		nvcc_fail("-ccbin %s is not a clang; nvcc builds with clang only, so "
		    "drop -ccbin or name a clang++", program);
}

/*
 * Run one command and wait.  The status is the program's own, so a failed
 * compile reads the same through nvcc as it does from clang; a program
 * that cannot start is status 127 with a message.
 * Time: O(run).  Space: O(1).
 */
int
nvcc_step(const struct nvcc_strv *argv, int echo)
{
	pid_t pid;
	int status;

	if (echo)
		nvcc_verbose_command(argv);
	fflush(NULL);
	pid = fork();
	if (pid < 0) {
		fprintf(stderr, "%s: cannot start %s: %s\n", NVCC_TOOL, argv->v[0],
		    strerror(errno));
		return (NVCC_EXIT_FAILED);
	}
	if (pid == 0) {
		execv(argv->v[0], argv->v);
		fprintf(stderr, "%s: cannot run %s: %s\n", NVCC_TOOL, argv->v[0],
		    strerror(errno));
		_exit(EXEC_FAILED);
	}
	if (waitpid(pid, &status, 0) < 0)
		return (NVCC_EXIT_FAILED);
	if (WIFEXITED(status))
		return (WEXITSTATUS(status));
	return (WIFSIGNALED(status) ? SIGNAL_STATUS_BASE + WTERMSIG(status) : NVCC_EXIT_FAILED);
}

/*
 * The clang majors the SDK has a libdevice for, ascending, as text ("21 23"):
 * the numeric entries of LIBDEVICE_DIR.
 * Time: O(entries).  Space: O(1).
 */
static void
libdevice_majors(const struct nvcc_env *env, char *out, size_t size)
{
	char dir[4300];
	DIR *d;
	struct dirent *e;
	int seen[LIBDEVICE_MAJOR_LIMIT] = { 0 };
	int m;
	size_t used = 0;

	out[0] = '\0';
	d = opendir((snprintf(dir, sizeof(dir), "%s/" LIBDEVICE_DIR, env->sdk), dir));
	if (d == NULL)
		return;
	/* Time: O(entries).  Space: O(1). */
	while ((e = readdir(d)) != NULL) {
		char *end;
		long v = strtol(e->d_name, &end, 10);

		if (end != e->d_name && *end == '\0' && v > 0 && v < LIBDEVICE_MAJOR_LIMIT)
			seen[v] = 1;
	}
	closedir(d);
	for (m = 1; m < LIBDEVICE_MAJOR_LIMIT; m++)
		if (seen[m] && used < size)
			used += (size_t)snprintf(out + used, size - used, "%s%d",
			    used == 0 ? "" : " ", m);
}

/*
 * The --cuda-path for the job's clang: the SDK's view of its major.  A clang
 * of a major the SDK has no libdevice for is refused by name, with the
 * majors it has, before anything runs (exit 1).
 * Time: O(entries of LIBDEVICE_DIR).  Space: O(1).
 */
const char *
nvcc_cuda_path(const struct nvcc_env *env, char *buf, size_t size)
{
	struct stat st;
	char tail[64], majors[256];

	snprintf(tail, sizeof(tail), LIBDEVICE_VIEWS "/%d", env->clang_major);
	snprintf(buf, size, "%s/%s", env->sdk, tail);
	if (stat(buf, &st) == 0 && S_ISDIR(st.st_mode))
		return (buf);
	libdevice_majors(env, majors, sizeof(majors));
	fflush(stdout);
	fprintf(stderr, "%s: %s is clang %d, and this cuda-native SDK has libdevice "
	    "only for clang %s; compile with one of those (CUDA_NATIVE_CLANG), or "
	    "build an SDK with this clang (CUDA_NATIVE_CLANG=%s sh mksdk.sh)\n",
	    NVCC_TOOL, env->clang, env->clang_major,
	    majors[0] != '\0' ? majors : "none", env->clang);
	exit(NVCC_EXIT_FAILED);
}
