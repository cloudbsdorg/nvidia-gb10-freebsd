#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# mksdk.sh - assemble the cuda-native SDK tree (Track #2380), the directory
# clang takes as --cuda-path: include/, bin/ptxas (a C program over the PTX
# compiler helper) and fatbinary, bin/nvcc,
# lib64 with the runtime (libcudart.so.13 and libcudart_static.a), the
# device runtime archive libcudadevrt.a, the driver library libcuda.so.1 and
# the NVML subset libnvidia-ml.so.1, lib64/stubs, tool/runtime schemas, nvvm/libdevice/libdevice.10.bc, and
# version.json (our identity, generated from include/cuda.h; clang ignores
# it).  See cuda-native-toolchain(7).
#
#   CUDA_NATIVE_LIBDIR=LIBDIR sh lib/cuda-native/mksdk.sh OUTDIR
#
# LIBDIR is the directory mklibs.sh built: libcuda, libcudart and
# libcudadevrt are built before the tree, and the tree copies them.
#
# OUTDIR must not exist, or be an empty directory, and must not be a
# symbolic link.  The compiler is the clang the SDK finds (tools/
# cuda-native-clang.sh): CUDA_NATIVE_CLANG, the base /usr/bin/clang++ when it
# has the NVPTX target, else the clang++ of the ports llvm21, llvm22 or
# llvm23 packages; it must be clang 21 or later.  libdevice is compiled by
# that clang and version.json records it (path, version, nvptx64 data
# layout, accepted architectures, PTX version), so the bitcode links into
# every device compile without a layout mismatch and the tools can tell when
# another clang is used.  The fixes the SDK applies for a particular clang
# are probed against the tree being built (tools/cuda-native-fixes.sh), each
# is applied only when the clang needs it, and version.json records every
# answer with its evidence.  sh mksdk.sh --check-fixes prints the answers and
# builds nothing.
#
# The tree is built in a new directory next to OUTDIR and renamed into place
# only when every step worked: a failed run leaves OUTDIR as it was.
#
# Exit: 0 built (prints "sdk: OUTDIR"), 2 usage or refused, 1 a step failed.

PATH=/sbin:/bin:/usr/sbin:/usr/bin
export PATH
CUDA_NATIVE_TOOL=mksdk
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
. "$HERE/tools/cuda-native-clang.sh" || exit 1
. "$HERE/tools/cuda-native-fixes.sh" || exit 1
# The architectures the tree supports, lowest first; version.json lists the
# ones the chosen clang accepts.
SDK_ARCHS="sm_120 sm_120a sm_121 sm_121a"
# The architecture the PTX version is read for, and the one libdevice is
# built for (the lowest clang accepts, so the bitcode is target-neutral).
PTX_PROBE_ARCH=sm_120
LIBDEVICE_ARCH=sm_50
# The device triple libdevice's text is encoded for.
NVPTX_TRIPLE=nvptx64-nvidia-cuda
# The module flag libdevice must not carry: clang sets it in every device
# module, and its Override behaviour makes two different values a link error.
LIBDEVICE_DROPPED_FLAG=nvvm-reflect-ftz
# Where the LLVM packages live: clang MAJOR's tools are in
# $LLVM_PKG_ROOT/llvmMAJOR/bin (the llvm21 package for the base clang 21).
LLVM_PKG_ROOT=/usr/local
# The directory of the SDK that holds the offload link's tools; a clang finds
# them with -B (cuda-native-toolchain(7)).
OFFLOAD_DIR=libexec/cuda-native/offload
# The name of the SDK's clang configuration in OFFLOAD_DIR.
CLANG_CONFIG_NAME=clang.cfg
# Where the per-major --cuda-path views live: clang MAJOR is given
# $LIBDEVICE_VIEWS/MAJOR, whose nvvm/libdevice is the libdevice of its major.
LIBDEVICE_VIEWS=libexec/cuda-native/clang
# The header cuda.h includes that refuses a clang the libdevice of its
# --cuda-path was not built by (generated per view).
LIBDEVICE_GUARD=cuda_native_libdevice.h
# The clang majors the guard names: a refusal for every one of them the SDK
# has no libdevice for.
GUARD_MAJOR_FIRST=10
GUARD_MAJOR_LAST=60
# The two builds of libdevice's parts: as written, and flushing to zero.
LIBDEVICE_MODES="ieee ftz"
# clang's declarations of the __nv_ functions, in its resource include
# directory: the signatures of the dispatch functions.
LIBDEVICE_DECLARES=__clang_cuda_libdevice_declares.h

# drop_module_flag FILE FLAG: remove the module flag FLAG from the LLVM text
# FILE: its node (!N = !{i32 BEHAVIOUR, !"FLAG", VALUE}) and its entry in
# !llvm.module.flags.  The first pass finds the node, the second writes the
# text without it.  A FILE without the flag is left as it is (a clang that no
# longer writes it); two such nodes, a node the list does not name, or FLAG
# still named afterwards is a failure, with the reason.
# Time: O(size of FILE).  Space: O(1).
drop_module_flag() {
	awk -v flag="$2" '
	BEGIN { head = "^![0-9]+ = ![{]i32 [0-9]+, !\"" flag "\", " }
	NR == FNR {
		if ($0 ~ head) { node = $1; nodes++ }
		next
	}
	$0 ~ head { next }
	/^!llvm[.]module[.]flags = ![{].*[}]$/ {
		list = $0
		sub(/^[^{]*[{]/, "", list)
		sub(/[}]$/, "", list)
		n = split(list, entry, ", ")
		kept = ""
		for (i = 1; i <= n; i++) {
			if (entry[i] == node) { named++; continue }
			kept = kept (kept == "" ? "" : ", ") entry[i]
		}
		print "!llvm.module.flags = !{" kept "}"
		next
	}
	{ print }
	END { if (nodes > 1 || named != nodes) exit 3 }' "$1" "$1" >"$1.new" &&
	    ! grep -Fq "\"$2\"" "$1.new" || {
		echo "mksdk: the module flag $2 of $1 is not one node named once in !llvm.module.flags; it cannot be dropped" >&2
		rm -f -- "$1.new"
		return 1
	}
	mv -- "$1.new" "$1"
}

# offload_wrapper CLANG MAJOR ROOT DIR: write DIR/clang-linker-wrapper, the
# tool clang runs for an offload link (the new offload driver, which clang 21
# and later use for CUDA).  When it runs, it executes the clang-linker-wrapper
# beside CLANG, else ROOT/llvmMAJOR/bin/clang-linker-wrapper, the one of the
# LLVM package that pairs with a clang of that major, so installing the
# package after the SDK was built is enough.  When neither is installed it
# fails with the package to install, and a notice says so now.  CLANG must
# name its directory, and the paths and MAJOR are written into a script, so
# a character outside [A-Za-z0-9._/+-] (or a MAJOR that is not a number) is
# refused.
# Time: O(1).  Space: O(1).
offload_wrapper() {
	case $1 in
	/*) ;;
	*) echo "mksdk: offload_wrapper: the clang path must be absolute: $1" >&2; return 1 ;;
	esac
	case $2 in
	'' | *[!0-9]*) echo "mksdk: offload_wrapper: the clang major is not a number: $2" >&2; return 1 ;;
	esac
	_ow_beside=$(dirname -- "$1")/clang-linker-wrapper
	_ow_pkg=$3/llvm$2/bin/clang-linker-wrapper
	case $_ow_beside$_ow_pkg in
	*[!A-Za-z0-9._/+-]*) echo "mksdk: offload_wrapper: a path with a character outside [A-Za-z0-9._/+-] cannot go into the wrapper: $_ow_beside $_ow_pkg" >&2; return 1 ;;
	esac
	{
		echo '#!/bin/sh'
		echo '# Copyright (c) 2026 REVYTECH, Inc.'
		echo '# SPDX-License-Identifier: BSD-2-Clause'
		echo '#'
		echo "# clang-linker-wrapper of the cuda-native SDK: the offload link of clang $2."
		echo "for _t in $_ow_beside $_ow_pkg; do"
		echo '	[ -x "$_t" ] && exec "$_t" "$@"'
		echo 'done'
		echo "echo 'clang-linker-wrapper: clang $2 runs the clang-linker-wrapper of its LLVM for an offload link, and $_ow_pkg is not installed: pkg install llvm$2' >&2"
		echo 'exit 1'
	} >"$4/clang-linker-wrapper" || return 1
	chmod 755 "$4/clang-linker-wrapper" || return 1
	[ -x "$_ow_beside" ] || [ -x "$_ow_pkg" ] ||
	    echo "mksdk: notice: no clang-linker-wrapper for clang $2 (not beside it, not $3/llvm$2/bin): an offload link with this SDK fails until you pkg install llvm$2" >&2
	return 0
}

# sdk_clang CLANG MAJOR CONFIG VIEWS: the SDK's bin/clang++ on standard
# output: a script that runs CLANG (clang MAJOR), or the clang
# CUDA_NATIVE_CLANG names, with --config= the SDK's clang configuration
# (CONFIG, relative to the tree) and every argument exactly as given, except
# that a --cuda-path= naming this tree becomes the tree's view for the
# clang's major (VIEWS/MAJOR), whose libdevice that clang built.  A clang of a
# major the tree has no view for is refused by name with the majors it has.
# It finds the tree from its own resolved path, so the tree can move, and
# fails with the file's name when the configuration is missing.  CLANG is
# written between single quotes, so a CLANG holding one is refused.
# Time: O(arguments).  Space: O(arguments).
sdk_clang() {
	case $1 in
	*"'"*)
		echo "mksdk: the clang path $1 holds a single quote; the SDK's clang++ cannot name it" >&2
		return 1
		;;
	esac
	cat <<EOF
#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# clang++ of the cuda-native SDK: $1 (clang $2), or the clang
# CUDA_NATIVE_CLANG names, with the SDK's clang configuration, which puts the
# SDK's offload tools (clang-linker-wrapper) on clang's program path, and with
# a --cuda-path of this SDK turned into the SDK's view for that clang's major,
# whose libdevice a clang of that major built.  See cuda-native-toolchain(7).
self=\$(/bin/realpath -- "\$0") || exit 1
sdk=\${self%/bin/*}
cfg=\$sdk/$3
if [ ! -r "\$cfg" ]; then
	echo "clang++: the clang configuration of the cuda-native SDK, \$cfg, is missing; build the SDK again with mksdk.sh" >&2
	exit 1
fi
clang='$1'
major=$2
if [ -n "\${CUDA_NATIVE_CLANG:-}" ]; then
	clang=\$CUDA_NATIVE_CLANG
	major=\$("\$clang" --version 2>/dev/null | sed -n 's/.*clang version \\([0-9][0-9]*\\)\\..*/\\1/p' | sed -n 1p)
	if [ -z "\$major" ]; then
		echo "clang++: CUDA_NATIVE_CLANG=\$clang does not say which clang version it is" >&2
		exit 1
	fi
fi
view=\$sdk/$4/\$major
n=\$#
while [ "\$n" -gt 0 ]; do
	a=\$1
	shift
	n=\$((n - 1))
	case \$a in
	--cuda-path=*)
		p=\$(/bin/realpath -- "\${a#--cuda-path=}" 2>/dev/null)
		if [ "\$p" = "\$sdk" ]; then
			if [ ! -d "\$view" ]; then
				echo "clang++: \$clang is clang \$major, and this cuda-native SDK has libdevice only for clang \$(cd "\$sdk/$4" && ls | sort -n | tr '\\n' ' '); compile with one of those (CUDA_NATIVE_CLANG), or build an SDK with this clang (CUDA_NATIVE_CLANG=\$clang sh mksdk.sh)" >&2
				exit 1
			fi
			a=--cuda-path=\$view
		fi
		;;
	esac
	set -- "\$@" "\$a"
done
# The SDK's CUDA 13.0 is newer than a clang 21 knows, and this may run any
# clang the SDK has a libdevice for.  It is a driver warning, which a clang
# configuration file does not turn off, so it is an argument here.
exec "\$clang" --config="\$cfg" -Wno-unknown-cuda-version "\$@"
EOF
}

# libdevice_guard MAJOR MAJORS: the header cuda.h includes, on standard
# output, for a --cuda-path whose libdevice is the one of clang MAJOR, in an
# SDK with libdevice for MAJORS (space separated), for a CUDA compile by a
# clang of another major.  A major the SDK has a libdevice for gets a #warning
# that names the view of its major: the compile still links this libdevice
# (with clang's data layout warning), as it always did, and under -Werror it
# stops on the named warning before the layout one.  A major the SDK has no
# libdevice for stops with an #error that names it and the majors the SDK has.
# Only the device side of a compile links libdevice, so only it is checked
# (__CUDA_ARCH__); a host-only compile is left alone.
# Time: O(majors).  Space: O(1).
libdevice_guard() {
	echo '/* Generated by mksdk.sh: the libdevice of this --cuda-path and its clang. */'
	echo '#ifndef CUDA_NATIVE_LIBDEVICE_H'
	echo '#define CUDA_NATIVE_LIBDEVICE_H'
	echo "#define CUDA_NATIVE_LIBDEVICE_MAJOR $1"
	echo "#define CUDA_NATIVE_LIBDEVICE_MAJORS \"$2\""
	echo '#if defined(__CUDA_ARCH__) && defined(__clang__) && __clang_major__ != CUDA_NATIVE_LIBDEVICE_MAJOR'
	_lg_kw=if
	for _lg_m in $2; do
		[ "$_lg_m" = "$1" ] && continue
		echo "#$_lg_kw __clang_major__ == $_lg_m"
		echo "#warning \"cuda-native: clang $_lg_m is compiling against the libdevice of clang $1, whose data layout differs; give clang --cuda-path=<sdk>/$LIBDEVICE_VIEWS/$_lg_m, or compile with the SDK's nvcc or bin/clang++, which do\""
		_lg_kw=elif
	done
	_lg_m=$GUARD_MAJOR_FIRST
	while [ "$_lg_m" -le "$GUARD_MAJOR_LAST" ]; do
		case " $2 " in
		*" $_lg_m "*) ;;
		*)
			echo "#$_lg_kw __clang_major__ == $_lg_m"
			echo "#error \"cuda-native: clang $_lg_m is compiling, and this SDK has libdevice only for clang $2; compile with one of those, or build an SDK with this clang (CUDA_NATIVE_CLANG=<it> sh mksdk.sh)\""
			_lg_kw=elif
			;;
		esac
		_lg_m=$((_lg_m + 1))
	done
	echo '#else'
	echo "#error \"cuda-native: this clang's major is not one this SDK has libdevice for (it has clang $2)\""
	echo '#endif'
	echo '#endif'
	echo '#endif'
}

# libdevice_view TREE MAJOR MAJORS: TREE/$LIBDEVICE_VIEWS/MAJOR, the
# --cuda-path for clang MAJOR: bin, lib64 and every entry of include link to
# the tree (relative, so the tree can move), but nvvm/libdevice/libdevice.10.bc
# is the libdevice of MAJOR and include/$LIBDEVICE_GUARD the guard of MAJOR.
# Time: O(entries of include).  Space: O(entries of include).
libdevice_view() {
	_lv=$1/$LIBDEVICE_VIEWS/$2
	_lv_up=../../../..
	mkdir -p "$_lv/include" "$_lv/nvvm/libdevice" || return 1
	for _lv_e in bin lib64; do
		ln -s "$_lv_up/$_lv_e" "$_lv/$_lv_e" || return 1
	done
	ln -s "$_lv_up/../../nvvm/libdevice/$2/libdevice.10.bc" "$_lv/nvvm/libdevice/libdevice.10.bc" || return 1
	for _lv_e in "$1"/include/*; do
		_lv_n=${_lv_e##*/}
		[ "$_lv_n" = "$LIBDEVICE_GUARD" ] && continue
		ln -s "$_lv_up/../include/$_lv_n" "$_lv/include/$_lv_n" || return 1
	done
	libdevice_guard "$2" "$3" >"$_lv/include/$LIBDEVICE_GUARD"
}

# libdevice_dispatch DECLARES NAMES: the CUDA source of the dispatch module:
# for each name in NAMES (one per line), the declarations of __cn_ieee_X and
# __cn_ftz_X and the definition of __nv_X that calls the one the reflected
# flush-to-zero mode picks, with the signature DECLARES (clang's header)
# gives it.  Comments and preprocessor lines of DECLARES are skipped, so every
# declaration counts whatever CUDA version it is guarded by.  Fails when a
# name has no declaration.
# Time: O(size of DECLARES + names).  Space: O(names).
libdevice_dispatch() {
	echo '/* Generated by mksdk.sh: the __nv_ dispatch of the IEEE and FTZ builds. */'
	echo '#define CN_DISPATCH extern "C" __device__'
	awk '
	# The declarations: comments and preprocessor lines out, then one per ";".
	NR == FNR { want[$1] = 1; next }
	{
		line = $0
		if (incomment) {
			if (!sub(/^.*\*\//, "", line)) next
			incomment = 0
		}
		gsub(/\/\*([^*]|\*+[^*\/])*\*+\//, "", line)
		if (sub(/\/\*.*$/, "", line)) incomment = 1
		sub(/\/\/.*$/, "", line)
		if (line ~ /^[ \t]*#/) next
		text = text " " line
	}
	END {
		n = split(text, decl, ";")
		for (d = 1; d <= n; d++) {
			if (!sub(/^.*__DEVICE__[ \t]*/, "", decl[d])) continue
			gsub(/[ \t]+/, " ", decl[d])
			open = index(decl[d], "(")
			head = substr(decl[d], 1, open - 1)
			params = substr(decl[d], open + 1)
			sub(/\)[ ]*$/, "", params)
			sub(/[ ]+$/, "", head)
			words = split(head, w, " ")
			name = w[words]
			if (!(name in want) || (name in done)) continue
			ret = substr(head, 1, length(head) - length(name))
			sub(/[ ]+$/, "", ret)
			suffix = substr(name, length("__nv_") + 1)
			args = ""
			k = split(params, p, ",")
			for (i = 1; i <= k; i++) {
				a = p[i]
				sub(/^.*[^A-Za-z0-9_]/, "", a)
				args = args (i > 1 ? ", " : "") a
			}
			printf "CN_DISPATCH %s __cn_ieee_%s(%s);\n", ret, suffix, params
			printf "CN_DISPATCH %s __cn_ftz_%s(%s);\n", ret, suffix, params
			printf "CN_DISPATCH %s %s(%s)\n{\n", ret, name, params
			printf "\treturn __nvvm_reflect(\"__CUDA_FTZ\") ? __cn_ftz_%s(%s) : __cn_ieee_%s(%s);\n}\n", \
			    suffix, args, suffix, args
			done[name] = 1
		}
		for (name in want)
			if (!(name in done)) {
				printf "mksdk: %s has no declaration in the clang header\n", name > "/dev/stderr"
				missing = 1
			}
		exit missing
	}' "$2" "$1"
}

# Time: O(1).  Space: O(1).
usage() {
	echo "usage: CUDA_NATIVE_LIBDIR=LIBDIR sh $0 OUTDIR"
	echo "       (LIBDIR is what mklibs.sh built; env CUDA_NATIVE_CLANG names a clang++ with the NVPTX target)"
	echo "       sh $0 --check-clang"
	echo "       sh $0 --check-fixes"
}
die2() {
	echo "mksdk: $*" >&2
	exit 2
}

case ${1:-} in
--check-clang)
	[ $# -eq 1 ] || { usage >&2; exit 2; }
	cuda_native_clang || exit 2
	printf 'clang: %s %s\n' "$CN_CLANG" "$(printf '%s' "$CN_CLANG_VERSION" | tr ' ' '.')"
	exit 0
	;;
--check-fixes)
	[ $# -eq 1 ] || { usage >&2; exit 2; }
	cuda_native_clang || exit 2
	printf 'clang: %s %s\n' "$CN_CLANG" "$(printf '%s' "$CN_CLANG_VERSION" | tr ' ' '.')"
	cn_fixes_check "$CN_CLANG" "$HERE" "$SDK_ARCHS"
	exit $?
	;;
--check-llvm)
	echo "mksdk: --check-llvm is now --check-clang (the SDK is built by clang $CN_CLANG_MIN, found by CUDA_NATIVE_CLANG or the base compiler)" >&2
	exit 2
	;;
-h | --help)
	usage
	exit 0
	;;
"" | -*)
	usage >&2
	exit 2
	;;
esac
[ $# -eq 1 ] || { usage >&2; exit 2; }

OUT=$1
# A trailing slash would make the symlink test below look through a link.
# Time: O(trailing slashes).  Space: O(1).
while :; do
	case $OUT in
	?*/) OUT=${OUT%/} ;;
	*) break ;;
	esac
done

[ -L "$OUT" ] && die2 "$OUT is a symbolic link; give a real directory"
if [ -e "$OUT" ]; then
	[ -d "$OUT" ] || die2 "$OUT exists and is not a directory"
	# Time: O(entries in OUT); the directory is expected to be empty.
	# Space: O(entries).
	[ -z "$(ls -A -- "$OUT")" ] ||
	    die2 "$OUT is not empty; give a new or empty directory"
fi
cuda_native_clang || exit 2
CLANG=$CN_CLANG
case $CLANG in
*[[:cntrl:]]*) die2 "the path of the clang has a control character in it; give a plain path in CUDA_NATIVE_CLANG" ;;
esac
[ "$CN_CLANG_MAJOR" -eq "$CN_CLANG_MIN" ] ||
    echo "mksdk: notice: $CLANG is clang $CN_CLANG_MAJOR; the SDK is written for clang $CN_CLANG_MIN and accepts a later major" >&2

# The libraries the tree carries are built before it: libcuda, libcudart and
# libcudadevrt.  A missing one is refused before anything is created.
LIBDIR=${CUDA_NATIVE_LIBDIR:-}
[ -n "$LIBDIR" ] ||
    die2 "CUDA_NATIVE_LIBDIR is not set; build the libraries with sh $HERE/mklibs.sh LIBDIR and set it to LIBDIR"
# Time: O(number of libraries).  Space: O(1).
for lib in libcuda.so.1 libcudart.so.13 libcudart_static.a libcudadevrt.a \
    libnvidia-ml.so.1 cuda_native_devrt.h; do
	[ -f "$LIBDIR/$lib" ] ||
	    die2 "$LIBDIR/$lib is missing; build the libraries with sh $HERE/mklibs.sh LIBDIR"
done

# The sources of the tools: the list the fatbin Makefile holds, read by
# the helper, so that the tree and the tools agree on what they are made
# of.
FATBIN_SRCS=`sh "$HERE/sources.sh" fatbin "$HERE"` || exit 1
CLANG_SRCS=`sh "$HERE/sources.sh" clang "$HERE"` || exit 1
NVCC_SRCS=`sh "$HERE/sources.sh" nvcc "$HERE"` || exit 1
PTXAS_SRCS=`sh "$HERE/sources.sh" ptxas "$HERE"` || exit 1
# Time: O(number of required source files).  Space: O(1).
for src in sdk/include/cuda.h libdevice/libdevice.cu \
    tools/cuda-native-clang.sh tools/cuda-native-fixes.sh \
    probe/empty.cu probe/limits.cu probe/texture.cu ptxas/ptxas.h ptxas/ptx_lower.h ptxas/ptx_lower_ops.h ptxas/ptxas_options.def \
    fatbin/cn_clang.h fatbin/cnfatbin.h fatbin/cncubin.h \
    fatbin/cuda-objdump-cubin.h \
    fatbin/cnfatbin_wire.h fatbin/cn_names.h fatbin/cntool.h \
    fatbin/nvfatbin_args.h fatbin/cuda-objdump-elf.h \
    nvcc/nvcc.h nvcc/nvcc_options.def libcudadevrt/cuda_native_devrt.h $FATBIN_SRCS $CLANG_SRCS $NVCC_SRCS $PTXAS_SRCS; do
	[ -f "$HERE/$src" ] || {
		echo "mksdk: $HERE/$src is missing; the source tree is incomplete (check out lib/cuda-native again)" >&2
		exit 1
	}
done

# The API level and our release, from the one place they are set: cuda.h.
macro() {
	sed -n "s/^#define $1 \\([0-9][0-9]*\\)\$/\\1/p" "$HERE/sdk/include/cuda.h"
}
api=$(macro CUDA_VERSION)
rel=$(macro CUDA_NATIVE_VERSION)
[ -n "$api" ] && [ -n "$rel" ] || {
	echo "mksdk: CUDA_VERSION or CUDA_NATIVE_VERSION missing in sdk/include/cuda.h" >&2
	exit 1
}
rel_major=$((rel / 10000))
rel_minor=$((rel % 10000 / 100))
rel_patch=$((rel % 100))
rel_version=$rel_major.$rel_minor.$rel_patch

# The data layout clang uses for nvptx64; empty output means clang failed.
# This runs before anything is created, so a refused clang leaves nothing.
probe=$("$CLANG" --target=$CN_CLANG_TARGET -S -emit-llvm \
    -x c /dev/null -o - 2>&1)
layout=$(cn_clang_layout "$CLANG")
[ -n "$layout" ] || {
	echo "mksdk: $CLANG cannot compile for $CN_CLANG_TARGET (built without the NVPTX target?); $CN_CLANG_FIX" >&2
	printf '%s\n' "$probe" | sed -n 1,5p >&2
	exit 1
}
set -- $CN_CLANG_VERSION
cl_major=$1
cl_minor=$2
cl_patch=$3

parent=$(dirname -- "$OUT")
[ -d "$parent" ] || mkdir -p -- "$parent" || exit 1
NEW=$(mktemp -d "$parent/.mksdk.XXXXXXXX") || exit 1
trap 'rm -rf -- "$NEW"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

mkdir "$NEW/bin" "$NEW/lib64" "$NEW/nvvm" "$NEW/nvvm/libdevice" || exit 1
mkdir -p "$NEW/$OFFLOAD_DIR" || exit 1
case $CLANG in
/*) ow_clang=$CLANG ;;
*/*) ow_clang=$PWD/$CLANG ;;
*) ow_clang=$(command -v -- "$CLANG") || ow_clang=$CLANG ;;
esac
offload_wrapper "$ow_clang" "$cl_major" "$LLVM_PKG_ROOT" "$NEW/$OFFLOAD_DIR" || exit 1
# The SDK's clang configuration: -B<CFGDIR> puts the offload directory on
# clang's program path (clang expands <CFGDIR> to the file's own directory,
# so the tree can move).  nvcc names it on every clang command, and the SDK's
# bin/clang++ runs the clang with it.
printf '%s\n' '-B<CFGDIR>' >"$NEW/$OFFLOAD_DIR/$CLANG_CONFIG_NAME" || exit 1
sdk_clang "$ow_clang" "$cl_major" "$OFFLOAD_DIR/$CLANG_CONFIG_NAME" "$LIBDEVICE_VIEWS" >"$NEW/bin/clang++" || exit 1
chmod 755 "$NEW/bin/clang++" || exit 1
mkdir -p "$NEW/share/cuda-native/schema" || exit 1
# The questions libcudadevrt.a answers: a header of the device runtime, not of
# the SDK clang includes, so it sits beside the schemas.
mkdir "$NEW/share/cuda-native/include" || exit 1
cp "$LIBDIR/cuda_native_devrt.h" "$NEW/share/cuda-native/include/cuda_native_devrt.h" || exit 1
cp -R "$HERE/sdk/include" "$NEW/include" || exit 1
# substitute SRC DST: fill the version placeholders carried by one source.
# Time: O(source size).  Space: O(source size) in sed's output stream.
substitute() {
	sed -e "s/@CUDA_NATIVE_VERSION@/$rel_version/g" \
	    -e "s/@CUDA_NATIVE_VERSION_MAJOR@/$rel_major/g" \
	    -e "s/@CUDA_NATIVE_VERSION_MINOR@/$rel_minor/g" \
	    -e "s/@CUDA_NATIVE_VERSION_PATCH@/$rel_patch/g" \
	    -e "s/@CUDA_API_MAJOR@/$((api / 1000))/g" \
	    -e "s/@CUDA_API_MINOR@/$((api % 1000 / 10))/g" \
	    "$1" >"$2"
}
cp "$HERE/tools/cuda-native-clang.sh" "$NEW/share/cuda-native/cuda-native-clang.sh" || exit 1

# The C tools: our fatbin container writer (nvfatbin, also installed as
# fatbinary) and its reader (cuda-objdump).  They are built with the base
# compiler and the base linker, so the tree carries no compiler of its own.
# Time: O(sources + total bytes).  Space: O(total bytes).
BUILD=$NEW/build
mkdir -p "$BUILD" || exit 1
for src in $FATBIN_SRCS; do
	base=${src#fatbin/}
	substitute "$HERE/$src" "$BUILD/$base" || exit 1
done
cp "$HERE/fatbin/cnfatbin.h" "$BUILD/cnfatbin.h" || exit 1
cp "$HERE/fatbin/cnfatbin_wire.h" "$BUILD/cnfatbin_wire.h" || exit 1
cp "$HERE/fatbin/cncubin.h" "$BUILD/cncubin.h" || exit 1
cp "$HERE/fatbin/cuda-objdump-cubin.h" "$BUILD/cuda-objdump-cubin.h" || exit 1
cp "$HERE/fatbin/cn_names.h" "$BUILD/cn_names.h" || exit 1
cp "$HERE/fatbin/cntool.h" "$BUILD/cntool.h" || exit 1
cp "$HERE/fatbin/nvfatbin_args.h" "$BUILD/nvfatbin_args.h" || exit 1
cp "$HERE/fatbin/cuda-objdump-elf.h" "$BUILD/cuda-objdump-elf.h" || exit 1
cp "$HERE/fatbin/cn_clang.h" "$BUILD/cn_clang.h" || exit 1
for src in $CLANG_SRCS; do
	[ -e "$BUILD/${src#fatbin/}" ] || cp "$HERE/$src" "$BUILD/${src#fatbin/}" || exit 1
done
# The schema cuda-objdump prints with --schema, as a C string.
awk '{ gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); \
    printf "\t\"%s\\n\"\n", $0 }' \
    "$HERE/schema/cuda-objdump-1.schema.json" >"$BUILD/schema.inc" || exit 1
CC=${CC:-cc}
command -v "$CC" >/dev/null 2>&1 || {
	echo "mksdk: no C compiler ($CC) in PATH; install the base system compiler" >&2
	exit 1
}
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$BUILD" \
    -o "$NEW/bin/nvfatbin" "$BUILD/nvfatbin.c" "$BUILD/nvfatbin_args.c" "$BUILD"/cnfatbin*.c \
    "$BUILD/cncubin.c" "$BUILD/cncubin_write.c" "$BUILD/cntool.c" -lmd || exit 1
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$BUILD" \
    -o "$NEW/bin/cuda-objdump" "$BUILD/cuda-objdump.c" "$BUILD/cuda-objdump-elf.c" \
    "$BUILD/cuda-objdump-cubin.c" "$BUILD/cncubin.c" "$BUILD"/cnfatbin*.c \
    "$BUILD/cntool.c" -lelf -lmd || exit 1
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$BUILD" \
    -o "$NEW/bin/cuda-native-clang" $(for src in $CLANG_SRCS; do printf '%s ' "$BUILD/${src#fatbin/}"; done) || exit 1
# nvcc, the compiler driver: the sources of nvcc/ and the clang search.
for src in nvcc/nvcc.h $NVCC_SRCS; do
	substitute "$HERE/$src" "$BUILD/${src#nvcc/}" || exit 1
done
cp "$HERE/nvcc/nvcc_options.def" "$BUILD/nvcc_options.def" || exit 1
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$BUILD" \
    -o "$NEW/bin/nvcc" $(for src in $NVCC_SRCS; do printf '%s ' "$BUILD/${src#nvcc/}"; done) \
    "$BUILD/cn_clang.c" || exit 1
# ptxas: the sources of ptxas/, the cubin writer and the argument checks the
# fatbin tools share.  bin/ptxas is the same program as bin/nvptxas.
for src in ptxas/ptxas.h ptxas/ptx_lower.h ptxas/ptx_lower_ops.h $PTXAS_SRCS; do
	substitute "$HERE/$src" "$BUILD/${src#ptxas/}" || exit 1
done
cp "$HERE/ptxas/ptxas_options.def" "$BUILD/ptxas_options.def" || exit 1
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror -fuse-ld=lld -I"$BUILD" \
    -o "$NEW/bin/nvptxas" $(for src in $PTXAS_SRCS; do printf '%s ' "$BUILD/${src#ptxas/}"; done) \
    "$BUILD/nvfatbin_args.c" "$BUILD/cntool.c" "$BUILD/cncubin.c" "$BUILD/cncubin_write.c" \
    "$BUILD/cnfatbin_sha256.c" || exit 1
cp "$NEW/bin/nvptxas" "$NEW/bin/ptxas" || exit 1
chmod 755 "$NEW/bin/nvptxas" "$NEW/bin/ptxas" || exit 1
chmod 755 "$NEW/bin/nvfatbin" "$NEW/bin/cuda-objdump" "$NEW/bin/cuda-native-clang" "$NEW/bin/nvcc" || exit 1
cp "$NEW/bin/nvfatbin" "$NEW/bin/fatbinary" || exit 1
chmod 755 "$NEW/bin/fatbinary" || exit 1
rm -rf -- "$BUILD"
# Time: O(number of schemas).  Space: O(1).
for schema in "$HERE"/schema/*; do
	[ -f "$schema" ] || {
		echo "mksdk: $schema is not a regular schema file" >&2
		exit 1
	}
	cp "$schema" "$NEW/share/cuda-native/schema/" || exit 1
done
# The compiler record of version.json.  An empty CUDA file is compiled for
# each architecture of the tree: the ones the clang accepts are listed, and
# the PTX .version it writes for the probe architecture is recorded.  A clang
# that does not know sm_121 lists sm_120 only; a clang that accepts none is
# refused.  Then each fix the SDK applies for a particular clang is probed
# (tools/cuda-native-fixes.sh), and only the ones the clang needs are applied.
PROBE=$NEW/probe
mkdir "$PROBE" || exit 1
: >"$PROBE/empty.cu"
# clang_cuda ARCH ARGS...: one device-only compile of the empty file.
# Time: O(clang run).  Space: O(1).
clang_cuda() {
	cc_arch=$1
	shift
	"$CLANG" -x cuda --cuda-path="$NEW" --cuda-gpu-arch="$cc_arch" \
	    --cuda-device-only -nocudalib "$@" "$PROBE/empty.cu"
}
archs=
arch_json=
# Time: O(architectures x clang run).  Space: O(1).
for a in $SDK_ARCHS; do
	clang_cuda "$a" -Wno-unknown-cuda-version -fsyntax-only >"$PROBE/$a.log" 2>&1 || continue
	archs="$archs $a"
	arch_json="$arch_json${arch_json:+,}\"$a\""
done
[ -n "$archs" ] || {
	echo "mksdk: $CLANG accepts none of the architectures $SDK_ARCHS; $CN_CLANG_FIX" >&2
	exit 1
}
# Each fix is probed with the first architecture the clang accepts, against the
# tree as built so far (every fix in place); the probe leaves it out in a copy.
set -- $archs
cn_fixes_probe "$CLANG" "$NEW" "$1" "$PROBE" "$HERE/probe" || exit 1
# Apply what the probes say: the config header carries the answer for the
# headers, a header the clang does not include is not installed, and the
# warning flag is passed only to a clang that warns.
if [ "$CN_FIX_limits_header_NEEDED" = yes ]; then
	cn_fix_config "$NEW/include/$CN_FIX_CONFIG_HEADER" 1 || exit 1
else
	cn_fix_config "$NEW/include/$CN_FIX_CONFIG_HEADER" 0 || exit 1
fi
[ "$CN_FIX_texture_fetch_header_NEEDED" = yes ] ||
    rm -f -- "$NEW/include/texture_fetch_functions.h" || exit 1
WNO_VERSION=
[ "$CN_FIX_unknown_cuda_version_NEEDED" = yes ] && WNO_VERSION=-Wno-unknown-cuda-version
ptx_text=$(clang_cuda "$PTX_PROBE_ARCH" $WNO_VERSION -S -o - 2>"$PROBE/ptx.log" |
    sed -n 's/^\.version \([0-9][0-9]*\)\.\([0-9][0-9]*\)$/\1.\2/p' | sed -n 1p)
[ -n "$ptx_text" ] || {
	echo "mksdk: $CLANG writes no PTX .version for $PTX_PROBE_ARCH; $CN_CLANG_FIX" >&2
	sed -n 1,5p "$PROBE/ptx.log" >&2
	exit 1
}
ptx_major=${ptx_text%.*}
ptx_minor=${ptx_text#*.}
rm -rf -- "$PROBE"
# json_str TEXT: TEXT as the inside of a JSON string.
json_str() {
	cn_fix_json_str "$1"
}
printf '{"cuda":{"name":"cuda-native","version":"%d.%d.%d","major":%d,"minor":%d,"patch":%d},' \
    $((api / 1000)) $((api % 1000 / 10)) 0 $((api / 1000)) $((api % 1000 / 10)) 0 \
    >"$NEW/version.json" || exit 1
printf '"cuda_native":{"version":"%s","major":%d,"minor":%d,"patch":%d,"track":"2380"},' \
    "$rel_version" "$rel_major" "$rel_minor" "$rel_patch" >>"$NEW/version.json" || exit 1
printf '"compiler":{"path":"%s","version":"%s.%s.%s","major":%d,"minor":%d,"patch":%d,' \
    "$(json_str "$CLANG")" "$cl_major" "$cl_minor" "$cl_patch" \
    "$cl_major" "$cl_minor" "$cl_patch" >>"$NEW/version.json" || exit 1
printf '"nvptx_datalayout":"%s","archs":[%s],"ptx_version":{"string":"%s","major":%d,"minor":%d},"fixes":%s}}\n' \
    "$(json_str "$layout")" "$arch_json" "$ptx_text" "$ptx_major" "$ptx_minor" "$(cn_fixes_json)" \
    >>"$NEW/version.json" || exit 1
# libdevice is compiled by the clang that links it.  clang writes the module
# flag nvvm-reflect-ftz into every CUDA device module, with the LLVM
# behaviour Override and the flush-to-zero mode of that compile.  Two modules
# with different Override values do not link, so a libdevice that carried it
# would break every -fcuda-flush-denormals-to-zero compile (nvcc
# --use_fast_math): every module of the build drops it, and the user's module
# alone sets the mode.
#
# The mode reaches libdevice's own code through __nvvm_reflect("__CUDA_FTZ"),
# which the NVPTX back end replaces by the value of that flag.  The parts are
# built twice, as they are (IEEE) and with CN_LIBDEVICE_FTZ and
# -fcuda-flush-denormals-to-zero (FTZ: the .ftz forms, prim.h), their
# exported names renamed to __cn_ieee_* and __cn_ftz_*, and each __nv_
# function becomes a call of one or the other on the reflected mode.  The
# dispatch module that links the three is not optimised, so the reflect
# stays for the user's compile to resolve.
#
# Bitcode is bound to the LLVM that wrote it: its nvptx64 data layout (clang
# 23 adds i256:256 to clang 21's) and its intrinsics differ between majors,
# and linking it into another major's module is a layout error.  So libdevice
# is built once per clang major, each by its own clang: the SDK's clang, then
# every other clang of the search (the base clang, the llvm21-23 ports) whose
# major is not built yet, or the clangs CUDA_NATIVE_LIBDEVICE_CLANGS names
# (none: only the SDK's clang).  Each goes to nvvm/libdevice/MAJOR/; the SDK's
# own is also nvvm/libdevice/libdevice.10.bc, where clang looks for it.
# build_libdevice CLANG WNO OUT WORK: libdevice for CLANG at OUT; WORK is a
# scratch directory it makes and removes; WNO is the version-warning flag.
# Time: O(size of libdevice) per mode.  Space: O(size of libdevice).
build_libdevice() {
	_bl_clang=$1 _bl_wno=$2 _bl_out=$3 _bl_work=$4
	mkdir "$_bl_work" || return 1
	for mode in $LIBDEVICE_MODES; do
		flags=
		[ "$mode" = ftz ] && flags="-DCN_LIBDEVICE_FTZ -fcuda-flush-denormals-to-zero"
		"$_bl_clang" -x cuda --cuda-path="$NEW" --cuda-gpu-arch=$LIBDEVICE_ARCH \
		    --cuda-device-only -emit-llvm -S -O3 -nocudalib $_bl_wno $flags \
		    -o "$_bl_work/$mode.ll" "$HERE/libdevice/libdevice.cu" || return 1
		drop_module_flag "$_bl_work/$mode.ll" "$LIBDEVICE_DROPPED_FLAG" || return 1
		sed -n 's/^define [^@]*@\(__nv_[A-Za-z0-9_]*\)(.*/\1/p' "$_bl_work/$mode.ll" |
		    sort -u >"$_bl_work/$mode.names" || return 1
		sed "s/@__nv_/@__cn_${mode}_/g" "$_bl_work/$mode.ll" >"$_bl_work/$mode.renamed.ll" || return 1
		"$_bl_clang" --target=$NVPTX_TRIPLE -x ir -c -emit-llvm \
		    -o "$_bl_work/$mode.bc" "$_bl_work/$mode.renamed.ll" || return 1
	done
	if ! cmp -s "$_bl_work/ieee.names" "$_bl_work/ftz.names" || [ ! -s "$_bl_work/ieee.names" ]; then
		echo "mksdk: the IEEE and FTZ builds of libdevice by $_bl_clang do not export the same functions" >&2
		return 1
	fi
	libdevice_dispatch "$("$_bl_clang" -print-resource-dir)/include/$LIBDEVICE_DECLARES" \
	    "$_bl_work/ieee.names" >"$_bl_work/dispatch.cu" || return 1
	"$_bl_clang" -x cuda --cuda-path="$NEW" --cuda-gpu-arch=$LIBDEVICE_ARCH \
	    --cuda-device-only -emit-llvm -S -O3 -nocudalib $_bl_wno \
	    -Xclang -disable-llvm-passes \
	    -Xclang -mlink-bitcode-file -Xclang "$_bl_work/ieee.bc" \
	    -Xclang -mlink-bitcode-file -Xclang "$_bl_work/ftz.bc" \
	    -o "$_bl_work/libdevice.ll" "$_bl_work/dispatch.cu" || return 1
	drop_module_flag "$_bl_work/libdevice.ll" "$LIBDEVICE_DROPPED_FLAG" || return 1
	mkdir -p "$(dirname -- "$_bl_out")" || return 1
	"$_bl_clang" --target=$NVPTX_TRIPLE -x ir -c -emit-llvm \
	    -o "$_bl_out" "$_bl_work/libdevice.ll" || return 1
	rm -rf -- "$_bl_work"
}
build_libdevice "$CLANG" "$WNO_VERSION" "$NEW/nvvm/libdevice/$cl_major/libdevice.10.bc" \
    "$NEW/nvvm/libdevice/build" || exit 1
cp "$NEW/nvvm/libdevice/$cl_major/libdevice.10.bc" "$NEW/nvvm/libdevice/libdevice.10.bc" || exit 1
LIBDEVICE_MAJORS=$cl_major
case ${CUDA_NATIVE_LIBDEVICE_CLANGS-} in
none) ld_others= ;;
'') ld_others="$CN_CLANG_BASE $CN_CLANG_PORTS" ;;
*) ld_others=$CUDA_NATIVE_LIBDEVICE_CLANGS ;;
esac
# Time: O(clangs x size of libdevice).  Space: O(size of libdevice).
for ld_clang in $ld_others; do
	cn_clang_has_nvptx "$ld_clang" || continue
	ld_v=$(cn_clang_version "$ld_clang")
	ld_major=${ld_v%% *}
	[ -n "$ld_major" ] && [ "$ld_major" -ge "$CN_CLANG_MIN" ] || continue
	case " $LIBDEVICE_MAJORS " in *" $ld_major "*) continue ;; esac
	# Every supported clang knows the warning flag; the SDK's 13.0 is newer
	# than the CUDA version a clang 21 or 23 knows.
	if build_libdevice "$ld_clang" -Wno-unknown-cuda-version \
	    "$NEW/nvvm/libdevice/$ld_major/libdevice.10.bc" "$NEW/nvvm/libdevice/build-$ld_major"; then
		LIBDEVICE_MAJORS="$LIBDEVICE_MAJORS $ld_major"
	else
		rm -rf -- "$NEW/nvvm/libdevice/build-$ld_major" "$NEW/nvvm/libdevice/$ld_major"
		echo "mksdk: notice: $ld_clang (clang $ld_major) did not build libdevice; the SDK has no libdevice for clang $ld_major" >&2
	fi
done
LIBDEVICE_MAJORS=$(printf '%s\n' $LIBDEVICE_MAJORS | sort -n | tr '\n' ' ' | sed 's/ $//')
# The libraries: the runtime (shared and static), the device runtime
# archive and the driver the runtime opens.  nvcc's link line names
# lib64/stubs, so that -lcuda links without a driver on the build host; the
# link resolves to the driver library installed beside it.
# Time: O(bytes of the libraries).  Space: O(1).
for lib in libcuda.so.1 libcudart.so.13 libcudart_static.a libcudadevrt.a \
    libnvidia-ml.so.1; do
	cp "$LIBDIR/$lib" "$NEW/lib64/$lib" || exit 1
done
chmod 755 "$NEW/lib64/libcuda.so.1" "$NEW/lib64/libcudart.so.13" \
    "$NEW/lib64/libnvidia-ml.so.1" || exit 1
ln -s libcudart.so.13 "$NEW/lib64/libcudart.so" || exit 1
ln -s libcuda.so.1 "$NEW/lib64/libcuda.so" || exit 1
ln -s libnvidia-ml.so.1 "$NEW/lib64/libnvidia-ml.so" || exit 1
mkdir "$NEW/lib64/stubs" || exit 1
ln -s ../libcuda.so.1 "$NEW/lib64/stubs/libcuda.so" || exit 1
ln -s ../libnvidia-ml.so.1 "$NEW/lib64/stubs/libnvidia-ml.so" || exit 1

# The guard every CUDA compile includes (cuda.h), and one --cuda-path view
# per libdevice major, now that include/ is complete.
libdevice_guard "$cl_major" "$LIBDEVICE_MAJORS" >"$NEW/include/$LIBDEVICE_GUARD" || exit 1
for ld_major in $LIBDEVICE_MAJORS; do
	libdevice_view "$NEW" "$ld_major" "$LIBDEVICE_MAJORS" || exit 1
done
# mktemp made NEW mode 0700; give the tree the usual directory mode.
chmod 755 "$NEW" || exit 1
# OUT may have changed while the tree was built: check it again, rename
# without following a link (mv -h), and verify the result.  A window remains
# between rmdir and mv: a directory that lands there is caught after mv,
# anything else makes mv fail.
RETRY="remove it or give another directory, then run mksdk.sh again"
[ -L "$OUT" ] && { echo "mksdk: $OUT became a symbolic link during the build; $RETRY" >&2; exit 1; }
removed=0
if [ -d "$OUT" ]; then
	if ! err=$(rmdir -- "$OUT" 2>&1); then
		if entries=$(ls -A -- "$OUT" 2>/dev/null); then
			if [ -n "$entries" ]; then
				echo "mksdk: $OUT is no longer empty; $RETRY" >&2
			else
				echo "mksdk: cannot remove the empty $OUT to put the tree there; $RETRY" >&2
			fi
		else
			echo "mksdk: cannot read $OUT; $RETRY" >&2
		fi
		[ -z "$err" ] || printf '%s\n' "$err" >&2
		exit 1
	fi
	removed=1
fi
if ! err=$(mv -h -- "$NEW" "$OUT" 2>&1); then
	echo "mksdk: cannot put the tree at $OUT (it changed during the build?); $RETRY" >&2
	[ -z "$err" ] || printf '%s\n' "$err" >&2
	# Put back the empty directory the caller gave.
	[ $removed -eq 1 ] && mkdir -- "$OUT" 2>/dev/null
	exit 1
fi
# mv moves NEW into OUT when a directory appeared there after rmdir: the
# tree then sits at OUT/<name of NEW>, not at OUT.
if [ -L "$OUT" ] || [ -e "$OUT/${NEW##*/}" ] || [ ! -f "$OUT/include/cuda.h" ]; then
	echo "mksdk: $OUT changed during the build; the tree is not in place (a copy may be left at $OUT/${NEW##*/}); $RETRY" >&2
	exit 1
fi
trap - EXIT
echo "sdk: $OUT"
