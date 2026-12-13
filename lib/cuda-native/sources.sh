#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# sources.sh - the source files of one library, one per line.
#
#   sh lib/cuda-native/sources.sh WHAT [BASE]
#
# WHAT names the list: libcuda, libcudart, runtime, cuda-native-info,
# fatbin, clang, nvcc, ptxas, cubin or container.  The list comes from the build system of the
# library (make -V SRCS, make -V RUNTIME_SRCS, make -V CONTAINER_SRCS), so
# the build and every caller that needs the sources always agree on what
# the library is made of.  The runtime is the sources of the runtime
# itself, without the container of a fat binary; the container is the
# reader and the writer of that container.
#
# The helper looks in the tree it lives in.  BASE is the directory the
# paths are relative to; it defaults to the root of that tree.  A source
# that is not below BASE is refused: the callers build the path of the
# source from the base and the name.
#
# A path with a space or a quote in it is refused: the callers pass the
# list to the compiler as words.
#
# Exit: 0 the list is printed, 2 the usage is wrong, 1 the library or one
# of its sources is not in the tree.
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P) || exit 1
WHAT=${1:-}
[ -n "$WHAT" ] || {
	echo "usage: sources.sh WHAT [BASE]" >&2
	exit 2
}
BASE=${2:-$HERE/../..}
BASE=$(CDPATH= cd -- "$BASE" && pwd -P) || exit 1
case $BASE in
*' '*|*'"'*)
	echo "sources.sh: the base directory has a space or a quote in it" >&2
	exit 1
	;;
esac

case $WHAT in
libcuda)
	dir=$HERE/../libcuda
	var=SRCS
	;;
libcudart)
	dir=$HERE/../libcudart
	var=SRCS
	;;
runtime)
	dir=$HERE/../libcudart
	var=RUNTIME_SRCS
	;;
cuda-native-info)
	dir=$HERE/../libcuda/cuda-native-info
	var=SRCS
	;;
fatbin)
	dir=$HERE/fatbin
	var=SRCS
	;;
container)
	dir=$HERE/fatbin
	var=CONTAINER_SRCS
	;;
clang)
	dir=$HERE/fatbin
	var=CLANG_SRCS
	;;
nvcc)
	dir=$HERE/nvcc
	var=SRCS
	;;
ptxas)
	dir=$HERE/ptxas
	var=SRCS
	;;
cubin)
	dir=$HERE/fatbin
	var=CUBIN_SRCS
	;;
*)
	echo "sources.sh: $WHAT is not a library of this tree" >&2
	exit 2
	;;
esac

[ -d "$dir" ] || {
	echo "sources.sh: the library $WHAT is not in this tree" >&2
	exit 1
}

# The names, with the line breaks of the Makefile gone.
names=$(cd "$dir" && make -V "$var" 2>/dev/null) || {
	echo "sources.sh: the build system of $WHAT does not name its sources" >&2
	exit 1
}
[ -n "$names" ] || {
	echo "sources.sh: the build system of $WHAT names no source" >&2
	exit 1
}

# The directories the build system of the library searches for a source.
search=$(cd "$dir" && make -V .PATH 2>/dev/null | tr ' :' '\n' |
    grep -v '^\.$' | grep -v '^$')
# A relative entry of the search path is relative to the library.
for d in $search; do
	case $d in
	/*) ;;
	*) search="$search $dir/$d" ;;
	esac
done
# The build system names a source in a subdirectory of the library (the
# fixtures of the fake provider) with the search path of that suffix, which
# it does not print: the subdirectories of the library are searched too.
subdirs=
for _d in "$dir"/*/ "$dir"/*/*/; do
	[ -d "$_d" ] && subdirs="$subdirs $_d"
done

for name in $names; do
	found=
	for d in "$dir" $search $subdirs; do
		if [ -f "$d/$name" ]; then
			# The path is resolved, so that a directory in the
			# search path with a .. in it does not reach the
			# caller.
			found=$(CDPATH= cd -- "$d" && pwd -P)/$name
			break
		fi
	done
	[ -n "$found" ] || {
		echo "sources.sh: the source $name of $WHAT is not in the tree" >&2
		exit 1
	}
	case $found in
	"$BASE"/*)
		rel=${found#"$BASE"/}
		;;
	*)
		echo "sources.sh: the source $name of $WHAT is not below the base" >&2
		exit 1
		;;
	esac
	case $rel in
	*' '*|*'"'*)
		echo "sources.sh: the path of $name has a space or a quote in it" >&2
		exit 1
		;;
	*[\*\?\[]*)
		echo "sources.sh: the path of $name has a glob character in it" >&2
		exit 1
		;;
	esac
	printf '%s\n' "$rel"
done
