#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# llama_native_testboot_test.sh - the llama-native testboot payload and the script
# that registers it:
#   tests/llama-native-testboot/llama-native/{payload.conf,run.sh,prefetch.sh}
#   tests/llama-native-testboot/install-payload.sh
# Nothing here touches the installed kit, a boot environment, a kernel module or
# the GPU: the payload's hooks run against a fake clone, a fake root and stub
# commands, and the kit's own registry code only reads the payload.
#
# Run: sh tests/llama_native_testboot_test.sh
# Env: TMPDIR (scratch; default <repo>/tmp).

# No -e: a check that fails has to be counted and reported, not abort the run.
set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REAL_REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=${TESTBOOT_TOOLS:-/usr/local/libexec/testboot/tools}
KITTOP=$(CDPATH= cd -- "$KIT/.." && pwd)
KIT_PAYLOADS=/usr/local/libexec/testboot/payloads
PDIR=${LLAMA_TESTBOOT_PAYLOAD:-$REAL_REPO/tests/llama-native-testboot/llama-native}
INSTALLER=${LLAMA_TESTBOOT_INSTALLER:-$REAL_REPO/tests/llama-native-testboot/install-payload.sh}
SCRATCH=${TMPDIR:-$REAL_REPO/tmp}
mkdir -p "$SCRATCH"
W=$(mktemp -d "$SCRATCH/llama-native-testboot-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed\n' "$PASS" "$FAIL"
	# The status is the number of failed checks, however many there are.
	exit "$FAIL"
}
snap() { find "$1" -print 2> /dev/null | sort; }

# ---- the payload, under the kit's own validator ----------------------------
for f in payload.conf run.sh prefetch.sh; do
	if [ -f "$PDIR/$f" ]; then ok "llama-native/$f exists"; else bad "llama-native/$f exists"; fi
done

RV_RC=0
rv() { # rv DIR: the kit's reg_valid on DIR; the message lands in $W/reg.err
	RV_RC=0
	sh -c '
		TB_ROOT=$1; export TB_ROOT
		. "$2/lib/valid.sh" || exit 97
		. "$2/lib/registry.sh" || exit 97
		reg_valid "$3"
	' sh "$KITTOP" "$KIT" "$1" > "$W/reg.out" 2> "$W/reg.err" || RV_RC=$?
}
rv "$PDIR"
expect_rc "the kit's validator accepts the payload" "$RV_RC" 0

mutate() { # mutate TAG SED [RUNSH]: a copy of the payload with payload.conf changed by SED
	_d=$W/mut/$1/llama-native
	mkdir -p "$_d"
	cp "$PDIR/payload.conf" "$_d/payload.conf" 2> /dev/null || return 1
	cp "$PDIR/run.sh" "$_d/run.sh" 2> /dev/null || return 1
	cp "$PDIR/prefetch.sh" "$_d/prefetch.sh" 2> /dev/null || return 1
	if [ -n "${3:-}" ]; then printf '%s\n' "$3" > "$_d/run.sh"; fi
	sed "$2" "$_d/payload.conf" > "$_d/payload.conf.new" || return 1
	mv "$_d/payload.conf.new" "$_d/payload.conf"
}
rejected() { # rejected DIR NAME TEXT: the validator refused DIR and said TEXT
	if [ ! -f "$1/payload.conf" ]; then
		bad "$2 (there is no payload to change)"
	elif [ "$RV_RC" -eq 1 ] && grep -F -q -- "$3" "$W/reg.err"; then
		ok "$2"
	else
		bad "$2 (rc=$RV_RC: $(head -1 "$W/reg.err"))"
	fi
}
mutate name 's/^name llama-native/name other/'
rv "$W/mut/name/llama-native"
rejected "$W/mut/name/llama-native" "a payload whose name is not its directory is refused" "not the directory name"
mutate deadman 's/^deadman .*/deadman 4/'
rv "$W/mut/deadman/llama-native"
rejected "$W/mut/deadman/llama-native" "a dead-man timer under five minutes is refused" "deadman"
mutate cap 's/^requires root/requires nosuch/'
rv "$W/mut/cap/llama-native"
rejected "$W/mut/cap/llama-native" "a requirement with no provider is refused" "no provider"
mutate writes '/^writes /d'
rv "$W/mut/writes/llama-native"
rejected "$W/mut/writes/llama-native" "a payload that declares no writes is refused" "declares no writes"
mutate absent 's|^absent-in-base .*|absent-in-base relative/path|'
rv "$W/mut/absent/llama-native"
rejected "$W/mut/absent/llama-native" "an absent-in-base path that is not absolute is refused" "not an absolute path"
mutate bename 's/^bename .*/bename llama-native-test-boot-environment-name-that-is-far-too-long/'
rv "$W/mut/bename/llama-native"
rejected "$W/mut/bename/llama-native" "a boot environment name over 40 characters is refused" "longer than 40"
mutate runsh 's/^name .*/name llama-native/' '# a run.sh without payload_steps'
rv "$W/mut/runsh/llama-native"
rejected "$W/mut/runsh/llama-native" "a run.sh without payload_steps() is refused" "does not define payload_steps"

# ---- what the payload declares ---------------------------------------------
pc() { awk -v k="$1" '$1 == k { $1 = ""; sub(/^ +/, ""); print }' "$PDIR/payload.conf" 2> /dev/null; }
pcs() { pc "$1" | wc -l | tr -d ' '; }
declares() { # declares NAME VALUE CHECKNAME
	if [ "$(pc "$1" | grep -F -x -c -- "$2")" = 1 ]; then ok "$3"; else bad "$3 (got: $(pc "$1" | tr '\n' '|'))"; fi
}
declares name llama-native "payload.conf names the payload llama-native"
declares bename llama-native-test "its boot environment is llama-native-test"
declares requires "pci 10de:2d04" "it requires the GB206 by vendor and device id"
declares requires root "it requires root"
declares refuse-loaded nvidia "it refuses to start while nvidia is loaded"
declares keep-out-service linux "it keeps the Linuxulator service out of the boot"
declares keep-out-service box64 "it keeps box64 out of the boot"
declares absent-in-base /var/db/llama-native-testboot "its marker directory must be absent from the base"
declares cycles 0 "it runs one cycle"
if [ "$(pcs writes)" = 1 ] && [ "$(pc writes)" = /var/db/llama-native-testboot/ ]; then
	ok "it declares exactly one write prefix, its own marker directory"
else
	bad "it declares exactly one write prefix, its own marker directory ($(pc writes | tr '\n' '|'))"
fi
_d=$(pc deadman)
case $_d in
'' | *[!0-9]*) bad "its dead-man timer is a number of minutes ($_d)" ;;
*) if [ "$_d" -ge 5 ] && [ "$_d" -le 240 ]; then
	ok "its dead-man timer is inside the kit's range ($_d minutes)"
else
	bad "its dead-man timer is inside the kit's range ($_d)"
fi ;;
esac
for k in untouched-pci untouched-module keep-out-module; do
	if [ -f "$PDIR/payload.conf" ] && [ "$(pcs $k)" = 0 ]; then
		ok "it does not declare $k (the kit loads the module and drives the card)"
	else
		bad "it does not declare $k (the kit loads the module and drives the card)"
	fi
done
for o in models only cuda_build vulkan_build module cudalib nvrm_library ptx_compiler; do
	if grep -q "^# -D $o=" "$PDIR/payload.conf" 2> /dev/null; then
		ok "payload.conf documents -D $o"
	else
		bad "payload.conf documents -D $o"
	fi
done

# ---- stubs for the boot side ----------------------------------------------
mkdir -p "$W/stub" "$W/cwd" "$W/models" "$W/build/cuda/bin" "$W/build/vulkan/bin" \
    "$W/sdk/lib64" "$W/sdk/lib" "$W/sdk/libexec" "$W/sdk/nocuda" \
    "$W/untrusted" "$W/empty-models" "$W/ko-empty" "$W/ko-dir" "$W/outside"
: > "$W/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf"
: > "$W/models/llama-2-7b.Q4_0.gguf"
: > "$W/sdk/lib64/libcuda.so.1"
: > "$W/sdk/lib64/libcudart-native.so.13"
: > "$W/sdk/lib/libnvrm.so.1"
: > "$W/sdk/libexec/nvptx-compile"
# the builds' programs are real native programs: precheck asks the runners' own helper about them
cp /usr/bin/env "$W/build/cuda/bin/llama-bench"
cp /usr/bin/env "$W/build/vulkan/bin/llama-bench"
# a backend library has to be a shared object, and precheck checks what the runners will check
cp /lib/libc.so.7 "$W/build/cuda/bin/libggml-cuda.so"
cp /lib/libc.so.7 "$W/build/vulkan/bin/libggml-vulkan.so"
printf 'an nvidia.ko built for this kernel\n' > "$W/ko-file"
printf 'an nvidia.ko built for this kernel\n' > "$W/ko-dir/nvidia.ko"
chmod 777 "$W/untrusted"
: > "$W/evil.ko"
printf 'models=%s\nonly=3b\nmodel_name=evil\nmodel_file=%s\nmodule=staged\n' \
    "$W/evil-models" "$W/evil-models/evil.gguf" > "$W/evil.opts"
printf 'outside sentinel\n' > "$W/outside/sentinel"

chk() { # chk NAME CMD [ARG...]: the check passes when CMD returns 0
	_name=$1
	shift
	if "$@"; then ok "$_name"; else bad "$_name"; fi
}
is() { # is NAME GOT WANT
	if [ "$2" = "$3" ]; then ok "$1"; else bad "$1 (got '$2', want '$3')"; fi
}
none_of() { # none_of PATH...: none of the paths exists
	for _p in "$@"; do
		[ ! -e "$_p" ] || return 1
	done
	return 0
}
csnap() { # csnap DIR: the names and the contents of the files under DIR
	find "$1" -type f 2> /dev/null | sort | while IFS= read -r _f; do
		printf '%s %s\n' "$_f" "$(cat "$_f" 2> /dev/null | cksum)"
	done
}

cat > "$W/stub/kldstat" <<'STUB'
#!/bin/sh
# stub kldstat: -q -n NAME asks whether NAME is loaded; STUB_LOADED lists what is;
# STUB_KLDSTAT_FAIL makes it fail, as it does when /dev/kld cannot be opened
if [ -n "${STUB_KLDSTAT_FAIL:-}" ]; then
	echo "kldstat: cannot open /dev/kld: Permission denied" >&2
	exit 1
fi
case " $* " in
*" -q "*)
	for a in "$@"; do
		case $a in -q | -n) continue ;; esac
		for l in ${STUB_LOADED:-}; do [ "$a" = "$l" ] && exit 0; done
	done
	exit 1
	;;
esac
printf 'Id Refs Address            Size Name\n'
i=1
for l in ${STUB_LOADED:-}; do
	printf ' %d 1 0xffffffff00000000 0x1000 %s\n' "$i" "$l"
	i=$((i + 1))
done
STUB
cat > "$W/stub/kldload" <<'STUB'
#!/bin/sh
# stub kldload: records the call and whether the load had been announced as running before
# it, fails when STUB_KLDLOAD_FAIL is set, and creates the control node a working module
# would create
printf 'kldload %s\n' "$*" >> "$STUB_LOG"
if [ -f "${STEPS:-/nonexistent}" ] &&
    awk -F '\t' '$1 == "nvidia-load" && $2 == "running" { f = 1 } END { exit !f }' "$STEPS"; then
	printf 'announced yes\n' >> "$STUB_LOG"
else
	printf 'announced no\n' >> "$STUB_LOG"
fi
if [ -n "${STUB_KLDLOAD_FAIL:-}" ]; then
	echo "kldload: cannot load $1: Exec format error" >&2
	exit 1
fi
[ -z "${STUB_DEV:-}" ] || : > "$STUB_DEV"
exit 0
STUB
cat > "$W/stub/pciconf" <<'STUB'
#!/bin/sh
# stub pciconf: prints the fixture STUB_PCICONF names
cat "$STUB_PCICONF"
STUB
cat > "$W/stub/sysctl" <<'STUB'
#!/bin/sh
# stub sysctl: compat.linux.osrelease answers only when STUB_LINUX_SYSCTL is set;
# STUB_SYSCTL_FAIL makes every query fail, as it does when a name cannot be looked up
if [ -n "${STUB_SYSCTL_FAIL:-}" ]; then
	echo "sysctl: cannot read the name: Operation not permitted" >&2
	exit 1
fi
case " $* " in
*compat.linux.osrelease*)
	if [ -n "${STUB_LINUX_SYSCTL:-}" ]; then echo "$STUB_LINUX_SYSCTL"; exit 0; fi
	echo "sysctl: unknown oid 'compat.linux.osrelease'" >&2
	exit 1
	;;
esac
echo 128
STUB
cat > "$W/stub/pkg" <<'STUB'
#!/bin/sh
# stub pkg: records the call, fails when STUB_PKG_FAIL is set, and removes the Linux
# base of the root it was given when STUB_PKG_REMOVES is set
printf 'pkg %s\n' "$*" >> "$STUB_LOG"
if [ -n "${STUB_PKG_FAIL:-}" ]; then
	echo "pkg: package linux_base-rl9 is not installed" >&2
	exit 1
fi
mnt=
prev=
for a in "$@"; do
	[ "$prev" = -r ] && mnt=$a
	prev=$a
done
[ -z "${STUB_PKG_REMOVES:-}" ] || [ -z "$mnt" ] || rm -rf "$mnt/compat/linux"
exit 0
STUB
chmod +x "$W/stub"/*

# pciconf -lv as this host prints it: the GB206, the AMD card beside it and the GB206's
# audio function, which shares the vendor id
cat > "$W/pci-with" <<'PCI'
hostb1@pci13:0:0:0:	class=0x060000 rev=0x00 hdr=0x00 vendor=0x1def device=0xe100 subvendor=0x0000 subdevice=0x0000
    vendor     = 'Ampere Computing, LLC'
    device     = 'Altra PCI Express Root Complex A'
    class      = bridge
vgapci0@pci12:3:0:0:	class=0x030000 rev=0xcf hdr=0x00 vendor=0x1002 device=0x7480 subvendor=0x1849 subdevice=0x5313
    vendor     = 'Advanced Micro Devices, Inc. [AMD/ATI]'
    device     = 'Navi 33 [Radeon RX 7600/7600 XT/7600M XT/7700S / PRO W7600]'
    class      = display
vgapci1@pci13:1:0:0:	class=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351
    vendor     = 'NVIDIA Corporation'
    device     = 'GB206 [GeForce RTX 5060 Ti]'
    class      = display
none1@pci13:1:0:1:	class=0x040300 rev=0xa1 hdr=0x00 vendor=0x10de device=0x22eb subvendor=0x10de subdevice=0x0000
    vendor     = 'NVIDIA Corporation'
    device     = 'GB206 High Definition Audio Controller'
    class      = multimedia
PCI
grep -v -e 'device=0x2d04' -e 'GB206 \[GeForce' -e "vendor     = 'NVIDIA Corporation'" "$W/pci-with" |
    grep -v -e "device     = 'GB206 High" > "$W/pci-without"

cat > "$W/stub-bench-report.sh" <<'STUB'
#!/bin/sh
# stub bench-report: records how the kit called it and leaves the JSON the kit reads back
printf 'bench %s cwd=%s LL=%s MODELS=%s ONLY=%s LIBDIR=%s NVRM=%s PTX=%s\n' \
    "$1" "$PWD" "${LL:-<unset>}" "${MODELS:-<unset>}" "${ONLY:-<unset>}" \
    "${CUDA_NATIVE_LIBDIR:-<unset>}" "${CUDA_NATIVE_NVRM_LIBRARY:-<unset>}" \
    "${CUDA_NATIVE_PTX_COMPILER:-<unset>}" >> "$STUB_LOG"
if [ -n "${STUB_BENCH_FAIL:-}" ]; then
	echo "llama-bench: error: failed to load model" >&2
	exit 1
fi
case $1 in
cuda-native) ts=${STUB_TS_CUDA:-12.5} ;;
*) ts=${STUB_TS_VULKAN:-7.25} ;;
esac
if [ -n "${STUB_NO_TS:-}" ]; then
	printf '[{"model":"m","n_gen":128}]\n' > "$2/$1-${STUB_MODEL_NAME}.json"
elif [ -n "${STUB_TWO_RESULTS:-}" ]; then
	# two results on one line, with the spacing llama-bench's own output can have
	printf '[{"avg_ts": %s },{"avg_ts": 99 }]\n' "$ts" > "$2/$1-${STUB_MODEL_NAME}.json"
else
	printf '[{"model":"m","n_gen":128,"avg_ts":%s}]\n' "$ts" > "$2/$1-${STUB_MODEL_NAME}.json"
fi
exit 0
STUB

mk_root() { # mk_root [with-linux-base]: a boot the stage hook switched over; a test changes what it must not have
	rm -rf "$W/root"
	mkdir -p "$W/root/etc/rc.conf.d" "$W/root/dev" "$W/root/var/db" "$W/root/compat"
	printf 'hostname="boot"\n' > "$W/root/etc/rc.conf"
	printf 'linux_enable="NO"\n' > "$W/root/etc/rc.conf.d/linux"
	printf 'box64_enable="NO"\n' > "$W/root/etc/rc.conf.d/box64"
	if [ "${1:-}" = with-linux-base ]; then
		mkdir -p "$W/root/compat/linux/usr/lib"
		: > "$W/root/compat/linux/usr/lib/libc.so.6"
	fi
}
mk_data() { # mk_data: the data directory a prefetch stages, with the stub bench-report in place of the real one
	rm -rf "$W/data"
	mkdir -p "$W/data/models" "$W/data/build/cuda" "$W/data/build/vulkan" "$W/data/lib/cuda" \
	    "$W/data/lib/nvrm" "$W/data/libexec" "$W/data/module" "$W/data/scripts/lib"
	cp "$W/stub-bench-report.sh" "$W/data/scripts/bench-report.sh"
	cp "$REAL_REPO/scripts/run-cuda-native-llama.sh" "$REAL_REPO/scripts/run-vulkan-native-llama.sh" "$W/data/scripts/"
	cp "$REAL_REPO/scripts/lib/native-runner.sh" "$W/data/scripts/lib/"
	: > "$W/data/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf"
	: > "$W/data/build/cuda/llama-bench"
	cp /lib/libc.so.7 "$W/data/build/cuda/libggml-cuda.so"
	: > "$W/data/build/vulkan/llama-bench"
	cp /lib/libc.so.7 "$W/data/build/vulkan/libggml-vulkan.so"
	: > "$W/data/lib/cuda/libcuda.so.1"
	: > "$W/data/lib/cuda/libcudart-native.so.13"
	: > "$W/data/lib/nvrm/libnvrm.so.1"
	: > "$W/data/libexec/nvptx-compile"
	printf 'an nvidia.ko built for this kernel\n' > "$W/data/module/nvidia.ko"
	printf 'pkg -r delete -f -y linux_base-rl9\n' > "$W/data/linux-base.txt"
}
mk_opts() { # mk_opts [KEY=VALUE...]: the opts a prefetch wrote, with the given lines replaced
	{
		printf 'models=models\n'
		printf 'only=3b\n'
		printf 'model_name=Llama-3.2-3B-Instruct-Q4_K_M\n'
		printf 'model_file=models/Llama-3.2-3B-Instruct-Q4_K_M.gguf\n'
		printf 'model_why=\n'
		printf 'cuda_build=build/cuda\n'
		printf 'cuda_build_why=\n'
		printf 'vulkan_build=build/vulkan\n'
		printf 'vulkan_build_why=\n'
		printf 'cudalib=lib/cuda\n'
		printf 'cudalib_why=\n'
		printf 'nvrm_library=lib/nvrm/libnvrm.so.1\n'
		printf 'nvrm_library_why=\n'
		printf 'ptx_compiler=libexec/nvptx-compile\n'
		printf 'ptx_compiler_why=\n'
		printf 'module=staged\n'
		printf 'module_sha256=%s\n' "$(sha256 -q "$W/data/module/nvidia.ko")"
		printf 'module_why=\n'
	} > "$W/data/opts"
	for _kv in "$@"; do
		_k=${_kv%%=*}
		grep -v "^$_k=" "$W/data/opts" > "$W/data/opts.new" || :
		mv "$W/data/opts.new" "$W/data/opts"
		printf '%s\n' "$_kv" >> "$W/data/opts"
	done
}
RUN_RC=0
run_payload() { # run_payload [ENV=VALUE...]: the recorder's view of a boot, with stub commands
	rm -rf "$W/out"
	mkdir -p "$W/out"
	: > "$W/steps.tsv"
	: > "$W/steps.rc"
	: > "$W/stub.log"
	env PATH="$W/stub:/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin" \
	    OUT="$W/out" DATA="${RUN_DATA:-$W/data}" PAYLOAD="$PDIR" TB_ROOTFS="${RUN_ROOT:-$W/root}" \
	    STEPS="$W/steps.tsv" STEPS_RC="$W/steps.rc" STUB_LOG="$W/stub.log" CWD0="$W/cwd" \
	    STUB_PCICONF="$W/pci-with" STUB_DEV="${RUN_DEV:-$W/root/dev/nvidiactl}" \
	    STUB_MODEL_NAME=Llama-3.2-3B-Instruct-Q4_K_M \
	    "$@" \
	    sh -c '
		cd "$CWD0" || exit 91
		step() { printf "%s\t%s\t%s\n" "$1" "$2" "$3" >> "$STEPS"; }
		running() { step "$1" running "$2"; }
		kld_id() { echo 42; }
		conf() { :; }
		confs() { :; }
		as_owner() { "$@"; }
		. "$PAYLOAD/run.sh" || exit 90
		payload_steps
		printf "%s\n" "$?" > "$STEPS_RC"
		payload_record
	' > "$W/run.out" 2> "$W/run.err"
	RUN_RC=$?
}

# ---- reading what the payload recorded -------------------------------------
st() { awk -F '\t' -v n="$1" '$1 == n { s = $2 } END { print s }' "$W/steps.tsv" 2> /dev/null; }
sd() { awk -F '\t' -v n="$1" '$1 == n { s = $3 } END { print s }' "$W/steps.tsv" 2> /dev/null; }
rows() { awk -F '\t' -v n="$1" '$1 == n { c++ } END { print c + 0 }' "$W/steps.tsv" 2> /dev/null; }
row_is() { # row_is NAME STATUS CHECKNAME: the last row NAME has status STATUS
	if [ "$(st "$1")" = "$2" ]; then ok "$3"; else bad "$3 (got '$(st "$1")': $(sd "$1"))"; fi
}
detail_has() { # detail_has NAME TEXT CHECKNAME
	if [ "$(st "$1")" != "" ] && printf '%s' "$(sd "$1")" | grep -F -q -- "$2"; then
		ok "$3"
	else
		bad "$3 (row $1 is '$(st "$1")': $(sd "$1"))"
	fi
}
detail_hasnt() { # detail_hasnt NAME TEXT CHECKNAME
	if [ "$(st "$1")" != "" ] && ! printf '%s' "$(sd "$1")" | grep -F -q -- "$2"; then
		ok "$3"
	else
		bad "$3 (row $1 is '$(st "$1")': $(sd "$1"))"
	fi
}
ran() { # ran CHECKNAME: the payload ran its steps and recorded rows
	if [ "$RUN_RC" -eq 0 ] && [ -s "$W/steps.tsv" ]; then ok "$1"; else bad "$1 (rc=$RUN_RC: $(head -2 "$W/run.err" | tr '\n' ' '))"; fi
}

# ---- run.sh: a boot in which everything is in place ------------------------
mk_root
mk_data
mk_opts
# the host's own copies go away for the run: everything the boot reads has to be in the kit
mv "$W/models" "$W/models.away"
mv "$W/build" "$W/build.away"
mv "$W/sdk" "$W/sdk.away"
snap "$W/root" > "$W/root.before"
snap "$W/cwd" > "$W/cwd.before"
run_payload
snap "$W/root" > "$W/root.after"
snap "$W/cwd" > "$W/cwd.after"
mv "$W/models.away" "$W/models"
mv "$W/build.away" "$W/build"
mv "$W/sdk.away" "$W/sdk"
grep -F -x -v -f "$W/root.before" "$W/root.after" > "$W/root.added" || :
grep -F -x -v -f "$W/cwd.before" "$W/cwd.after" > "$W/cwd.added" || :
ran "the payload runs its steps with everything in the kit and the host's own copies gone"
row_is host info "it records the host"
row_is no-linux-module pass "no Linux kernel module is loaded"
row_is no-linux-sysctl pass "the Linuxulator's sysctl does not answer"
row_is no-linux-base pass "there is no Linux base in the boot"
row_is no-linux-rc pass "the two services are switched off in every rc file"
row_is device pass "the GB206 is found"
detail_has device "GB206 [GeForce RTX 5060 Ti]" "the device row names the card"
detail_has device "vgapci1@pci13:1:0:0" "the device row records where it sits"
row_is nvidia-load pass "the native module is loaded"
detail_has nvidia-load "/dev/nvidiactl" "the module row records its control node"
if [ "$(rows nvidia-load)" = 2 ] && [ "$(awk -F '\t' '$1 == "nvidia-load" { print $2 }' "$W/steps.tsv" | head -1)" = running ]; then
	ok "the module load is announced as running before it happens"
else
	bad "the module load is announced as running before it happens ($(rows nvidia-load) rows)"
fi
if grep -q -x 'announced yes' "$W/stub.log"; then
	ok "the announcement was on record before kldload was called"
else
	bad "the announcement was on record before kldload was called ($(grep -c '^announced' "$W/stub.log") records)"
fi
row_is model pass "the model file is there"
detail_has model "Llama-3.2-3B-Instruct-Q4_K_M.gguf" "the model row names the file"
row_is cuda-native pass "the cuda-native run passes"
row_is vulkan-native pass "the vulkan-native run passes"
row_is comparison pass "the two runs are compared"
detail_has comparison "12.5" "the comparison reports the cuda-native rate"
detail_has comparison "7.25" "the comparison reports the vulkan-native rate"
if [ "$(grep -c '^kldload ' "$W/stub.log")" = 1 ] && grep -F -q -- "kldload $W/data/module/nvidia.ko" "$W/stub.log"; then
	ok "the module is loaded once, from the kit's own copy"
else
	bad "the module is loaded once, from the kit's own copy ($(grep -c '^kldload ' "$W/stub.log") calls)"
fi
if [ "$(grep -c '^bench ' "$W/stub.log")" = 2 ] &&
    grep -F -q -- "bench cuda-native cwd=$W/out/cuda-native LL=$W/data/build/cuda MODELS=$W/data/models ONLY=3b LIBDIR=$W/data/lib/cuda NVRM=$W/data/lib/nvrm/libnvrm.so.1 PTX=$W/data/libexec/nvptx-compile" "$W/stub.log" &&
    grep -F -q -- "bench vulkan-native cwd=$W/out/vulkan-native LL=$W/data/build/vulkan MODELS=$W/data/models ONLY=3b LIBDIR=<unset> NVRM=<unset> PTX=<unset>" "$W/stub.log"; then
	ok "each run gets its own build, the model directory and the tag from inside the kit, and only the cuda-native run gets our library paths"
else
	bad "each run gets its own build, the model directory and the tag from inside the kit, and only the cuda-native run gets our library paths ($(grep -c '^bench ' "$W/stub.log") runs)"
fi
# the control node in the fake root stands in for the devfs node the module brings up; a real
# boot's ledger never sees it, because devfs is not the boot environment's dataset
if [ "$(tr '\n' ' ' < "$W/root.added")" = "$W/root/dev/nvidiactl $W/root/var/db/llama-native-testboot $W/root/var/db/llama-native-testboot/ran " ]; then
	ok "the boot side writes only its marker, under the prefix it declared, and the control node the module brings up"
else
	bad "the boot side writes only its marker, under the prefix it declared, and the control node the module brings up ($(tr '\n' ' ' < "$W/root.added"))"
fi
if [ "$RUN_RC" -eq 0 ] && [ ! -s "$W/cwd.added" ]; then
	ok "the kit writes nothing into the directory it was started in"
else
	bad "the kit writes nothing into the directory it was started in ($(tr '\n' ' ' < "$W/cwd.added"))"
fi

# ---- run.sh: the kit's own opts and module are the only ones ---------------
mk_root
mk_data
mk_opts
run_payload LLAMA_OPT="$W/evil.opts" LLAMA_KO="$W/evil.ko"
row_is model pass "an opts file named in the environment does not change the model row"
detail_has model "$W/data/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf" "the model row still names the kit's own copy"
if grep -F -q -- "kldload $W/data/module/nvidia.ko" "$W/stub.log" && ! grep -q 'evil' "$W/stub.log"; then
	ok "a module named in the environment is not loaded"
else
	bad "a module named in the environment is not loaded ($(grep '^kldload ' "$W/stub.log" | tr '\n' ' '))"
fi

# ---- run.sh: a boot in which something is missing --------------------------
mk_root
mk_data
mk_opts module=none module_sha256= \
    module_why="none was named: pass -D module=PATH (the module file, or a directory that holds it)"
snap "$W/root" > "$W/root.before"
run_payload
snap "$W/root" > "$W/root.after"
grep -F -x -v -f "$W/root.before" "$W/root.after" > "$W/root.added" || :
ran "the payload still runs its steps when no module was staged"
if [ "$(tr '\n' ' ' < "$W/root.added")" = "$W/root/var/db/llama-native-testboot $W/root/var/db/llama-native-testboot/ran " ]; then
	ok "with no module loaded the boot side writes nothing but its marker, under the prefix it declared"
else
	bad "with no module loaded the boot side writes nothing but its marker, under the prefix it declared ($(tr '\n' ' ' < "$W/root.added"))"
fi
row_is nvidia-load fail "a kit without a module records a failed module row"
detail_has nvidia-load "-D module=" "the failed module row says how to stage one"
if [ "$RUN_RC" -eq 0 ] && ! grep -q '^kldload ' "$W/stub.log"; then
	ok "nothing is loaded when no module was staged"
else
	bad "nothing is loaded when no module was staged"
fi
row_is cuda-native pass "the runs are still attempted without a module"

mk_root
mk_data
mk_opts module=none module_sha256= \
    module_why="-D module=/x/ko is neither a file nor a directory that holds nvidia.ko"
run_payload
row_is nvidia-load fail "a module that was named but could not be staged records a failed row"
detail_has nvidia-load "neither a file nor a directory" "that row carries what the kit recorded"

mk_root
mk_data
mk_opts
rm -f "$W/data/module/nvidia.ko"
run_payload
row_is nvidia-load fail "a module the kit does not hold records a failed row"
detail_has nvidia-load "is not in the kit" "that row says where it looked"

mk_root
mk_data
mk_opts
run_payload STUB_KLDLOAD_FAIL=1
row_is nvidia-load fail "a module that will not load records a failed row"
detail_has nvidia-load "Exec format error" "the failed module row carries what kldload said"

mk_root
mk_data
mk_opts
run_payload STUB_DEV=
row_is nvidia-load fail "a module that brings up no control node records a failed row"
detail_has nvidia-load "/dev/nvidiactl" "that row names the node it looked for"

mk_root
mk_data
mk_opts
run_payload STUB_LOADED="linux64 linux_common"
row_is no-linux-module fail "a loaded Linux kernel module records a failed row"
detail_has no-linux-module "linux64" "that row names the modules it found"

mk_root
mk_data
mk_opts
run_payload STUB_KLDSTAT_FAIL=1
row_is no-linux-module fail "a kldstat that cannot list the modules records a failed row"
detail_has no-linux-module "kldstat" "that row says which command could not answer"

mk_root
mk_data
mk_opts
run_payload STUB_LINUX_SYSCTL=5.10
row_is no-linux-sysctl fail "a Linuxulator sysctl that answers records a failed row"

mk_root
mk_data
mk_opts
run_payload STUB_SYSCTL_FAIL=1
row_is host fail "a sysctl that cannot say what the system is records a failed host row"
row_is no-linux-sysctl fail "a sysctl that cannot be read records a failed row"
detail_has no-linux-sysctl "sysctl" "that row says which command could not answer"

mk_root with-linux-base
mk_data
mk_opts
run_payload
row_is no-linux-base fail "a Linux base in the boot records a failed row"

# ---- run.sh: the services the boot must have switched off -----------------
mk_root
mk_data
mk_opts
printf 'linux_enable="YES"\n' > "$W/root/etc/rc.conf.d/linux"
run_payload
row_is no-linux-rc fail "a service left enabled records a failed row"
detail_has no-linux-rc "YES" "that row shows the setting it found"
detail_has no-linux-rc "rc.conf.d/linux" "that row names the file it read"

mk_root
mk_data
mk_opts
printf 'box64_enable=YES\n' >> "$W/root/etc/rc.conf"
run_payload
row_is no-linux-rc fail "a service enabled in the main rc.conf records a failed row, although a later file says NO"
detail_has no-linux-rc "rc.conf:" "that row names the main rc.conf"

mk_root
mk_data
mk_opts
printf ': ${linux_enable:="YES"}\n' > "$W/root/etc/rc.conf.local"
run_payload
row_is no-linux-rc fail "a line that sets the service in a way the row cannot read as NO records a failed row"
detail_has no-linux-rc "rc.conf.local" "that row names the file"

mk_root
mk_data
mk_opts
rm -f "$W/root/etc/rc.conf.d/box64"
run_payload
row_is no-linux-rc fail "a service nothing assigns records a failed row"
detail_has no-linux-rc "box64_enable" "that row names the service"

mk_root
mk_data
mk_opts
printf 'linux_enable=NO   # off\n' > "$W/root/etc/rc.conf.d/linux"
printf '  box64_enable="NO"\n' >> "$W/root/etc/rc.conf"
run_payload
row_is no-linux-rc pass "an unquoted NO with a comment, and an indented one, are read as NO"

# ---- run.sh: the device, the model and the builds -------------------------
mk_root
mk_data
mk_opts
run_payload STUB_PCICONF="$W/pci-without"
row_is device fail "a machine without the GB206 records a failed device row"

mk_root
mk_data
mk_opts model_file= \
    model_why="the model directory /x/models holds no Llama-3.2-3B-Instruct-Q4_K_M.gguf (the default is <repo>/work/models; pass -D models=DIR)"
run_payload
row_is model fail "a model the kit could not stage records a failed row"
detail_has model "Llama-3.2-3B-Instruct-Q4_K_M.gguf" "that row says which model was looked for"
detail_has model "-D models=DIR" "that row says how to name the directory"

mk_root
mk_data
mk_opts model_file=models/no-such-model.gguf
run_payload
row_is model fail "a model file the kit does not hold records a failed row"
detail_has model "no-such-model.gguf" "that row names the file it looked for"
row_is cuda-native pass "the runs are still attempted without a model"

mk_root
mk_data
mk_opts cuda_build= cuda_build_why="none was named: pass -D cuda_build=DIR"
run_payload
row_is cuda-native fail "no native CUDA build in the kit records a failed row"
detail_has cuda-native "-D cuda_build=DIR" "that row says how to name one"
row_is vulkan-native pass "the other run still happens"

mk_root
mk_data
mk_opts cuda_build=build/no-such-build
run_payload
row_is cuda-native fail "a build directory the kit does not hold records a failed row"
detail_has cuda-native "build/no-such-build" "that row names the directory"

# ---- run.sh: an input that was named and did not reach the kit ---------------
for lost in cudalib nvrm_library ptx_compiler; do
	mk_root
	mk_data
	mk_opts "$lost=" "${lost}_why=-D $lost=/no/such/input is not there"
	run_payload
	row_is cuda-native fail "a $lost that was named and not staged fails the cuda-native row"
	detail_has cuda-native "$lost" "that row names the input that was lost"
	detail_has cuda-native "/no/such/input" "that row says what was asked for"
	if ! grep -F -q -- "bench cuda-native" "$W/stub.log"; then
		ok "the benchmark of cuda-native did not run with the $lost lost"
	else
		bad "the benchmark of cuda-native did not run with the $lost lost"
	fi
	row_is vulkan-native pass "the other run still happens with the $lost lost"
done
mk_root
mk_data
mk_opts cudalib= "cudalib_why=none was named: pass -D cudalib=DIR"
run_payload
row_is cuda-native pass "an input that was never named leaves the run to the search of the runner"
detail_has cuda-native "cudalib" "that row says which input the host search supplies"

# an input that reaches out of the kit is not an input of the kit: by "..", and by a link
mkdir -p "$W/host-lib"; : > "$W/host-lib/libcuda.so"
for how in dotdot link; do
	mk_root
	mk_data
	rm -f "$W/data/lib/escape"
	case $how in
	dotdot) _esc=../host-lib ;;
	link) ln -s "$W/host-lib" "$W/data/lib/escape"; _esc=lib/escape ;;
	esac
	mk_opts "cudalib=$_esc"
	run_payload
	row_is cuda-native fail "a cudalib that reaches out of the kit ($how) fails the cuda-native row"
	detail_has cuda-native "outside the kit" "that row says the input is outside the kit ($how)"
	if ! grep -F -q -- "bench cuda-native" "$W/stub.log"; then
		ok "the benchmark of cuda-native did not run with a cudalib outside the kit ($how)"
	else
		bad "the benchmark of cuda-native did not run with a cudalib outside the kit ($how)"
	fi
done
# what prefetch said about an input is kept in the branch where the input is named and not in the kit
mk_root
mk_data
mk_opts "cudalib=lib/absent" "cudalib_why=copy failed: no space left"
run_payload
row_is cuda-native fail "a named cudalib that is not in the kit fails the cuda-native row"
detail_has cuda-native "no space left" "that row keeps the reason prefetch gave"
detail_has cuda-native "is not in the kit" "that row says the input is not in the kit"

# a named directory is judged by what it holds: a link in it that leaves the kit, a mount inside it
mk_root
mk_data
mkdir -p "$W/data/lib/cuda"
rm -f "$W/data/lib/cuda/libcuda.so.1"
ln -s "$W/host-lib/libcuda.so" "$W/data/lib/cuda/libcuda.so.1"
mk_opts "cudalib=lib/cuda"
run_payload
row_is cuda-native fail "a cudalib directory that holds a link out of the kit fails the cuda-native row"
detail_has cuda-native "libcuda.so.1" "that row names the link"
rm -f "$W/data/lib/cuda/libcuda.so.1"
: > "$W/data/lib/cuda/libcuda.so.1"
cat > "$W/stub/stat" <<'STUB'
#!/bin/sh
# a stat that reports another device for the path in STUB_STAT_OTHER_DEV, the real one for the rest
case "$*" in
*"-f %d"*)
	for _p in "$@"; do :; done
	case $_p in "${STUB_STAT_OTHER_DEV:-/nonexistent}"*) echo 99; exit 0 ;; esac
	;;
esac
exec /usr/bin/stat "$@"
STUB
chmod 755 "$W/stub/stat"
mkdir -p "$W/data/lib/cuda/nested"
mk_opts "cudalib=lib/cuda"
run_payload STUB_STAT_OTHER_DEV="$W/data/lib/cuda/nested"
row_is cuda-native fail "a cudalib directory that holds a mount fails the cuda-native row"
detail_has cuda-native "nested" "that row names the mount"
rm -f "$W/stub/stat"
# an options file that cannot be read is not "nothing was named"
mk_root
mk_data
mk_opts
chmod 000 "$W/data/opts"
run_payload
chmod 644 "$W/data/opts"
row_is cuda-native fail "an options file that cannot be read fails the cuda-native row"
detail_has cuda-native "cannot be read" "that row says the options cannot be read"

# ---- run.sh: what the benchmark left behind -------------------------------
mk_root
mk_data
mk_opts
run_payload STUB_BENCH_FAIL=1
row_is cuda-native fail "a run that fails records a failed row"
detail_has cuda-native "failed to load model" "that row carries what the run said"
row_is comparison fail "the comparison records that there is nothing to compare"
if [ "$(cat "$W/steps.rc" 2> /dev/null)" = 0 ]; then
	ok "payload_steps still returns 0 when a row failed (the recorder's run stage would otherwise fail)"
else
	bad "payload_steps still returns 0 when a row failed (the recorder's run stage would otherwise fail)"
fi

mk_root
mk_data
mk_opts
run_payload STUB_TWO_RESULTS=1
row_is cuda-native pass "a result with two entries still passes"
detail_has cuda-native "12.5" "the row reports the first result's rate"
detail_hasnt cuda-native "99" "the row does not report the second result's rate"
detail_has comparison "12.5" "the comparison uses the first result"
detail_hasnt comparison "99" "the comparison does not use the second result"

mk_root
mk_data
mk_opts
run_payload STUB_NO_TS=1
row_is cuda-native fail "a result without avg_ts records a failed row"
detail_has cuda-native "avg_ts" "that row says what it could not read"
row_is comparison fail "the comparison records that there is nothing to compare"

# ---- run.sh: what it must never do -----------------------------------------
for word in kldunload reboot shutdown halt poweroff bectl zpool zfs gpart efibootmgr mount umount pkg service sysrc; do
	if [ -f "$PDIR/run.sh" ] && ! grep -v '^[[:space:]]*#' "$PDIR/run.sh" | grep -q -w -e "$word"; then
		ok "run.sh never calls $word"
	else
		bad "run.sh never calls $word"
	fi
done
if [ -f "$PDIR/run.sh" ] && grep -q '^payload_steps()' "$PDIR/run.sh" &&
    grep -q '^payload_record()' "$PDIR/run.sh" && ! grep -q '^set -' "$PDIR/run.sh"; then
	ok "run.sh defines payload_steps() and payload_record() and sets no shell option of its own"
else
	bad "run.sh defines payload_steps() and payload_record() and sets no shell option of its own"
fi
if [ -f "$PDIR/run.sh" ] && ! grep -q -e 'pci13' -e 'vgapci1' "$PDIR/run.sh" &&
    grep -q 'vendor=0x10de' "$PDIR/run.sh" && grep -q 'device=0x2d04' "$PDIR/run.sh"; then
	ok "run.sh finds the card by vendor and device id, never by slot"
else
	bad "run.sh finds the card by vendor and device id, never by slot"
fi
if [ -f "$PDIR/run.sh" ] && ! grep -q -e 'LLAMA_OPT' -e 'LLAMA_KO' "$PDIR/run.sh"; then
	ok "run.sh has no LLAMA_OPT or LLAMA_KO seam: the kit's own opts and module are the only ones it reads"
else
	bad "run.sh has no LLAMA_OPT or LLAMA_KO seam: the kit's own opts and module are the only ones it reads"
fi

# ---- prefetch.sh: check and prefetch --------------------------------------
mk_src() { # mk_src [MISSING...]: a checkout the kit can be armed with
	rm -rf "$W/src"
	mkdir -p "$W/src/scripts/lib"
	cp "$REAL_REPO/scripts/bench-report.sh" "$W/src/scripts/bench-report.sh" 2> /dev/null
	cp "$REAL_REPO/scripts/run-cuda-native-llama.sh" "$W/src/scripts/" 2> /dev/null
	cp "$REAL_REPO/scripts/run-vulkan-native-llama.sh" "$W/src/scripts/" 2> /dev/null
	cp "$REAL_REPO/scripts/lib/native-runner.sh" "$W/src/scripts/lib/" 2> /dev/null
	for _m in "$@"; do rm -f "$W/src/scripts/$_m"; done
}
PF_RC=0
pf() { # pf [KEY=VALUE...] SUBCMD [ARG...]: the payload's prefetch.sh, as the kit calls it
	_kv=
	while [ $# -gt 0 ]; do
		case $1 in
		*=*) _kv="$_kv $1"; shift ;;
		*) break ;;
		esac
	done
	(
		cd "${PF_CWD:-$W}" || exit 98
		env $_kv TB_SRC="$W/src" TB_TMP="$W/pre" \
		    LLAMA_PATH="${PF_PATH:-$W/stub:/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin}" \
		    STUB_LOG="$W/stub.log" sh "$PDIR/prefetch.sh" "$@"
	) > "$W/pf.out" 2> "$W/pf.err"
	PF_RC=$?
}
mk_pre() { # mk_pre: an empty data directory for a prefetch, as the kit makes it
	rm -rf "$W/pre"
	mkdir -p "$W/pre/data"
}
popt() { # popt NAME: the value of NAME in the prefetched opts
	sed -n "s/^$1=//p" "$W/pre/data/opts" 2> /dev/null
}
pre_only_data() { # pre_only_data: nothing but the data directory is left in the prefetch's scratch
	[ "$(find "$W/pre" -mindepth 1 -maxdepth 1 | sort | tr '\n' ' ')" = "$W/pre/data " ]
}
pre_nothing_written() { # pre_nothing_written: a refused prefetch left the data directory the kit made, and no scratch
	pre_only_data && [ -z "$(ls -A "$W/pre/data")" ]
}
ALL_OPTS="TB_OPT_models=$W/models TB_OPT_module=$W/ko-file TB_OPT_cuda_build=$W/build/cuda/bin TB_OPT_vulkan_build=$W/build/vulkan/bin TB_OPT_cudalib=$W/sdk/lib64 TB_OPT_nvrm_library=$W/sdk/lib/libnvrm.so.1 TB_OPT_ptx_compiler=$W/sdk/libexec/nvptx-compile"

mk_src
pf check
expect_rc "prefetch.sh check accepts a checkout that carries the scripts and their helper" "$PF_RC" 0
mk_src bench-report.sh
pf check
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "bench-report.sh" "$W/pf.err"; then
	ok "check refuses a checkout without scripts/bench-report.sh and names it"
else
	bad "check refuses a checkout without scripts/bench-report.sh and names it (rc=$PF_RC)"
fi
mk_src run-cuda-native-llama.sh
pf check
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "run-cuda-native-llama.sh" "$W/pf.err"; then
	ok "check refuses a checkout without the native CUDA runner and names it"
else
	bad "check refuses a checkout without the native CUDA runner and names it (rc=$PF_RC)"
fi
mk_src lib/native-runner.sh
pf check
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "native-runner.sh" "$W/pf.err"; then
	ok "check refuses a checkout without the helper the runners source and names it"
else
	bad "check refuses a checkout without the helper the runners source and names it (rc=$PF_RC)"
fi

mk_src
mk_pre
pf prefetch "$W/pre/data"
expect_rc "prefetch fills the data directory from the defaults" "$PF_RC" 0
for f in scripts/bench-report.sh scripts/run-cuda-native-llama.sh scripts/run-vulkan-native-llama.sh scripts/lib/native-runner.sh VERSION opts; do
	if [ -f "$W/pre/data/$f" ]; then ok "prefetch wrote $f"; else bad "prefetch wrote $f"; fi
done
if [ -x "$W/pre/data/scripts/bench-report.sh" ] && [ -x "$W/pre/data/scripts/run-cuda-native-llama.sh" ] &&
    [ -x "$W/pre/data/scripts/run-vulkan-native-llama.sh" ] && [ ! -x "$W/pre/data/scripts/lib/native-runner.sh" ]; then
	ok "the three scripts are executable and the helper they source is not"
else
	bad "the three scripts are executable and the helper they source is not"
fi
if sed -n 1p "$W/pre/data/VERSION" 2> /dev/null | grep -Eq '^[0-9]{4}\.[0-9]{2}\.[0-9]{2}$'; then
	ok "VERSION is date based"
else
	bad "VERSION is date based ($(sed -n 1p "$W/pre/data/VERSION" 2> /dev/null))"
fi
chk "the scripts in the kit are copies of the checkout's" cmp -s "$REAL_REPO/scripts/bench-report.sh" "$W/pre/data/scripts/bench-report.sh"
chk "the helper in the kit is a copy of the checkout's" cmp -s "$REAL_REPO/scripts/lib/native-runner.sh" "$W/pre/data/scripts/lib/native-runner.sh"
if [ "$(wc -l < "$W/pre/data/opts" | tr -d ' ')" = 18 ] && [ "$(sed 's/=.*//' "$W/pre/data/opts" | sort -u | wc -l | tr -d ' ')" = 18 ]; then
	ok "opts records each of the eighteen keys once"
else
	bad "opts records each of the eighteen keys once ($(sed 's/=.*//' "$W/pre/data/opts" 2> /dev/null | tr '\n' ' '))"
fi
is "the default tag is 3b" "$(popt only)" 3b
is "its model comes from bench-report's own table" "$(popt model_name)" Llama-3.2-3B-Instruct-Q4_K_M
is "the model directory is not recorded when the model is not in the kit" "$(popt models)$(popt model_file)" ""
chk "the model row says which directory was searched" grep -F -q -- "$W/src/work/models" "$W/pre/data/opts"
is "the module is not recorded as staged" "$(popt module)" none
is "a module that was not staged has no checksum" "$(popt module_sha256)" ""
for k in module cuda_build vulkan_build cudalib nvrm_library ptx_compiler; do
	if grep -q "^${k}_why=.*-D $k=" "$W/pre/data/opts" 2> /dev/null; then
		ok "the $k row says how to name one"
	else
		bad "the $k row says how to name one ($(popt "${k}_why"))"
	fi
done
chk "nothing is copied for what was not named" none_of "$W/pre/data/models" "$W/pre/data/module" "$W/pre/data/build" "$W/pre/data/lib"
chk "the scratch holds nothing but the data directory" pre_only_data

mk_pre
pf TB_OPT_only=7b $ALL_OPTS prefetch "$W/pre/data"
expect_rc "prefetch fills the data directory from named sources" "$PF_RC" 0
is "the named tag is recorded" "$(popt only)" 7b
is "its model name comes from bench-report's own table" "$(popt model_name)" llama-2-7b.Q4_0
is "its model file is recorded inside the kit" "$(popt model_file)" models/llama-2-7b.Q4_0.gguf
is "the model directory is recorded inside the kit" "$(popt models)" models
chk "the model file is copied" cmp -s "$W/models/llama-2-7b.Q4_0.gguf" "$W/pre/data/models/llama-2-7b.Q4_0.gguf"
is "the CUDA build is recorded inside the kit" "$(popt cuda_build)" build/cuda
is "the Vulkan build is recorded inside the kit" "$(popt vulkan_build)" build/vulkan
is "our CUDA libraries are recorded inside the kit" "$(popt cudalib)" lib/cuda
is "the NVRM library is recorded inside the kit" "$(popt nvrm_library)" lib/nvrm/libnvrm.so.1
is "the PTX compiler is recorded inside the kit" "$(popt ptx_compiler)" libexec/nvptx-compile
is "the module is recorded as staged" "$(popt module)" staged
is "the module's checksum is recorded" "$(popt module_sha256)" "$(sha256 -q "$W/ko-file")"
chk "the module is copied" cmp -s "$W/ko-file" "$W/pre/data/module/nvidia.ko"
chk "the CUDA build is copied" cmp -s "$W/build/cuda/bin/libggml-cuda.so" "$W/pre/data/build/cuda/libggml-cuda.so"
chk "the CUDA build's program is copied" test -f "$W/pre/data/build/cuda/llama-bench"
chk "the Vulkan build is copied" cmp -s "$W/build/vulkan/bin/libggml-vulkan.so" "$W/pre/data/build/vulkan/libggml-vulkan.so"
chk "libcuda is copied" test -f "$W/pre/data/lib/cuda/libcuda.so.1"
chk "the CUDA runtime is copied" test -f "$W/pre/data/lib/cuda/libcudart-native.so.13"
chk "the NVRM library is copied" test -f "$W/pre/data/lib/nvrm/libnvrm.so.1"
chk "the PTX compiler is copied" test -f "$W/pre/data/libexec/nvptx-compile"
if [ -z "$(popt model_why)$(popt cuda_build_why)$(popt vulkan_build_why)$(popt cudalib_why)$(popt nvrm_library_why)$(popt ptx_compiler_why)$(popt module_why)" ]; then
	ok "nothing that was there is recorded with a reason"
else
	bad "nothing that was there is recorded with a reason"
fi
if ! grep -q -e '=/' -e '=\.\.' "$W/pre/data/opts"; then
	ok "opts holds no path outside the kit"
else
	bad "opts holds no path outside the kit ($(grep -e '=/' -e '=\.\.' "$W/pre/data/opts" | tr '\n' ' '))"
fi
chk "the scratch holds nothing but the data directory" pre_only_data

mk_pre
pf TB_OPT_module="$W/ko-dir" prefetch "$W/pre/data"
expect_rc "a directory that holds nvidia.ko is accepted as the module" "$PF_RC" 0
is "the module from that directory is staged" "$(popt module)" staged
chk "it is the directory's nvidia.ko" cmp -s "$W/ko-dir/nvidia.ko" "$W/pre/data/module/nvidia.ko"

mk_pre
pf TB_OPT_models="$W/empty-models" TB_OPT_module="$W/ko-empty" TB_OPT_cuda_build="$W/no-such-build" prefetch "$W/pre/data"
expect_rc "a source that is not there is recorded, not refused" "$PF_RC" 0
is "the missing model is recorded without a path" "$(popt models)$(popt model_file)" ""
chk "the model row says which model was looked for" grep -F -q -- "Llama-3.2-3B-Instruct-Q4_K_M.gguf" "$W/pre/data/opts"
chk "the model row names the directory it was given" grep -F -q -- "$W/empty-models" "$W/pre/data/opts"
is "the module is recorded as not staged" "$(popt module)" none
chk "the module row says what -D module= takes" grep -F -q -- "nvidia.ko" "$W/pre/data/opts"
chk "the module row names the directory it was given" grep -F -q -- "$W/ko-empty" "$W/pre/data/opts"
is "the missing CUDA build is recorded without a path" "$(popt cuda_build)" ""
chk "the CUDA build row names the directory it was given" grep -F -q -- "$W/no-such-build" "$W/pre/data/opts"
chk "nothing of the missing sources was copied" none_of "$W/pre/data/models" "$W/pre/data/module" "$W/pre/data/build"
chk "the scratch holds nothing but the data directory" pre_only_data

mk_pre
pf TB_OPT_only=nosuchtag prefetch "$W/pre/data"
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "nosuchtag" "$W/pf.err" && grep -F -q -- "3b 7b ornith qwen" "$W/pf.err" && pre_nothing_written; then
	ok "an unknown model tag is refused, the known tags are named, and nothing is written"
else
	bad "an unknown model tag is refused, the known tags are named, and nothing is written (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
mk_src run-vulkan-native-llama.sh
mk_pre
pf prefetch "$W/pre/data"
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "run-vulkan-native-llama.sh" "$W/pf.err" && pre_nothing_written; then
	ok "a checkout without a script is refused and nothing is written"
else
	bad "a checkout without a script is refused and nothing is written (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
if [ "$(id -u)" != 0 ]; then
	mk_src
	chmod 000 "$W/src/scripts/run-vulkan-native-llama.sh"
	mk_pre
	pf prefetch "$W/pre/data"
	if [ "$PF_RC" -eq 1 ] && grep -F -q -- "run-vulkan-native-llama.sh" "$W/pf.err" && pre_nothing_written; then
		ok "a script that cannot be copied is refused and nothing is written"
	else
		bad "a script that cannot be copied is refused and nothing is written (rc=$PF_RC: $(head -1 "$W/pf.err"))"
	fi
	chmod 644 "$W/src/scripts/run-vulkan-native-llama.sh"
else
	ok "a script that cannot be copied is refused and nothing is written (this run is root: not exercised)"
fi
mk_src
mk_pre
PF_PATH="$W/untrusted" pf prefetch "$W/pre/data"
if [ "$PF_RC" -eq 1 ] && grep -F -q -- "LLAMA_PATH" "$W/pf.err" && pre_nothing_written; then
	ok "a tool path anyone can write is refused and nothing is written"
else
	bad "a tool path anyone can write is refused and nothing is written (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
mk_pre
PF_CWD=$W pf TB_OPT_models=models TB_OPT_module=ko-file prefetch "$W/pre/data"
expect_rc "relative -D values are resolved against the directory the kit was started in" "$PF_RC" 0
is "the model named relatively is in the kit" "$(popt model_file)" models/Llama-3.2-3B-Instruct-Q4_K_M.gguf
is "the module named relatively is staged" "$(popt module)" staged
ln -sfn "$W/models" "$W/models-link"
mk_pre
pf TB_OPT_models="$W/models-link" prefetch "$W/pre/data"
expect_rc "a model directory named through a symbolic link is accepted" "$PF_RC" 0
chk "the model file is the one the link names" cmp -s "$W/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf" "$W/pre/data/models/Llama-3.2-3B-Instruct-Q4_K_M.gguf"

# ---- prefetch.sh: stage ---------------------------------------------------
mk_kit() { # mk_kit [KEY=VALUE...]: a prefetched data directory, with everything named by default
	rm -rf "$W/pre"
	mkdir -p "$W/pre/data"
	pf "$@" prefetch "$W/pre/data"
}
mk_mnt() { # mk_mnt [with-linux-base]: a clone, as the kit's stage.sh hands it to the hook
	rm -rf "$W/mnt"
	mkdir -p "$W/mnt/etc/rc.conf.d" "$W/mnt/var/db/pkg" "$W/mnt/compat" "$W/mnt/usr/local/share/testboot/payload"
	printf 'hostname="clone"\nlinux_enable="YES"\nbox64_enable=YES # a helper\n' > "$W/mnt/etc/rc.conf"
	printf 'linux_enable="YES"\n' > "$W/mnt/etc/rc.conf.d/linux"
	printf 'box64_enable="NO"\n' > "$W/mnt/etc/rc.conf.d/box64"
	if [ "${1:-}" = with-linux-base ]; then
		mkdir -p "$W/mnt/compat/linux/usr/lib"
		: > "$W/mnt/compat/linux/usr/lib/libc.so.6"
	fi
	cp -R "$W/pre/data" "$W/mnt/usr/local/share/testboot/payload/data"
}
DATA_D=$W/mnt/usr/local/share/testboot/payload/data

mk_kit $ALL_OPTS
mk_mnt with-linux-base
: > "$W/stub.log"
snap "$W/mnt" > "$W/mnt.before"
pf stage "$W/mnt"
snap "$W/mnt" > "$W/mnt.after"
grep -F -x -v -f "$W/mnt.before" "$W/mnt.after" > "$W/mnt.added" || :
grep -F -x -v -f "$W/mnt.after" "$W/mnt.before" > "$W/mnt.removed" || :
expect_rc "the stage hook stages a clone that inherited the Linux base" "$PF_RC" 0
is "it switches the Linuxulator off for the clone" "$(cat "$W/mnt/etc/rc.conf.d/linux" 2> /dev/null)" 'linux_enable="NO"'
is "it switches box64 off for the clone" "$(cat "$W/mnt/etc/rc.conf.d/box64" 2> /dev/null)" 'box64_enable="NO"'
is "it rewrites what the clone's own rc.conf had set" "$(cat "$W/mnt/etc/rc.conf" 2> /dev/null)" \
    "$(printf 'hostname="clone"\nlinux_enable="NO"\nbox64_enable="NO"')"
is "the rewritten rc.conf stays mode 644" "$(stat -f %Lp "$W/mnt/etc/rc.conf" 2> /dev/null)" 644
if [ ! -e "$W/mnt/compat/linux" ]; then
	ok "it removes the inherited Linux base from the clone"
else
	bad "it removes the inherited Linux base from the clone"
fi
if [ "$(grep -c '^pkg ' "$W/stub.log")" = 1 ] && grep -F -q -- "pkg -r $W/mnt delete -f -y linux_base-rl9" "$W/stub.log"; then
	ok "it asks pkg to delete linux_base-rl9 from the clone"
else
	bad "it asks pkg to delete linux_base-rl9 from the clone ($(grep '^pkg ' "$W/stub.log" | tr '\n' ' '))"
fi
if [ -s "$W/mnt/usr/local/share/testboot/payload/data/linux-base.txt" ] &&
    grep -F -q -- "pkg deleted linux_base-rl9" "$W/mnt/usr/local/share/testboot/payload/data/linux-base.txt"; then
	ok "its note says what it did"
else
	bad "its note says what it did"
fi
if grep -F -x -v -e "$DATA_D/linux-base.txt" -e "$DATA_D/linux-base.log" "$W/mnt.added" | grep -q .; then
	bad "it adds nothing but its own note ($(tr '\n' ' ' < "$W/mnt.added"))"
else
	ok "it adds nothing but its own note"
fi
if grep -F -x -v -e "$W/mnt/compat/linux" -e "$W/mnt/compat/linux/usr" -e "$W/mnt/compat/linux/usr/lib" \
    -e "$W/mnt/compat/linux/usr/lib/libc.so.6" "$W/mnt.removed" | grep -q .; then
	bad "it removes nothing but the inherited Linux base ($(tr '\n' ' ' < "$W/mnt.removed"))"
else
	ok "it removes nothing but the inherited Linux base"
fi
: > "$W/stub.log"
snap "$W/mnt" > "$W/mnt.before2"
pf stage "$W/mnt"
snap "$W/mnt" > "$W/mnt.after2"
if [ "$PF_RC" -eq 0 ] && cmp -s "$W/mnt.before2" "$W/mnt.after2" && [ ! -s "$W/stub.log" ] &&
    [ "$(cat "$W/mnt/etc/rc.conf.d/linux")" = 'linux_enable="NO"' ]; then
	ok "staging the same clone again changes nothing and asks pkg for nothing"
else
	bad "staging the same clone again changes nothing and asks pkg for nothing (rc=$PF_RC)"
fi

mk_mnt with-linux-base
pf STUB_PKG_FAIL=1 stage "$W/mnt"
expect_rc "the stage hook still stages the clone when pkg cannot delete the Linux base" "$PF_RC" 0
chk "it removes the Linux base anyway" test ! -e "$W/mnt/compat/linux"
chk "its note says the tree was removed with rm -rf" grep -F -q -- "rm -rf" "$DATA_D/linux-base.txt"

mk_mnt
: > "$W/stub.log"
pf stage "$W/mnt"
expect_rc "the stage hook stages a clone that had no Linux base" "$PF_RC" 0
if ! grep -q '^pkg ' "$W/stub.log"; then
	ok "it does not call pkg when there was no Linux base"
else
	bad "it does not call pkg when there was no Linux base ($(grep '^pkg ' "$W/stub.log" | tr '\n' ' '))"
fi

# ---- prefetch.sh: what the stage hook refuses ------------------------------
stage_refused() { # stage_refused NAME TEXT [SETUP]: stage must refuse the clone SETUP made, say TEXT, change nothing
	_name=$1
	_text=$2
	shift 2
	mk_mnt with-linux-base
	[ $# -eq 0 ] || "$@"
	csnap "$W/mnt" > "$W/mnt.before"
	csnap "$W/outside" > "$W/outside.before"
	: > "$W/stub.log"
	pf stage "$W/mnt"
	csnap "$W/mnt" > "$W/mnt.after"
	csnap "$W/outside" > "$W/outside.after"
	if [ "$PF_RC" -eq 1 ] && grep -F -q -- "$_text" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after" &&
	    cmp -s "$W/outside.before" "$W/outside.after" && ! grep -q '^pkg ' "$W/stub.log"; then
		ok "$_name"
	else
		bad "$_name (rc=$PF_RC: $(head -1 "$W/pf.err"))"
	fi
}
s_rcconf_d_link() {
	rm -rf "$W/outside/etc"
	mkdir -p "$W/outside/etc/rc.conf.d"
	printf 'linux_enable="YES"\n' > "$W/outside/etc/rc.conf.d/linux"
	rm -rf "$W/mnt/etc/rc.conf.d"
	ln -s "$W/outside/etc/rc.conf.d" "$W/mnt/etc/rc.conf.d"
}
s_rc_link() {
	rm -f "$W/mnt/etc/rc.conf.d/linux"
	ln -s "$W/outside/sentinel" "$W/mnt/etc/rc.conf.d/linux"
}
s_etc_link() {
	rm -rf "$W/outside/etc"
	mkdir -p "$W/outside/etc"
	printf 'linux_enable="YES"\n' > "$W/outside/etc/rc.conf"
	rm -rf "$W/mnt/etc"
	ln -s "$W/outside/etc" "$W/mnt/etc"
}
s_compat_link() {
	rm -rf "$W/outside/compat"
	mkdir -p "$W/outside/compat/linux/usr/lib"
	: > "$W/outside/compat/linux/usr/lib/libc.so.6"
	rm -rf "$W/mnt/compat"
	ln -s "$W/outside/compat" "$W/mnt/compat"
}
s_data_link() {
	rm -rf "$W/outside/data"
	mkdir -p "$W/outside/data"
	cp -R "$W/pre/data/." "$W/outside/data/"
	rm -rf "$DATA_D"
	ln -s "$W/outside/data" "$DATA_D"
}
s_note_link() {
	ln -s "$W/outside/sentinel" "$DATA_D/linux-base.txt"
}
s_pkgdb_link() {
	rm -rf "$W/outside/pkg"
	mkdir -p "$W/outside/pkg"
	rm -rf "$W/mnt/var/db/pkg"
	ln -s "$W/outside/pkg" "$W/mnt/var/db/pkg"
}
s_unreadable() {
	printf ': ${box64_enable:="YES"}\n' > "$W/mnt/etc/rc.conf.local"
}
stage_refused "a clone whose rc.conf.d is a symbolic link is refused, and the directory it names is left alone" "rc.conf.d" s_rcconf_d_link
stage_refused "a drop-in that is a symbolic link is refused, and the file it names is left alone" "rc.conf.d/linux" s_rc_link
stage_refused "a clone whose /etc is a symbolic link is refused, and the directory it names is left alone" "/etc" s_etc_link
stage_refused "a clone whose /compat is a symbolic link is refused, and the directory it names is left alone" "/compat" s_compat_link
stage_refused "a data directory that is a symbolic link is refused, and the directory it names is left alone" "/data" s_data_link
stage_refused "a note that is a symbolic link is refused, and the file it names is left alone" "linux-base.txt" s_note_link
stage_refused "a package database that is a symbolic link is refused, and the directory it names is left alone" "/var/db/pkg" s_pkgdb_link
stage_refused "an rc line that sets a service in a way the hook cannot rewrite is refused, and the clone is left alone" "rc.conf.local" s_unreadable

# a relative mount argument is refused at once (it used to loop on the directories above it)
mk_kit $ALL_OPTS
mk_mnt with-linux-base
snap "$W/mnt" > "$W/mnt.rel.before"
( cd "$W" && timeout 10 env TB_SRC="$W/src" TB_TMP="$W/pre" LLAMA_PATH="$W/stub:/sbin:/bin:/usr/sbin:/usr/bin" \
    sh "$PDIR/prefetch.sh" stage mnt > "$W/pf.out" 2> "$W/pf.err" )
PF_RC=$?
snap "$W/mnt" > "$W/mnt.rel.after"
if [ "$PF_RC" -ne 0 ] && [ "$PF_RC" -ne 124 ] && grep -q "absolute" "$W/pf.err" && cmp -s "$W/mnt.rel.before" "$W/mnt.rel.after"; then
	ok "stage: a relative mount argument is refused as not absolute, and nothing is removed"
else
	bad "stage: a relative mount argument is refused as not absolute, and nothing is removed (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
# a file system mounted in the Linux base of the clone: nothing is removed through it
cat > "$W/stub/mount" <<'STUB'
#!/bin/sh
[ -z "${STUB_MOUNT_FAIL:-}" ] || exit 1
[ -n "${STUB_MOUNT_BELOW:-}" ] && printf 'linprocfs\t%s\tlinprocfs\trw\t0\t0\n' "$STUB_MOUNT_BELOW"
exit 0
STUB
chmod 755 "$W/stub/mount"
mk_kit $ALL_OPTS
mk_mnt with-linux-base
snap "$W/mnt" > "$W/mnt.before"
pf STUB_MOUNT_BELOW="$W/mnt/compat/linux/proc" stage "$W/mnt"
snap "$W/mnt" > "$W/mnt.after"
if [ "$PF_RC" -ne 0 ] && grep -q "mounted in the Linux base" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after"; then
	ok "stage: a file system mounted under the Linux base is refused, naming it, and the clone is unchanged"
else
	bad "stage: a file system mounted under the Linux base is refused, naming it, and the clone is unchanged (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
# the mount table cannot be read: the hook does not guess that nothing is mounted
mk_kit $ALL_OPTS
mk_mnt with-linux-base
snap "$W/mnt" > "$W/mnt.before"
pf STUB_MOUNT_FAIL=1 stage "$W/mnt"
snap "$W/mnt" > "$W/mnt.after"
if [ "$PF_RC" -ne 0 ] && grep -q "mount table cannot be read" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after"; then
	ok "stage: a mount table that cannot be read refuses the hook, and the clone is unchanged"
else
	bad "stage: a mount table that cannot be read refuses the hook, and the clone is unchanged (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
# a mount on a directory between the clone and the Linux base holds the base too
mk_kit $ALL_OPTS
mk_mnt with-linux-base
snap "$W/mnt" > "$W/mnt.before"
pf STUB_MOUNT_BELOW="$W/mnt/compat" stage "$W/mnt"
snap "$W/mnt" > "$W/mnt.after"
if [ "$PF_RC" -ne 0 ] && grep -q "mounted in the Linux base" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after"; then
	ok "stage: a file system mounted on compat, above the Linux base, is refused and the clone is unchanged"
else
	bad "stage: a file system mounted on compat, above the Linux base, is refused and the clone is unchanged (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
# the clone itself is a mount: it is not a reason to refuse
mk_kit $ALL_OPTS
mk_mnt with-linux-base
pf STUB_MOUNT_BELOW="$W/mnt" stage "$W/mnt"
expect_rc "stage: the mount of the clone itself is not a mount in its Linux base" "$PF_RC" 0
# a path with a space is written \040 by the mount table
SPACEROOT="$W/clone with space"
rm -rf "$SPACEROOT"; mkdir -p "$SPACEROOT"
mk_kit $ALL_OPTS
mk_mnt with-linux-base
rm -rf "$SPACEROOT/mnt"; mv "$W/mnt" "$SPACEROOT/mnt"
snap "$SPACEROOT/mnt" > "$W/mnt.before"
_enc=$(printf '%s' "$SPACEROOT/mnt/compat/linux/proc" | sed 's/ /\\040/g')
pf STUB_MOUNT_BELOW="$_enc" stage "$SPACEROOT/mnt"
snap "$SPACEROOT/mnt" > "$W/mnt.after"
if [ "$PF_RC" -ne 0 ] && grep -q "mounted in the Linux base" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after"; then
	ok "stage: a mount in a base whose path has a space (written \\040 by the table) is refused and the clone is unchanged"
else
	bad "stage: a mount in a base whose path has a space (written \\040 by the table) is refused and the clone is unchanged (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
rm -rf "$SPACEROOT"
# a path that holds a literal backslash and digits (not a space): the mount table writes the backslash as \134, and the compare
# must not take \040 for a space on the way in
LITROOT="$W/clone\\040lit"
rm -rf "$LITROOT"; mkdir -p "$LITROOT"
mk_kit $ALL_OPTS
mk_mnt with-linux-base
rm -rf "$LITROOT/mnt"; mv "$W/mnt" "$LITROOT/mnt"
snap "$LITROOT/mnt" > "$W/mnt.before"
_enc=$(printf '%s' "$LITROOT/mnt/compat/linux/proc" | sed 's/\\/\\134/g')
pf STUB_MOUNT_BELOW="$_enc" stage "$LITROOT/mnt"
snap "$LITROOT/mnt" > "$W/mnt.after"
if [ "$PF_RC" -ne 0 ] && grep -q "mounted in the Linux base" "$W/pf.err" && cmp -s "$W/mnt.before" "$W/mnt.after"; then
	ok "stage: a mount in a base whose path holds a literal backslash and digits is refused and the clone is unchanged"
else
	bad "stage: a mount in a base whose path holds a literal backslash and digits is refused and the clone is unchanged (rc=$PF_RC: $(head -1 "$W/pf.err"))"
fi
rm -rf "$LITROOT"
# the clone root is "/": the prefix of its paths is "/", not "//", so a mount on /compat above the base is seen
sed -n '/^mounted_below()/,/^}/p' "$PDIR/prefetch.sh" > "$W/mounted_below.sh"
_got=$(PATH="$W/stub:$PATH" STUB_MOUNT_BELOW=/compat sh -c '. "$1"; mounted_below /compat/linux /' sh "$W/mounted_below.sh")
if [ "$_got" = /compat ]; then
	ok "mounted_below: with the clone root / a mount on /compat is seen"
else
	bad "mounted_below: with the clone root / a mount on /compat is seen (got '$_got')"
fi
rm -f "$W/stub/mount"

# ---- prefetch.sh: precheck ------------------------------------------------
staged_mnt() { # staged_mnt [KEY=VALUE...]: a clone that inherited the Linux base, staged by the hook
	mk_kit "$@"
	mk_mnt with-linux-base
	pf stage "$W/mnt"
}
set_opt() { # set_opt KEY VALUE: KEY's line in the clone's opts replaced by KEY=VALUE
	grep -v "^$1=" "$DATA_D/opts" > "$DATA_D/opts.new"
	printf '%s\n' "$1=$2" >> "$DATA_D/opts.new"
	mv "$DATA_D/opts.new" "$DATA_D/opts"
}
add_opt() { # add_opt KEY VALUE: another KEY=VALUE line in the clone's opts
	printf '%s\n' "$1=$2" >> "$DATA_D/opts"
}
precheck_refused() { # precheck_refused NAME TEXT [SETUP]: precheck must refuse the clone SETUP made and say TEXT
	_name=$1
	_text=$2
	shift 2
	[ $# -eq 0 ] || "$@"
	pf precheck "$W/mnt"
	if [ "$PF_RC" -eq 1 ] && grep -F -q -- "$_text" "$W/pf.err"; then
		ok "$_name"
	else
		bad "$_name (rc=$PF_RC: $(head -1 "$W/pf.err"))"
	fi
}
last_line() { tail -1 "$W/pf.out" 2> /dev/null; }

staged_mnt $ALL_OPTS
pf precheck "$W/mnt"
expect_rc "precheck passes a clone with everything in the kit" "$PF_RC" 0
if printf '%s' "$(last_line)" | grep -q '^llama-native: '; then
	ok "its last line is the one the kit shows"
else
	bad "its last line is the one the kit shows ($(last_line))"
fi
if ! printf '%s' "$(last_line)" | grep -q -e 'no ' -e 'not ' -e 'cannot' -e 'refuse'; then
	ok "its last line names nothing the run will fail on"
else
	bad "its last line names nothing the run will fail on ($(last_line))"
fi

staged_mnt TB_OPT_models="$W/empty-models"
pf precheck "$W/mnt"
expect_rc "precheck passes a clone whose kit lacks what was not there on the host" "$PF_RC" 0
if printf '%s' "$(last_line)" | grep -q 'no model' && printf '%s' "$(last_line)" | grep -q 'no module'; then
	ok "its last line says the run will find no model and no module"
else
	bad "its last line says the run will find no model and no module ($(last_line))"
fi

staged_mnt $ALL_OPTS
rm -f "$DATA_D/build/cuda/libggml-cuda.so"
printf '' > "$DATA_D/build/cuda/libggml-cuda.so"
pf precheck "$W/mnt"
expect_rc "precheck passes a clone whose CUDA backend the runner will refuse" "$PF_RC" 0
if printf '%s' "$(last_line)" | grep -q 'libggml-cuda.so'; then
	ok "its last line says the runner will refuse that build"
else
	bad "its last line says the runner will refuse that build ($(last_line))"
fi
rm -f "$DATA_D/lib/cuda/libcuda.so.1"
pf precheck "$W/mnt"
expect_rc "precheck passes a clone whose CUDA library directory lacks libcuda.so.1" "$PF_RC" 0
if printf '%s' "$(last_line)" | grep -q 'libcuda.so.1'; then
	ok "its last line says the runner will refuse that library directory"
else
	bad "its last line says the runner will refuse that library directory ($(last_line))"
fi

staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a clone where nothing assigns the Linuxulator service" "assigns linux_enable" \
    sh -c 'rm -f "$1/etc/rc.conf.d/linux"; grep -v "^linux_enable=" "$1/etc/rc.conf" > "$1/etc/rc.conf.new" && mv "$1/etc/rc.conf.new" "$1/etc/rc.conf"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a drop-in that leaves the service enabled" "sets linux_enable" \
    sh -c 'printf "linux_enable=\"YES\"\n" > "$1/etc/rc.conf.d/linux"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a main rc.conf that leaves a service enabled, although a later file says NO" "/etc/rc.conf:" \
    sh -c 'printf "box64_enable=YES\n" >> "$1/etc/rc.conf"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses an rc line it cannot read as NO" "rc.conf.local" \
    sh -c 'printf ": \${linux_enable:=\"YES\"}\n" > "$1/etc/rc.conf.local"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a clone that still has the Linux base" "/compat/linux" \
    sh -c 'mkdir -p "$1/compat/linux/usr/lib"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a clone without the resolved paths" "opts" \
    sh -c 'rm -f "$1/usr/local/share/testboot/payload/data/opts"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a clone without a runner and names it" "run-vulkan-native-llama.sh" \
    sh -c 'rm -f "$1/usr/local/share/testboot/payload/data/scripts/run-vulkan-native-llama.sh"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a clone without the helper the runners source and names it" "native-runner.sh" \
    sh -c 'rm -f "$1/usr/local/share/testboot/payload/data/scripts/lib/native-runner.sh"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a key recorded more than once" "more than once" add_opt module none
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a line in opts it does not know" "foo=bar" add_opt foo bar
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a path outside the clone" "/usr/local/bin" set_opt cuda_build /usr/local/bin
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a path that climbs out of the kit" "build/../../etc" set_opt cuda_build build/../../etc
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a recorded build the clone does not hold" "build/gone" set_opt cuda_build build/gone
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a module that is not the one the kit recorded" "sha256" \
    sh -c 'printf "more\n" >> "$1/usr/local/share/testboot/payload/data/module/nvidia.ko"' sh "$W/mnt"
staged_mnt $ALL_OPTS
precheck_refused "precheck refuses a recorded module the clone does not hold" "module/nvidia.ko" \
    sh -c 'rm -f "$1/usr/local/share/testboot/payload/data/module/nvidia.ko"' sh "$W/mnt"

# ---- the row and the hooks read the rc files by the same rule --------------
mk_root
mk_data
mk_opts
staged_mnt $ALL_OPTS
printf 'box64_enable=YES\n' >> "$W/mnt/etc/rc.conf"
precheck_refused "the hooks refuse a clone whose main rc.conf leaves a service enabled" "/etc/rc.conf:"
RUN_ROOT="$W/mnt" RUN_DATA="$DATA_D" run_payload
row_is no-linux-rc fail "the boot row fails on that same clone"
detail_has no-linux-rc "/etc/rc.conf:" "the boot row names the same file"

# ---- the installer ---------------------------------------------------------
INST_RC=0
inst() { # inst [ARG...]: the installer, with its own output files
	env ${INST_ENV:-} STUB_LOG="$W/stub.log" sh "$INSTALLER" "$@" > "$W/inst.out" 2> "$W/inst.err"
	INST_RC=$?
}
mk_kitroot() { # mk_kitroot NAME: a copy of the installed kit's tools, with an empty payload root
	rm -rf "$W/$1"
	mkdir -p "$W/$1"
	cp -R "$KIT" "$W/$1/tools"
	mkdir -p "$W/$1/payloads"
}
MARK=$W/kit-ok/payloads/llama-native/.installed-by-install-payload
if [ -f "$INSTALLER" ]; then ok "install-payload.sh exists"; else bad "install-payload.sh exists"; fi
rc=0
sh -n "$INSTALLER" 2> "$W/inst.parse" || rc=$?
expect_rc "install-payload.sh parses" "$rc" 0
if [ "$(id -u)" != 0 ]; then
	# the real kit's payload root is root-owned: a snapshot proves the refusal wrote nothing
	snap "$KIT_PAYLOADS" > "$W/kit.before"
	inst
	snap "$KIT_PAYLOADS" > "$W/kit.after"
	if [ "$INST_RC" -eq 1 ] && grep -F -q -- "doas" "$W/inst.err" &&
	    cmp -s "$W/kit.before" "$W/kit.after"; then
		ok "without root it refuses, says to use doas, and leaves the installed kit alone"
	else
		bad "without root it refuses, says to use doas, and leaves the installed kit alone (rc=$INST_RC)"
	fi
else
	ok "without root it refuses, says to use doas, and leaves the installed kit alone (this run is root: not exercised)"
fi
inst --dest "$W/payloads"
if [ "$INST_RC" -eq 2 ] && grep -F -q -- "--kit" "$W/inst.err" && [ ! -e "$W/payloads" ]; then
	ok "an option it does not know is refused, and the --kit form is named"
else
	bad "an option it does not know is refused, and the --kit form is named (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
mk_kitroot kit-ok
inst --kit "$W/kit-ok"
expect_rc "it installs the payload into a kit it can write" "$INST_RC" 0
for f in payload.conf run.sh prefetch.sh; do
	if [ -f "$W/kit-ok/payloads/llama-native/$f" ]; then ok "the installed payload has $f"; else bad "the installed payload has $f"; fi
done
if [ -x "$W/kit-ok/payloads/llama-native/run.sh" ] && [ -x "$W/kit-ok/payloads/llama-native/prefetch.sh" ] &&
    [ ! -x "$W/kit-ok/payloads/llama-native/payload.conf" ]; then
	ok "the two scripts are executable and the configuration is not"
else
	bad "the two scripts are executable and the configuration is not"
fi
if [ -f "$MARK" ]; then
	ok "it marks the directory as its own"
else
	bad "it marks the directory as its own"
fi
RV_RC=0
rv "$W/kit-ok/payloads/llama-native"
expect_rc "the kit's validator accepts the installed payload" "$RV_RC" 0
if [ "$INST_RC" -eq 0 ] && [ "$(find "$W/kit-ok/payloads" -mindepth 1 -maxdepth 1 | sort | tr '\n' ' ')" = "$W/kit-ok/payloads/llama-native " ]; then
	ok "it writes nothing but the payload's own directory"
else
	bad "it writes nothing but the payload's own directory ($(find "$W/kit-ok/payloads" -mindepth 1 -maxdepth 1 | tr '\n' ' '))"
fi
# the new payload cannot be put in place and the old one cannot be moved back: the message says where the old one is
cat > "$W/mv-fail" <<'STUB'
#!/bin/sh
n=$(cat "$MV_COUNT" 2> /dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$MV_COUNT"
[ "$n" -eq 1 ] && exec /bin/mv "$@"
exit 1
STUB
chmod 755 "$W/mv-fail"
rm -f "$W/mv-count"
INST_ENV="GB10_TEST_HOOKS=1 INSTALL_PAYLOAD_TEST_MV=$W/mv-fail MV_COUNT=$W/mv-count" inst --kit "$W/kit-ok"
_kept=$(sed -n 's/.*the old one is kept at \(.*\)$/\1/p' "$W/inst.err")
if [ "$INST_RC" -ne 0 ] && ! grep -q "the old one is back" "$W/inst.err" && [ -n "$_kept" ] && [ -f "$_kept/payload.conf" ]; then
	ok "install: when both renames fail the old payload's location is reported, not a restoration"
else
	bad "install: when both renames fail the old payload's location is reported, not a restoration (rc=$INST_RC: $(tail -1 "$W/inst.err"))"
fi
INST_ENV=
rm -rf "$W/kit-ok/payloads"/.llama-native.old.* 2> /dev/null
# the hook is one executable, whatever its path holds: a space does not split it
mkdir -p "$W/hook dir"
cp "$W/mv-fail" "$W/hook dir/mv fail"
chmod 755 "$W/hook dir/mv fail"
mk_kitroot kit-ok
inst --kit "$W/kit-ok"
rm -f "$W/mv-count"
env GB10_TEST_HOOKS=1 INSTALL_PAYLOAD_TEST_MV="$W/hook dir/mv fail" MV_COUNT="$W/mv-count" STUB_LOG="$W/stub.log" \
    sh "$INSTALLER" --kit "$W/kit-ok" > "$W/inst.out" 2> "$W/inst.err"
INST_RC=$?
if [ "$INST_RC" -ne 0 ] && [ "$(cat "$W/mv-count" 2> /dev/null)" = 3 ]; then
	ok "install: a test hook whose path has a space is run as one command (three renames asked)"
else
	bad "install: a test hook whose path has a space is run as one command (rc=$INST_RC, calls: $(cat "$W/mv-count" 2> /dev/null), $(tail -1 "$W/inst.err"))"
fi
rm -rf "$W/kit-ok/payloads"/.llama-native.old.* 2> /dev/null
mk_kitroot kit-ok
inst --kit "$W/kit-ok"
printf 'a stale note\n' > "$W/kit-ok/payloads/llama-native/stale"
inst --kit "$W/kit-ok"
if [ "$INST_RC" -eq 0 ] && [ ! -e "$W/kit-ok/payloads/llama-native/stale" ] &&
    [ -f "$W/kit-ok/payloads/llama-native/payload.conf" ] && [ -f "$MARK" ]; then
	ok "installing again replaces the earlier copy, stale files included"
else
	bad "installing again replaces the earlier copy, stale files included (rc=$INST_RC)"
fi
inst --source "$W/kit-ok/payloads/llama-native" --kit "$W/kit-ok"
if [ "$INST_RC" -eq 1 ] && grep -F -q -- "itself" "$W/inst.err" && [ -f "$W/kit-ok/payloads/llama-native/payload.conf" ]; then
	ok "a source that is the installed copy is refused, and the copy is left alone"
else
	bad "a source that is the installed copy is refused, and the copy is left alone (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
mk_kitroot kit-foreign
mkdir -p "$W/kit-foreign/payloads/llama-native"
printf 'name llama-native\ndescription somebody else put this here\n' > "$W/kit-foreign/payloads/llama-native/payload.conf"
inst --kit "$W/kit-foreign"
if [ "$INST_RC" -eq 1 ] && grep -F -q -- "marker" "$W/inst.err" &&
    [ "$(cat "$W/kit-foreign/payloads/llama-native/payload.conf")" = "$(printf 'name llama-native\ndescription somebody else put this here')" ] &&
    [ ! -e "$W/kit-foreign/payloads/llama-native/run.sh" ]; then
	ok "a directory this installer did not write is refused and left alone"
else
	bad "a directory this installer did not write is refused and left alone (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
mk_kitroot kit-link
ln -s "$W/elsewhere" "$W/kit-link/payloads/llama-native"
inst --kit "$W/kit-link"
if [ "$INST_RC" -eq 1 ] && [ -L "$W/kit-link/payloads/llama-native" ] && [ ! -e "$W/elsewhere" ]; then
	ok "a target that is a symbolic link is refused and nothing is written through it"
else
	bad "a target that is a symbolic link is refused and nothing is written through it (rc=$INST_RC)"
fi
mk_kitroot kit-bad
inst --source "$W/mut/deadman/llama-native" --kit "$W/kit-bad"
if [ "$INST_RC" -eq 1 ] && grep -F -q -- "deadman" "$W/inst.err" && [ ! -e "$W/kit-bad/payloads/llama-native" ]; then
	ok "it refuses to register a payload the kit's validator rejects"
else
	bad "it refuses to register a payload the kit's validator rejects (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
mkdir -p "$W/kit-novalid/tools/lib" "$W/kit-novalid/payloads"
cp "$KIT/lib/registry.sh" "$W/kit-novalid/tools/lib/"
inst --kit "$W/kit-novalid"
if [ "$INST_RC" -eq 1 ] && grep -F -q -- "valid.sh" "$W/inst.err" && [ ! -e "$W/kit-novalid/payloads/llama-native" ]; then
	ok "a kit without its validator is refused, with nothing installed"
else
	bad "a kit without its validator is refused, with nothing installed (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
mk_kitroot kit-open
chmod 777 "$W/kit-open"
inst --kit "$W/kit-open"
if [ "$INST_RC" -eq 1 ] && grep -F -q -- "$W/kit-open" "$W/inst.err" && [ ! -e "$W/kit-open/payloads/llama-native" ]; then
	ok "a kit directory anyone can write is refused"
else
	bad "a kit directory anyone can write is refused (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
if [ "$(id -u)" != 0 ]; then
	mk_kitroot nowrite-kit
	mkdir -p "$W/nowrite"
	mv "$W/nowrite-kit" "$W/nowrite/kit"
	chmod 555 "$W/nowrite/kit/payloads"
	inst --kit "$W/nowrite/kit"
	if [ "$INST_RC" -eq 1 ] && grep -F -q -- "doas" "$W/inst.err" && [ -z "$(ls -A "$W/nowrite/kit/payloads")" ]; then
		ok "a kit it cannot write is refused, with nothing created"
	else
		bad "a kit it cannot write is refused, with nothing created (rc=$INST_RC: $(head -1 "$W/inst.err"))"
	fi
	chmod 755 "$W/nowrite/kit/payloads"
else
	ok "a kit it cannot write is refused, with nothing created (this run is root: not exercised)"
fi
# a source that changes while the installer is looking at it: what gets installed is the copy the
# validator looked at
mkdir -p "$W/kit-race/tools/lib" "$W/kit-race/payloads" "$W/race-src"
cp "$KIT/lib/valid.sh" "$W/kit-race/tools/lib/"
printf 'reg_valid() { printf "tampered\\n" >> "$TAMPER"; return 0; }\n' > "$W/kit-race/tools/lib/registry.sh"
cp "$PDIR/payload.conf" "$PDIR/run.sh" "$PDIR/prefetch.sh" "$W/race-src/"
cp "$W/race-src/run.sh" "$W/race-src/run.sh.good"
INST_ENV="TAMPER=$W/race-src/run.sh" inst --source "$W/race-src" --kit "$W/kit-race"
if [ "$INST_RC" -eq 0 ] && cmp -s "$W/race-src/run.sh.good" "$W/kit-race/payloads/llama-native/run.sh"; then
	ok "it installs the copy the validator looked at, not a source that changed after it was read"
else
	bad "it installs the copy the validator looked at, not a source that changed after it was read (rc=$INST_RC: $(head -1 "$W/inst.err"))"
fi
INST_ENV=

finish
