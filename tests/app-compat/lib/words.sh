#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# words.sh - the named values of tests/app-compat/run.sh and its libraries: the words of the result lines, the
# limits and statuses, and (through lib/driver.sh) the driver's own words.  Sourced by run.sh (which defines HERE); not a command.

# the words of the result lines (summary.py and the schema carry the same ones)
RESULT_SCHEMA=app-compat-result/3
SCHEMA_VERSION=3.0	# of the result lines
SCHEMA_MAJOR=3
SCHEMA_MINOR=0
SCHEMA_PATCH=0
OUTCOME_WORKS=works
OUTCOME_REFUSED=refused
OUTCOME_FAILED=failed
OUTCOME_NOSIGNAL=nosignal
OUTCOME_CRASH=crash
OUTCOME_HANG=hang
OUTCOME_MISSING=missing
OUTCOME_SKIPPED=skipped
OUTCOME_ERROR=error
IDENTITY_SESSION=session
IDENTITY_UNGRANTED=ungranted
IDENTITY_ROOT=root
CONSOLE_RESTORED=restored
CONSOLE_FAILED=failed
CONSOLE_NONE=none
EXPECT_NA=n/a
REFUSED_BY_DRIVER=driver	# the driver logged the refusal
REFUSED_BY_HOST=host		# the row's declared host rule matched the output
REFUSED_BY_NONE=none		# the cell was not refused
REFUSAL_DRIVER=driver		# the matrix word: the refusal is proven by the driver
REFUSAL_HOST_PREFIX=host:	# the matrix prefix: the rest is the anchored regular expression of the host rule

# limits and statuses
PROGRAM_TIMEOUT_SECONDS=60	# the hard timeout of every program
TIMEOUT_MAX_SECONDS=3600	# the largest value of -t
KILL_GRACE_SECONDS=5		# how long a program may take to leave after the stop signal
STATUS_TIMED_OUT=124		# timeout(1): the program was stopped at the deadline
STATUS_KILLED=137		# timeout(1): the program had to be killed after the stop signal
STATUS_NOT_FOUND=127		# the shell found no such command
STATUS_SIGNAL_BASE=128		# a status above this is 128 plus the signal that ended the program
SHOT_MIN_BYTES=64		# bytes that are not zero in a screenshot; fewer is a black frame
DETAIL_CHARS=200		# characters of a detail kept in a result line
CONSOLE_TTY=${APPC_CONSOLE:-/dev/console}	# the console, where vidcontrol is pointed (the tests name another file)
EXIT_SETUP=2
EXIT_INTERRUPTED=130	# 128 plus SIGINT: what a stopped run exits with
STATUS_FALSE=1			# the status of a helper that answers no
TOTAL_BUDGET_SECONDS=1500	# the total budget of a run
TOTAL_BUDGET_MAX_SECONDS=86400	# the largest value of -T
DRIVER_MAJOR_UNKNOWN=0		# the driver major when no source gave the version
# the host log window of a cell (lib/hostlog.sh): what the host logged while it ran
HOST_LOG_FILE=${APPC_HOST_LOG:-/var/log/messages}	# the system log (the tests name another file)
HOST_LOG_SEATD_ERROR='seatd\[[0-9]+\]: .*\[ERROR\]'	# the seat daemon says it could not do something
HOST_LOG_DRM_ERROR='\[drm ERROR'	# the kernel's DRM layer says a request failed
HOST_LOG_PAM_FAILURE='_pam_[a-z_]+\(\):.*(not available|fail|error)'	# a PAM module reports a failure
HOST_LOG_SIGNAL_PREFIX='kernel: pid [0-9]+ \('	# the kernel says a process ended by a signal: PREFIX name ): exited on signal
COMM_CHARS_MAX=19		# the kernel keeps this many characters of a program name (MAXCOMLEN)
HOST_LOG_SIGNAL_SUFFIX='\)[^:]*: exited on signal'

# virtual terminals
VT_TTY_PREFIX=ttyv		# the device name before the hexadecimal digit of the terminal (ttyv0 is window 1)
VT_DEV_DIR=${APPC_VT_DEV_DIR:-/dev}	# where the terminals are (the tests name another directory)
VT_RESERVED_WINDOW=1		# window 1 (ttyv0) is never taken: the host's own console stays there
VT_HOLD_FD=9			# the descriptor on which the run keeps the VT of its cells open: a window exists only while its terminal is open
VT_SWITCH_SECONDS=5		# how long a switch may take to become the active terminal
VT_SESSION_SOURCE=tools/vtsession.c	# the console session helper, built into the run directory
VT_SESSION_NAME=vtsession	# its program name there

# credentials of the lock row: a file of USER:PASSWORD lines, root only, on a test host
CREDENTIALS_FILE=/usr/local/etc/app-compat/credentials	# the default file (run.sh -k names another)
CREDENTIALS_DIR_MODE=0755	# the mode of the directory that holds it
CREDENTIALS_MODE=600		# its mode: the owner reads and writes, nobody else
CREDENTIAL_PROGRAM=swaylock	# a row that names this program in its program column needs the credential of its identity
CREDENTIAL_FILE_MODE=0600	# the mode of the copy a cell gets
CREDENTIAL_NAME=credential	# the file a cell's identity finds in its run directory: its own line, mode 0600, removed after the step

# the compositor
OUTPUTS_MIN=1			# outputs that must be active, with a mode, before a Wayland step counts as ready
FRAME_COLOUR=1e5e8a		# the solid background of the generated configuration: a known frame, not black

# socket paths
SUN_PATH_CHARS_MAX=103		# FreeBSD sys/un.h: sun_path holds 104 bytes, one is the terminating NUL
RUNTIME_SUFFIX_LENGTH=6		# the characters mktemp adds to the prefix of a compositor's private runtime directory
SWAY_SOCKET_NAME_LONGEST=sway-ipc.4294967295.4294967295.sock	# the longest socket sway makes in its runtime directory: sway-ipc.UID.PID.sock (wayland-N is shorter)

WAYFIRE_SOCKET_NAME_LONGEST=wayland-32	# the longest socket wayfire makes in its runtime directory: the first free of wayland-0 to wayland-32 (wl_display_add_socket_auto)
WAYFIRE_ALPHA_OPAQUE=ff		# the alpha of the background colour in the generated configuration (#RRGGBBAA)

# file modes (chmod and find -perm take them as octal text)
MODE_GROUP_WRITE=0020		# the group write bit
MODE_OTHER_WRITE=0002		# the write bit of everyone else
MODE_STICKY=1000		# the sticky bit
RUN_DIR_MODE=0755		# the run directory and the directory of each cell: the identities must reach their work directory
CELL_PRIVATE_MODE=0700		# the runtime directory of a cell: its identity only
CONF_MODE=0644			# the generated X server configuration
XORG_DIR_MODE=0755		# the kit's directory under the X server's search directory

SEAT_PRESENT=present		# the driver has the seat policy (its sysctl SYSCTL_GRANTED)
SEAT_ABSENT=absent		# the stock driver: no seat policy
UNKNOWN_VERSION=unknown		# the driver version when no source gives one

. "$HERE/lib/driver.sh"
