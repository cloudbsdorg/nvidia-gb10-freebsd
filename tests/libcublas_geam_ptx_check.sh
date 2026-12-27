#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Check each CUDA entry for a select involving a parameter address and for
# conversion from parameter space to generic space. Selecting a parameter
# address can make a scalar load read global memory at the parameter offset.
#
# Build with the library Makefiles and inspect the embedded PTX. Native
# compiler acceptance is informational.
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
COMPILED=0
ATTEMPTED=0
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
    make cublas_device.pico cublas_dgmm_device.pico cublas_geam_device.pico \
    cublas_gels_device.pico cublas_gemv_device.pico cublas_ger_device.pico \
    cublas_getri_device.pico cublas_lu_factor_device.pico \
    cublas_lu_solve_device.pico cublas_matinv_device.pico cublas_qr_device.pico \
    cublas_rankk_device.pico cublas_trmm_device.pico cublas_trsm_device.pico \
    cublas_vector_reduce_device.pico cublas_vector_update_device.pico) >"$W/build.log" 2>&1
expect_rc "the cuBLAS device kernels build" "$?" 0
(cd "$L/lt" && MAKEOBJDIR="$W/objlt" CUDA_NATIVE_SDK="$CUDA_NATIVE_SDK" \
    make cublaslt_narrow.pico cublaslt_transform_kernel.pico) >"$W/build-lt.log" 2>&1
expect_rc "the cuBLASLt device kernels build" "$?" 0

# Keep the module preamble and helpers so the compiler sees a usable PTX
# module, while every other entry is skipped in its entirety.
extract_entry() {
	awk -v name="$2" '
	/^[[:space:]]*([.]visible[[:space:]]+)?[.]entry[[:space:]]+/ {
		symbol = $0
		sub(/^.*[.]entry[[:space:]]+/, "", symbol)
		sub(/[(].*$/, "", symbol)
		selected = symbol == name
		if (selected)
			count++
		in_entry = 1
	}
	!in_entry || selected { print }
	in_entry && /^}[[:space:]]*$/ { in_entry = 0 }
	END { exit !(count == 1 && !in_entry) }
	' "$1"
}

manual_factors() {
	grep -Eq '(^|[^[:alnum:]_])(alpha|beta)_(device|re|im)([^[:alnum:]_]|$)'
}

# The signature of a kernel: the lines from the name of the kernel to the
# line that closes it.  The values a kernel takes are read from there, and
# not from the spelling of the file.
kernel_signature() {
	awk -v kernel="$2" '
	$0 ~ "^" kernel "\\(" { inside = 1 }
	inside { print }
	inside && /\)$/ { inside = 0 }
	' "$1"
}

# Record parameter symbols and follow their addresses through moves and
# address arithmetic. A load from a parameter reads its value.
entry_address_operations() {
	awk '
	function address(operand) {
		sub(/[+-].*$/, "", operand)
		return (operand in symbols) || (operand in addresses)
	}
	{
		sub(/\/\/.*/, "")
	}
	/^[[:space:]]*([.]visible[[:space:]]+)?[.]entry[[:space:]]+/ {
		in_entry = 1
	}
	!in_entry { next }
	/^}[[:space:]]*$/ { in_entry = 0; next }
	{
		line = $0
		while (match(line, /[.]param[[:space:]]+([.][[:alnum:]]+[[:space:]]+([[:digit:]]+[[:space:]]+)?)+[[:alpha:]_$][[:alnum:]_$]*/)) {
			declaration = substr(line, RSTART, RLENGTH)
			sub(/^.*[[:space:]]/, "", declaration)
			symbols[declaration] = 1
			line = substr(line, RSTART + RLENGTH)
		}
	}
	{
		sub(/^[[:space:]]*([[:alnum:]_$]+:[[:space:]]*)?(@!?%[^[:space:]]+[[:space:]]+)?/, "")
		split($0, operand, /[[:space:],;]+/)
	}
	operand[1] ~ /^cvta[.]param[.]/ {
		conversion = 1
		addresses[operand[2]] = 1
	}
	operand[1] ~ /^(mov|add|sub|cvta[.]to[.]param)[.]/ &&
	    (address(operand[3]) || address(operand[4])) {
		addresses[operand[2]] = 1
	}
	operand[1] ~ /^selp[.]/ && (address(operand[3]) || address(operand[4])) {
		selection = 1
		addresses[operand[2]] = 1
	}
	END {
		if (selection)
			print "select"
		if (conversion)
			print "cvta.param"
	}
	' "$1"
}

# Exact PTX symbols, followed by the reason each conversion is needed.
cat >"$W/conversion-exceptions" <<'EOF'
_ZL13matinv_kernelIfEv13cb_matinv_job passes the float job address to the out-of-line inversion helper
_ZL13matinv_kernelIdEv13cb_matinv_job passes the double job address to the out-of-line inversion helper
_ZL13matinv_kernelI6float2Ev13cb_matinv_job passes the cuComplex job address to the out-of-line inversion helper
_ZL13matinv_kernelI7double2Ev13cb_matinv_job passes the cuDoubleComplex job address to the out-of-line inversion helper
EOF

check_entry_ptx() {
	operations=$(entry_address_operations "$1") || {
		bad "cannot scan the PTX of $2"
		return 1
	}
	if printf '%s\n' "$operations" | grep -qx select; then
		bad "the PTX of $2 selects a parameter address"
	else
		ok "the PTX of $2 selects no parameter address"
	fi

	reason=$(awk -v symbol="$2" '$1 == symbol { $1 = ""; print }' "$W/conversion-exceptions")
	if printf '%s\n' "$operations" | grep -qx 'cvta[.]param'; then
		if [ -n "$reason" ]; then
			ok "$2${reason}"
		else
			bad "the PTX of $2 converts a parameter address to generic space"
		fi
	elif [ -n "$reason" ]; then
		bad "$2 no longer needs its cvta.param exception"
	else
		ok "the PTX of $2 has no cvta.param"
	fi
}

# Keep the two rule violations independent in the controls.
cat >"$W/select.ptx" <<'PTXEOF'
.visible .entry select_address(
	.param .align 8 .b8 job[16],
	.param .u64 device_pointer
)
{
	.reg .b64 %rd<5>;
	.reg .pred %p;
	mov.b64 %rd1, job;
	add.s64 %rd2, %rd1, 8;
	ld.param.u64 %rd3, [device_pointer];
	setp.ne.u64 %p, %rd3, 0;
	selp.b64 %rd4, %rd2, %rd3, %p;
	ret;
}
PTXEOF

cat >"$W/convert.ptx" <<'PTXEOF'
.visible .entry convert_address(.param .align 8 .b8 job[16])
{
	.reg .b64 %rd<3>;
	mov.b64 %rd1, job;
	cvta.param.u64 %rd2, %rd1;
	ret;
}
PTXEOF

check_ptx_control() {
	(
		PASS=0
		FAIL=0
		check_entry_ptx "$1" "$2"
		[ "$FAIL" -eq 0 ]
	)
}

check_ptx_control "$W/select.ptx" select_address >"$W/select-control.log"
expect_rc "the PTX check rejects a parameter-address select" "$?" 1
check_ptx_control "$W/convert.ptx" convert_address >"$W/convert-control.log"
expect_rc "the PTX check rejects cvta.param outside the exception list" "$?" 1

extract_entry "$W/select.ptx" select_address >"$W/single.ptx"
expect_rc "entry lookup accepts exactly one match" "$?" 0
extract_entry "$W/select.ptx" select >"$W/missing.ptx"
expect_rc "entry lookup rejects a prefix" "$?" 1
cat "$W/select.ptx" "$W/select.ptx" >"$W/duplicate.ptx"
extract_entry "$W/duplicate.ptx" select_address >"$W/multiple.ptx"
expect_rc "entry lookup rejects duplicate matches" "$?" 1

printf '%s\n' 'trsm_kernel(struct cb_trsm_factor factor, const void *alpha_device,' \
    '    double alpha_re, double alpha_im)' >"$W/split.sig"
kernel_signature "$W/split.sig" trsm_kernel | manual_factors
expect_rc "the signature check finds a split factor list" "$?" 0

# ---- the PTX of each kernel, and what it holds -------------------------------
# The PTX is the member of the fatbinary that is PTX, found by its kind and
# not by its place: another member may come before it.
check_module() {
	object=$1
	name=$(basename "$object" .pico)

	"$CUDA_NATIVE_SDK/bin/cuda-objdump" --json "$object" >"$W/members.json" 2>&1
	index=$(grep -o '"index":[0-9]*,"kind":"ptx"' "$W/members.json" |
	    sed 's/"index":\([0-9]*\),.*/\1/')
	count=$(grep -o '"kind":"ptx"' "$W/members.json" | wc -l)
	if [ "$count" -ne 1 ] || [ -z "$index" ]; then
		bad "the $name object holds $count PTX members"
		return 1
	fi
	ok "the $name object holds one PTX member"
	module="$W/$name.ptx"
	if ! "$CUDA_NATIVE_SDK/bin/cuda-objdump" --extract "$index" "$module" \
	    "$object" >"$W/extract.log" 2>&1 || [ ! -s "$module" ]; then
		bad "cannot extract the PTX of $name"
		return 1
	fi
	ok "the PTX of $name comes out of the object"

	awk '
	/^[[:space:]]*([.]visible[[:space:]]+)?[.]entry[[:space:]]+/ {
		sub(/^.*[.]entry[[:space:]]+/, "")
		sub(/[(].*$/, "")
		print
	}' "$module" >"$W/entries"
	if [ ! -s "$W/entries" ]; then
		bad "the PTX of $name holds no entries"
		return 1
	fi
	while IFS= read -r symbol; do
		check_entry "$module" "$symbol"
	done <"$W/entries"
}

check_entry() {
	if ! extract_entry "$1" "$2" >"$W/entry.ptx"; then
		bad "the PTX must hold exactly one $2 entry"
		return 1
	fi
	ok "the PTX holds exactly one $2 entry"
	printf '%s\n' "$2" >>"$W/checked-entries"
	check_entry_ptx "$W/entry.ptx" "$2"

	ATTEMPTED=$((ATTEMPTED + 1))
	if "$NVPTX_COMPILE" --sm "$SM" <"$W/entry.ptx" >"$W/compiled.nvptximg" 2>"$W/compiler.err"; then
		COMPILED=$((COMPILED + 1))
	fi
}

: >"$W/checked-entries"
for object in "$W/obj/"*.pico "$W/objlt/"*.pico; do
	check_module "$object"
done
while read -r symbol _reason; do
	if ! grep -Fqx "$symbol" "$W/checked-entries"; then
		bad "$symbol is absent from the PTX and its cvta.param exception is stale"
	fi
done <"$W/conversion-exceptions"
printf 'note native PTX compiler accepted %d of %d entries\n' "$COMPILED" "$ATTEMPTED"

# The factors of a run are named in one place: the kernels must not write
# the list of them a second time, or a swap of the alpha and the beta would
# compute the wrong sum without any complaint.  The signature of the kernel
# is read, and not the spelling of the file.
signature=$(kernel_signature "$L/device/cublas_geam.cu" geam_kernel)
printf '%s\n' "$signature" | grep -q 'CB_MATRIX_ADD_FACTOR_PARAMETERS'
expect_rc "the GEAM kernel takes the factors from the shared list" "$?" 0
printf '%s\n' "$signature" | manual_factors
expect_rc "the GEAM kernel has no manual factor parameters" "$?" 1
signature=$(kernel_signature "$L/device/cublaslt_transform.cu" transform_kernel)
printf '%s\n' "$signature" | grep -q 'CB_MATRIX_ADD_FACTOR_PARAMETERS'
expect_rc "the cuBLASLt transform kernel takes the factors from the shared list" "$?" 0
printf '%s\n' "$signature" | manual_factors
expect_rc "the cuBLASLt transform kernel has no manual factor parameters" "$?" 1
for kernel in device/cublas_geam.cu device/cublaslt_transform.cu; do
	grep -q 'CB_MATRIX_ADD_FACTOR_ARGUMENTS' "$L/$kernel"
	expect_rc "$kernel passes the factors in the shared order" "$?" 0
	grep -q 'CB_MATRIX_ADD_FACTOR_LOAD' "$L/$kernel"
	expect_rc "$kernel reads the factors from the shared helper" "$?" 0
done

# The same for the solve family: the factor and the addresses of the matrices
# of the member are named in one place, in the header of the family, and the
# kernel takes them as parameters of their own.
grep -q 'struct cb_trsm_factor {' "$L/trsm_math.h"
expect_rc "the family names the factor of a solve in one place" "$?" 0
grep -q 'struct cb_trsm_members {' "$L/trsm_math.h"
expect_rc "the family names the addresses of the matrices in one place" "$?" 0
signature=$(kernel_signature "$L/device/cublas_trsm_device.cu" trsm_kernel)
printf '%s\n' "$signature" | grep -q 'struct cb_trsm_factor factor'
expect_rc "the solve kernel takes the factor as a parameter of its own" "$?" 0
printf '%s\n' "$signature" | grep -q 'struct cb_trsm_members members'
expect_rc "the solve kernel takes the addresses as parameters of their own" "$?" 0
printf '%s\n' "$signature" | manual_factors
expect_rc "the solve kernel has no manual factor parameters" "$?" 1

trmm="$L/device/cublas_trmm.cu"
for entry in trmm_separate_kernel trmm_in_place_kernel; do
	signature=$(kernel_signature "$trmm" "$entry")
	printf '%s\n' "$signature" | tr '\n' ' ' | grep -Eq \
	    "^${entry}[[:space:]]*[(][[:space:]]*struct cb_trmm_job job[[:space:]]*,[[:space:]]*struct cb_matrix_add_scalar factor[[:space:]]*[)][[:space:]]*$"
	expect_rc "$entry takes a job and one factor" "$?" 0
done
awk '
/void[[:space:]]+[*][[:space:]]*args[[:space:]]*\[[[:space:]]*\]/ {
	in_args = 1
	count++
}
in_args {
	gsub(/[[:space:]]/, "")
	args = args $0
}
in_args && /;/ { in_args = 0 }
END { exit !(count == 1 && args == "void*args[]={&launch,&factor};") }
' "$trmm"
expect_rc "the TRMM launcher passes a job and one factor" "$?" 0

printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
