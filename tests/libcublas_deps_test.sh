#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublas_deps_test.sh - the dependency list of each device object of
# lib/libcublas (the Makefile and lt/Makefile) names every header the device
# source reaches, so that an edit of any of them rebuilds the object, and the
# mode of the scalar lowering (CB_SCALAR_PTX) is a dependency too.
#
# The headers are not read from the sources by this test: the compiler's own
# dependency output (cc -MM, with the include directories of the build) says
# which files it reads.  Cases:
#  - every device source (device/*.cu) has a dependency list that names it;
#  - the list names every header of lib/libcublas the compiler reads for it,
#    and every header of the SDK that belongs to the library (cublas*.h,
#    cuComplex.h, library_types.h); the headers of the toolchain's runtime
#    (cuda_runtime.h and what it includes) are the SDK build's, not tracked;
#  - a list with one header removed is refused by the same check;
#  - a device object that is up to date is rebuilt when the mode of the
#    lowering changes, and is not when it stays.
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
LIB=$REPO/lib/libcublas
SDKINC=$REPO/lib/cuda-native/sdk/include
: "${TMPDIR:?set TMPDIR to an existing scratch directory}"
W=$(mktemp -d "$TMPDIR/libcublas-deps.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
fail=0
ok() { printf 'ok   %s\n' "$*"; }
no() { printf 'FAIL %s\n' "$*"; fail=$((fail + 1)); }

# path_of FILE: the real path, so that ../ and links compare equal
path_of() { realpath "$1" 2>/dev/null || printf '%s\n' "$1"; }

# lists: every variable of a dependency list, with its expansion, one file per line
# (var<TAB>path).  The Makefiles are read by make itself, with a SDK that is not there.
dep_vars() {
	( cd "$LIB" && grep -hE '^[A-Z_0-9]+_DEPS[[:space:]]*[?+]?=' Makefile lt/Makefile |
	    sed -E 's/[[:space:]]*[?+]?=.*//' | sort -u )
}
expand() {	# expand VAR: the files of a variable, one path each
	for _mk in "$LIB" "$LIB/lt"; do
		_x=$(cd "$_mk" && make -V "$1" CUDA_NATIVE_SDK=/nonexistent SDKINC="$SDKINC" CB_SCALAR_PTX=no 2>/dev/null)
		[ -n "$_x" ] && { printf '%s\n' $_x; return; }
	done
}

# reads SRC: the files of the library the compiler reads for a device source.  The sources
# read other files in the device pass (__CUDA_ARCH__) and in the scalar lowering
# (CB_SCALAR_PTX, device/norm_root.h): the union of the three runs.
reads() {
	for _defs in "" "-D__CUDA_ARCH__=1200" "-D__CUDA_ARCH__=1200 -DCB_SCALAR_PTX"; do
		( cd "$LIB" && cc -x c++ -MM -MG $_defs -I"$LIB" -I"$LIB/api" -I"$LIB/lt" -I"$SDKINC" -iquote "$SDKINC" "$1" 2>/dev/null |
		    tr ' ' '\n' | sed -e '/^\\$/d' -e '/^$/d' -e '/:$/d' |
		    while read -r _f; do
			case $_f in
			/*) ;;
			*) [ -f "$LIB/$_f" ] && _f=$LIB/$_f || { [ -f "$LIB/device/$_f" ] && _f=$LIB/device/$_f; } ;;
			esac
			path_of "$_f"
		    done )
	done | sort -u
}

# tracked FILE: whether the file is one the list must name
tracked() {
	case $1 in
	"$LIB"/*) return 0 ;;
	"$(path_of "$SDKINC")"/cublas*.h|"$(path_of "$SDKINC")"/cuComplex.h|"$(path_of "$SDKINC")"/library_types.h) return 0 ;;
	esac
	return 1
}

# missing LIST SRC: the files the compiler reads for SRC that LIST lacks
missing() {
	for _r in $(reads "$2"); do
		tracked "$_r" || continue
		[ "$_r" = "$(path_of "$LIB/$2")" ] && continue
		grep -qxF "$_r" "$1" || printf '%s\n' "${_r#$REPO/}"
	done
}

# CB_LOWER_DEP is on the line of every device rule (checked below): the lowering script, the
# stamp of the mode and the headers of the SDK that belong to the library.  A list is the
# variable of the source and that.
expand CB_LOWER_DEP | while read -r _p; do path_of "$_p"; done | sort -u > "$W/common"
dep_vars > "$W/vars"
for var in $(cat "$W/vars"); do
	{ expand "$var" | while read -r _p; do path_of "$_p"; done; cat "$W/common"; } | sort -u > "$W/list.$var"
done
# every rule of a device object names CB_LOWER_DEP (the two of lt through their lists)
rules=$(cd "$LIB" && grep -hE '^[a-z_0-9]+_device\.(o|pico):' Makefile | wc -l | tr -d ' ')
bare=$(cd "$LIB" && grep -hE '^[a-z_0-9]+_device\.(o|pico):' Makefile | grep -vc 'CB_LOWER_DEP')
[ "$rules" -ge 32 ] && [ "$bare" -eq 0 ] && ok "all $rules rules of the device objects name CB_LOWER_DEP" ||
    no "$bare of $rules rules of the device objects do not name CB_LOWER_DEP"
[ "$(cd "$LIB" && grep -cE '^(NARROW|TRANSFORM)_DEPS=.*CB_LOWER_DEP' lt/Makefile)" -eq 2 ] &&
    ok "the two lists of lt name CB_LOWER_DEP" || no "a list of lt does not name CB_LOWER_DEP"

n=0
for src in $(cd "$LIB" && ls device/*.cu); do
	n=$((n + 1))
	var=
	for v in $(cat "$W/vars"); do
		grep -qxF "$(path_of "$LIB/$src")" "$W/list.$v" && { var=$v; break; }
	done
	if [ -z "$var" ]; then
		no "no dependency list names $src"
		continue
	fi
	m=$(missing "$W/list.$var" "$src" | tr '\n' ' ')
	[ -z "$m" ] && ok "$var names every header the compiler reads for $src" || no "$var lacks $m(read for $src)"
done
[ "$n" -ge 18 ] && ok "the $n device sources of the library were all looked at" || no "only $n device sources were found (18 are expected)"

# the check refuses a list that lacks a header: take scalar_load.h out of the list of the gels source
sed '/scalar_load\.h$/d' "$W/list.GELS_DEPS" > "$W/list.cut"
m=$(missing "$W/list.cut" device/cublas_gels.cu | tr '\n' ' ')
case $m in *scalar_load.h*) ok "a list without device/scalar_load.h is refused for the gels source" ;;
*) no "the check did not see that scalar_load.h was taken out of the list (it said: $m)" ;; esac

# ---- the mode of the lowering is a dependency ----------------------------------
# A fake SDK whose compiler driver only names a compiler, and a directory of objects
# whose device object is newer than every source: make -n says what it would do.
mkdir -p "$W/sdk/bin" "$W/obj"
printf '#!/bin/sh\necho /usr/bin/cc\n' > "$W/sdk/bin/cuda-native-clang"
chmod 755 "$W/sdk/bin/cuda-native-clang"
dry() {	# dry MODE-VARIABLE TARGET [DIR] [VARIABLE=VALUE...]: what make would run for the target
	_mode=$1; _target=$2; _dir=${3:-$LIB}
	shift 3 2>/dev/null || shift $#
	( cd "$_dir" && make -n MAKEOBJDIR="$W/obj" CUDA_NATIVE_SDK="$W/sdk" SDKINC="$SDKINC" \
	    CB_SCALAR_PTX="$_mode" "$@" "$_target" 2>&1 )
}
# the stamp of the capabilities of the default build (a device object is not the one to keep when they change)
arch_stamp=$(cd "$LIB" && make -V CB_ARCH_STAMP CUDA_NATIVE_SDK="$W/sdk" SDKINC="$SDKINC")
for target in "cublas_geam_device.o:$LIB" "cublaslt_narrow.o:$LIB/lt"; do
	obj=${target%%:*}
	dir=${target#*:}
	rm -rf "$W/obj"; mkdir -p "$W/obj"
	touch "$W/obj/cb-scalar-ptx-plain.stamp" "$W/obj/$arch_stamp"
	touch -t 203012312359 "$W/obj/$obj"
	out=$(dry no "$obj" "$dir")
	case $out in *"is up to date"*|*"nothing to be done"*) ok "$obj is not rebuilt when the mode stays (plain)" ;;
	*) no "$obj would be rebuilt with the mode unchanged: $(printf '%s' "$out" | sed -n 1p)" ;; esac
	out=$(dry yes "$obj" "$dir")
	case $out in *"touch cb-scalar-ptx-scalar.stamp"*) ok "$obj is rebuilt when the lowering is switched on" ;;
	*) no "$obj is not rebuilt when the lowering is switched on" ;; esac
	# the capabilities are a dependency like the mode: other cubins, or other PTX, rebuild the object, and the same ones do not
	out=$(dry no "$obj" "$dir" CUDA_CUBIN_SMS="86 120")
	case $out in *"touch cb-archs-86_120-ptx75.stamp"*) ok "$obj is rebuilt when the cubins change" ;;
	*) no "$obj is not rebuilt when the cubins change: $(printf '%s' "$out" | sed -n 1p)" ;; esac
	out=$(dry no "$obj" "$dir" CUDA_PTX_SM=86)
	case $out in *"touch cb-archs-75_86_120_121-ptx86.stamp"*) ok "$obj is rebuilt when the PTX capability changes" ;;
	*) no "$obj is not rebuilt when the PTX capability changes: $(printf '%s' "$out" | sed -n 1p)" ;; esac
	rm -f "$W/obj/cb-scalar-ptx-plain.stamp"
	touch "$W/obj/cb-scalar-ptx-scalar.stamp"
	touch -t 203012312359 "$W/obj/$obj"
	out=$(dry no "$obj" "$dir")
	case $out in *"touch cb-scalar-ptx-plain.stamp"*) ok "$obj is rebuilt when the lowering is switched off" ;;
	*) no "$obj is not rebuilt when the lowering is switched off" ;; esac
done
[ "$fail" -eq 0 ] && echo "libcublas_deps_test: PASS" || echo "libcublas_deps_test: $fail FAILED"
[ "$fail" -eq 0 ]
