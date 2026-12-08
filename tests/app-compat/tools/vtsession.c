/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vtsession - run a command as a console session: a new session whose controlling terminal is the given
 * terminal, which is also the command's standard input.  This is what getty and login give a user at the
 * console, and what a seat daemon (which puts the active VT in process mode) and the X server wrapper (which reads
 * the console off its standard input) expect.  A step of tests/app-compat; not a user command.
 *
 * Usage: vtsession TTY COMMAND [ARG...]
 *   Standard output and error stay what they were: the runner keeps them for the cell's output file.
 * Exit: the command's own status once it has been exec'd; EXIT_USAGE on a usage error, EXIT_NO_SESSION when the
 *   session, the terminal or the exec failed (the reason on standard error).
 */
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <err.h>
#include <fcntl.h>
#include <unistd.h>

enum {
	EXIT_USAGE = 2,		/* too few arguments */
	EXIT_NO_SESSION = 3,	/* setsid, open, TIOCSCTTY or exec failed */
	MIN_ARGS = 3,		/* program, terminal, command */
	ARG_TTY = 1,		/* argv index of the terminal */
	ARG_COMMAND = 2,	/* argv index of the command */
	TAKE_ONLY_IF_FREE = 0,	/* TIOCSCTTY argument: do not steal a terminal that is another session's */
	STDIN_FD = 0,
	SIGNAL_BASE = 128	/* the shell convention: 128 plus the signal that ended the command */
};

int
main(int argc, char **argv)
{
	int fd, status;
	pid_t pid;

	if (argc < MIN_ARGS)
		errx(EXIT_USAGE, "usage: vtsession TTY COMMAND [ARG...]");
	/* a child, so that setsid() cannot fail because this process leads a process group */
	pid = fork();
	if (pid == -1)
		err(EXIT_NO_SESSION, "fork");
	if (pid != 0) {
		if (waitpid(pid, &status, 0) == -1)
			err(EXIT_NO_SESSION, "waitpid");
		if (WIFSIGNALED(status))
			return (SIGNAL_BASE + WTERMSIG(status));
		return (WEXITSTATUS(status));
	}
	if (setsid() == -1)
		err(EXIT_NO_SESSION, "setsid");
	fd = open(argv[ARG_TTY], O_RDWR);
	if (fd == -1)
		err(EXIT_NO_SESSION, "open %s", argv[ARG_TTY]);
	if (ioctl(fd, TIOCSCTTY, TAKE_ONLY_IF_FREE) == -1)
		err(EXIT_NO_SESSION, "TIOCSCTTY %s", argv[ARG_TTY]);
	if (dup2(fd, STDIN_FD) == -1)
		err(EXIT_NO_SESSION, "dup2");
	if (fd != STDIN_FD)
		close(fd);
	execvp(argv[ARG_COMMAND], &argv[ARG_COMMAND]);
	err(EXIT_NO_SESSION, "exec %s", argv[ARG_COMMAND]);
}
