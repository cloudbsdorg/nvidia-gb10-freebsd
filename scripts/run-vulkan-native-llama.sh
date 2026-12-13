#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run-vulkan-native-llama.sh - run a program of a native llama.cpp build that
# carries the Vulkan backend (Track #2433).  The program has to be a FreeBSD
# binary for this machine, the build's Vulkan backend has to be a shared
# object, and the Vulkan loader has to be the machine's own: nothing here
# starts the Linuxulator, and a Linux binary is refused before it is run.
# What both runners check is in lib/native-runner.sh beside this file, which
# is sourced first.
#
# Usage: scripts/run-vulkan-native-llama.sh PROG [ARG...]
#        PROG is a program of the build's bin directory, for example llama-bench, never a path;
#        ARG... are its own.  -h or --help prints this text.  The exit status is PROG's.
#
# Environment:
#   GB10_WORK               work root (default <repo>/work)
#   LL                      the build's bin directory (default $GB10_WORK/llm/build-native-vulkan/bin);
#                           it holds the program and libggml-vulkan.so, and no Vulkan loader
#   GGML_VK_VISIBLE_DEVICES  llama.cpp's own variable, passed through: the Vulkan devices to use
#   RUNNER_PATH             the tools the runner uses (default the system paths); every directory
#                           on it has to be one only root or you can write
#
# The runner refuses when the build directory or a directory the caller left on LD_LIBRARY_PATH
# holds a libvulkan.so.1: the loader that comes first would not be the machine's own.
#
# Exit status: PROG's; 2 usage; 1 the build or the program is not there, the build has no Vulkan
# backend, the program is not a native FreeBSD binary for this machine, or the tool path is not trusted.
set -u

case $0 in
*/*) nr_here=${0%/*} ;;
*) nr_here=. ;;
esac
[ -f "$nr_here/lib/native-runner.sh" ] ||
    { printf '%s\n' "$nr_here/lib/native-runner.sh is not beside this runner: refusing to run anything" >&2; exit 1; }
. "$nr_here/lib/native-runner.sh"

[ $# -ge 1 ] || usage
case $1 in
-h | --help)
	/usr/bin/sed -n '5,/^# Exit status/p' "$0" | /usr/bin/sed 's/^# \{0,1\}//'
	exit 0
	;;
esac
prog_name=$1
shift
case $prog_name in
*/*)
	printf 'usage: %s PROG [ARG...] (PROG is the name of a program inside the build directory, not a path: %s)\n' "$0" "$prog_name" >&2
	exit 2
	;;
esac

PATH=${RUNNER_PATH:-/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin}
LC_ALL=C
export PATH LC_ALL
nr_trusted_tool_path "$PATH" "${RUNNER_PATH:+RUNNER_PATH}"

W=${GB10_WORK:-$(CDPATH= cd -- "$nr_here/.." && pwd -P)/work}
LL=${LL:-$W/llm/build-native-vulkan/bin}

[ -d "$LL" ] || die "no native llama.cpp build at $LL: set LL to the build's bin directory"
prog=$LL/$prog_name
[ -f "$prog" ] || die "the build in $LL has no program $prog_name"
[ -x "$prog" ] || die "$prog is not executable"

nr_native_program "$prog"
nr_backend_library "$LL" vulkan
nr_no_foreign "$LL" "the build directory" libvulkan.so.1
nr_inherited_path_clean "" libvulkan.so.1

LD_LIBRARY_PATH="$LL${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LD_LIBRARY_PATH

exec "$prog" "$@"
