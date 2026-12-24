#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# The kernels of the matrix addition must not read a scalar through the
# address of a by-value parameter.  Such a kernel selects between the
# address of the copy inside the parameter and the address in device memory,
# and reads global memory at the offset of the parameter: a wrong factor,
# silently.
#
# The kernels are built as their Makefiles build them, the PTX is taken out
# of the objects, and the native PTX compiler is run on it.
#
# The compiler refuses the kernels today for its own reasons: it does not
# track the space of an address in a loop.  The refusal is the expected one:
# the compiler refuses a loop in which an address has two spaces.  It is the
# compiler's own work, and the check does not fail on it.  A refusal that
# names the address of a parameter fails: that is the shape this ticket is
# about.
#
# CUDA_NATIVE_SDK names the built native SDK, NVPTX_COMPILE the native PTX
# compiler, and TMPDIR an existing scratch directory; never use the system
# /tmp.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "libcublas_geam_ptx_check: TMPDIR must be absolute" >&2; exit 99 ;;
esac
: "${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the built native SDK}"
: "${NVPTX_COMPILE:?set NVPTX_COMPILE to the native PTX compiler}"
SM=${SM:-120}

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

[ -x "$NVPTX_COMPILE" ] || {
	echo "libcublas_geam_ptx_check: no PTX compiler at $NVPTX_COMPILE" >&2
	exit 98
}
[ -x "$CUDA_NATIVE_SDK/bin/cuda-objdump" ] || {
	echo "libcublas_geam_ptx_check: no cuda-objdump in $CUDA_NATIVE_SDK/bin" >&2
	exit 98
}

W=$(mktemp -d "$TMPDIR/libcublas-geam-ptx.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM

# ---- a fresh copy of the staged tree, never the working tree -----------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
expect_rc "a fresh copy of the staged tree" "$?" 0
L=$SRC/lib/libcublas

# ---- the kernels build as their Makefiles build them --------------------------
# The PTX compiler of the build is a stand-in that answers the golden image:
# the object must carry the PTX of the kernel, and the real compiler is run
# on that PTX below.
mkdir -p "$W/fxptx"
cat >"$W/fxptx/nvptx-compile" <<'FXEOF'
#!/bin/sh
case $1 in
--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
FXEOF
chmod 755 "$W/fxptx/nvptx-compile"
GOLDEN_IMG=$SRC/tests/data/ptxas/vector_add.sm120.nvptximg
export GOLDEN_IMG
CUDA_NATIVE_PTX_COMPILER=$W/fxptx/nvptx-compile
export CUDA_NATIVE_PTX_COMPILER
mkdir -p "$W/obj" "$W/objlt"
(cd "$L" && MAKEOBJDIR="$W/obj" CUDA_NATIVE_SDK="$CUDA_NATIVE_SDK" \
    make cublas_geam_device.pico) >"$W/build-geam.log" 2>&1
expect_rc "the GEAM device kernel builds" "$?" 0
(cd "$L/lt" && MAKEOBJDIR="$W/objlt" CUDA_NATIVE_SDK="$CUDA_NATIVE_SDK" \
    make cublaslt_transform_kernel.pico) >"$W/build-transform.log" 2>&1
expect_rc "the cuBLASLt transform kernel builds" "$?" 0

# ---- the address of a parameter must not be selected -------------------------
# A register that holds the address of the parameter buffer, or the address
# of a field of it, must not be the operand of a select: a kernel that
# selects between such an address and an address in device memory reads
# global memory at the offset of the parameter.
param_address_selected() {
	awk '
	function reg(field) {
		sub(/[,;].*$/, "", field)
		return field
	}
	$1 ~ /^mov\./ && $3 ~ /_param_[0-9]+/ {
		params[reg($2)] = 1
	}
	$1 ~ /^cvta\./ {
		if ($3 ~ /\.param$/ || reg($3) in params)
			params[reg($2)] = 1
	}
	$1 ~ /^add\./ {
		for (i = 3; i <= NF; i++)
			if (reg($i) in params)
				params[reg($2)] = 1
	}
	$1 ~ /^selp\./ {
		for (i = 2; i <= NF; i++)
			if (reg($i) in params)
				found = 1
	}
	END { exit found ? 1 : 0 }
	' "$1"
}

# The detector must catch a kernel that takes the address of a parameter and
# selects it with an address in device memory.  The parameter is not the
# first one: the factors are parameters of their own.
cat >"$W/bad.ptx" <<'PTXEOF'
.visible .entry bad(
	.param .align 8 .b8 bad_param_0[8],
	.param .align 8 .b8 bad_param_1[16],
	.param .u64 bad_param_2,
	.param .u64 bad_param_3,
	.param .u64 bad_param_4
)
{
	.reg .b64 	%rd<4>;
	mov.u64 	%rd1, bad_param_2;
	add.s64 	%rd2, %rd1, 176;
	cvta.param.u64 	%rd3, %rd2;
	mov.b64 	%rd4, 0;
	selp.b64 	%rd3, %rd4, %rd3, %p1;
	ret;
}
PTXEOF
param_address_selected "$W/bad.ptx"
if [ $? -eq 0 ]; then
	bad "the detector misses the address of a parameter in a select"
else
	ok "the detector catches the address of a parameter in a select"
fi

# ---- the PTX of each kernel, and what it holds -------------------------------
# The PTX is the member of the fatbinary that is PTX, found by its kind and
# not by its place: another member may come before it.
check_kernel() {
	name=$1
	object=$2
	entry=$3

	"$CUDA_NATIVE_SDK/bin/cuda-objdump" --json "$object" >"$W/members.json" 2>&1
	index=$(grep -o '"index":[0-9]*,"kind":"ptx"' "$W/members.json" |
	    sed 's/"index":\([0-9]*\),.*/\1/')
	count=$(grep -o '"kind":"ptx"' "$W/members.json" | wc -l)
	if [ "$count" -ne 1 ] || [ -z "$index" ]; then
		bad "the $name object holds $count PTX members"
		return 1
	fi
	ok "the $name object holds one PTX"
	"$CUDA_NATIVE_SDK/bin/cuda-objdump" --extract "$index" "$W/$name.ptx" \
	    "$object" >"$W/extract.log" 2>&1
	if [ $? -ne 0 ] || [ ! -s "$W/$name.ptx" ]; then
		bad "the PTX of the $name kernel comes out of the object"
		return 1
	fi
	ok "the PTX of the $name kernel comes out of the object"

	# The checks below are about the kernel of this object: the PTX must
	# name it.
	grep -q "\.visible \.entry .*$entry" "$W/$name.ptx"
	if [ $? -ne 0 ]; then
		bad "the PTX holds no $entry kernel"
		return 1
	fi
	ok "the PTX holds the $entry kernel"

	grep -qE 'cvta(\.to)?\.param' "$W/$name.ptx"
	if [ $? -eq 0 ]; then
		bad "the PTX of $entry takes the address of a parameter"
	else
		ok "the PTX of $entry takes no address of a parameter"
	fi
	param_address_selected "$W/$name.ptx"
	if [ $? -eq 0 ]; then
		ok "the PTX of $entry selects no address of a parameter"
	else
		bad "the PTX of $entry selects the address of a parameter"
	fi
	grep -q 'prmt' "$W/$name.ptx"
	if [ $? -eq 0 ]; then
		bad "the PTX of $entry holds a prmt, which the compiler does not implement"
	else
		ok "the PTX of $entry holds no prmt"
	fi
	grep -q 'ld\.param\.v' "$W/$name.ptx"
	if [ $? -eq 0 ]; then
		bad "the PTX of $entry reads the parameter space with a vector access"
	else
		ok "the PTX of $entry reads the parameter space one element at a time"
	fi

	# What the native PTX compiler says of it.  A refusal that names the
	# address of a parameter is the shape this ticket is about, and it
	# fails: every line of the answer is read, whatever line the refusal
	# stands on.  The refusal that is expected is the compiler's own: it
	# refuses a loop in which an address has two spaces.
	"$NVPTX_COMPILE" --sm "$SM" <"$W/$name.ptx" >"$W/$name.nvptximg" \
	    2>"$W/$name.err"
	rc=$?
	if [ "$rc" -eq 0 ]; then
		printf 'note the native PTX compiler accepts the %s kernel\n' "$entry"
	elif grep -q 'parameter of the kernel' "$W/$name.err" ||
	    grep -q 'is the address of a parameter' "$W/$name.err"; then
		bad "the compiler refuses the $entry kernel for the address of a parameter"
		return 1
	elif grep -q 'names the global space at the label' "$W/$name.err"; then
		ok "the compiler refuses a loop in which an address has two spaces"
	else
		printf 'note the compiler refuses the %s kernel: %s\n' "$entry" \
		    "$(sed -n '1p' "$W/$name.err")"
	fi
}

check_kernel geam "$W/obj/cublas_geam_device.pico" geam_kernel
check_kernel transform "$W/objlt/cublaslt_transform_kernel.pico" transform_kernel

# The factors of a run are named in one place: the kernels must not write
# the list of them a second time, or a swap of the alpha and the beta would
# compute the wrong sum without any complaint.
for kernel in device/cublas_geam.cu device/cublaslt_transform.cu; do
	grep -q 'CB_MATRIX_ADD_FACTOR_PARAMETERS' "$L/$kernel"
	expect_rc "$kernel takes the factors from the shared list" "$?" 0
	grep -q 'CB_MATRIX_ADD_FACTOR_ARGUMENTS' "$L/$kernel"
	expect_rc "$kernel passes the factors in the shared order" "$?" 0
	grep -q 'CB_MATRIX_ADD_FACTOR_LOAD' "$L/$kernel"
	expect_rc "$kernel reads the factors from the shared helper" "$?" 0
	grep -q 'alpha_device, double alpha_re' "$L/$kernel"
	if [ $? -eq 0 ]; then
		bad "$kernel writes the list of the factors a second time"
	else
		ok "$kernel writes the list of the factors nowhere"
	fi
done

printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
