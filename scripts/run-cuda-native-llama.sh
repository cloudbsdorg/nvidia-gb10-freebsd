#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run-cuda-native-llama.sh - run a program of a native llama.cpp build that
# carries our CUDA backend (Track #2433).  The program has to be a FreeBSD
# binary for this machine, the build's CUDA backend has to be a shared object,
# and the CUDA libraries have to be ours: nothing here starts the Linuxulator,
# and a Linux binary is refused before it is run.  What both runners check is
# in lib/native-runner.sh beside this file, which is sourced first.
#
# Usage: scripts/run-cuda-native-llama.sh PROG [ARG...]
#        PROG is a program of the build's bin directory, for example llama-bench, never a path;
#        ARG... are its own.  -h or --help prints this text.  The exit status is PROG's.
#
# Environment:
#   GB10_WORK           work root (default <repo>/work)
#   LL                  the build's bin directory (default $GB10_WORK/llm/build-native-cuda/bin);
#                       it holds the program and libggml-cuda.so, and none of our CUDA libraries
#   CUDA_NATIVE_LIBDIR  directory of our libcuda.so.1 and libcudart-native.so.13; when it is set
#                       both have to be in it and it goes on LD_LIBRARY_PATH before the build
#                       directory.  Unset: the loader's own search finds them (an installed SDK).
#                       Either way the runner refuses when the build directory or a directory the
#                       caller left on LD_LIBRARY_PATH holds a libcuda.so.1 or a
#                       libcudart-native.so.13, which would not be ours.
#   CUDA_NATIVE_NVRM_LIBRARY  libcuda's own variable, passed through: the libnvrm to load
#   CUDA_NATIVE_PTX_COMPILER  libcuda's own variable, passed through: the PTX compiler helper
#   RUNNER_PATH         the tools the runner uses (default the system paths); every directory on it
#                       has to be one only root or you can write
#
# Exit status: PROG's; 2 usage; 1 the build, the program or our libraries are
# not there, the program is not a native FreeBSD binary for this machine, or the tool path is not trusted.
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
LL=${LL:-$W/llm/build-native-cuda/bin}

[ -d "$LL" ] || die "no native llama.cpp build at $LL: set LL to the build's bin directory"
prog=$LL/$prog_name
[ -f "$prog" ] || die "the build in $LL has no program $prog_name"
[ -x "$prog" ] || die "$prog is not executable"

nr_native_program "$prog"
nr_backend_library "$LL" cuda
nr_no_foreign "$LL" "the build directory" libcuda.so.1 libcudart-native.so.13
nr_inherited_path_clean "${CUDA_NATIVE_LIBDIR:-}" libcuda.so.1 libcudart-native.so.13

if [ -n "${CUDA_NATIVE_LIBDIR:-}" ]; then
	[ -e "$CUDA_NATIVE_LIBDIR/libcuda.so.1" ] || die "our libcuda.so.1 is not in $CUDA_NATIVE_LIBDIR"
	[ -e "$CUDA_NATIVE_LIBDIR/libcudart-native.so.13" ] || die "our libcudart-native.so.13 is not in $CUDA_NATIVE_LIBDIR"
	LD_LIBRARY_PATH="$CUDA_NATIVE_LIBDIR:$LL${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
else
	LD_LIBRARY_PATH="$LL${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
export LD_LIBRARY_PATH

exec "$prog" "$@"
