#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 6 of 6: linker gate and skip rules
# Sourced by make_contract_test.sh; not a program of its own.
#

# ---- the linker that linked a module, and the status a test may report --

# fn_extract FILE NAME...: the named top-level shell functions of FILE, so
# a check can be called on its own, without running the whole script.
fn_extract() {
	_fe_file=$1
	shift
	for _fe_n in "$@"; do
		awk -v n="$_fe_n" '$0 ~ "^" n "\\(\\) \\{" { copy = 1 } copy { print } copy && /^}/ { copy = 0 }' "$_fe_file"
	done
}

# lld_check: the build refuses a module that LLD did not link.  The check
# reads the artifact and the build's own record of what linked it: the
# host's linker is not evidence about one file, so a module with no
# linker identity of its own has to be one the build recorded.
fn_extract "$repo/scripts/make/common.sh" die > "$S/lld-fns.sh"
fn_extract "$repo/scripts/make/build.sh" lld_fix lld_linker lld_record lld_elf_kind lld_check >> "$S/lld-fns.sh"
for _fn in die lld_fix lld_linker lld_record lld_elf_kind lld_check; do
	( . "$S/lld-fns.sh"; command -v "$_fn" > /dev/null ) \
	    || bad "the function $_fn is missing from make.sh"
done

# lld_refuses FILE: 0 when lld_check refuses FILE.  The check dies when it
# refuses, so it runs in a subshell of its own, and the record it reads is
# the planted one.
LLD_PROV=$S/lld-provenance
lld_refuses() {
	( . "$S/lld-fns.sh"; lld_provenance=$LLD_PROV; lld_check "$1" "${2:-amd64}" ) >/dev/null 2>&1
	[ $? -ne 0 ]
}

# lld_refuse_msg FILE: the message lld_check refuses FILE with.  The
# message is what the person who runs the build reads, so it has to name
# the fix and not only the verdict.
lld_refuse_msg() {
	( . "$S/lld-fns.sh"; lld_provenance=$LLD_PROV; lld_check "$1" "${2:-amd64}" ) 2>&1 >/dev/null
}

LLD=$S/lld
mkdir -p "$LLD"
printf 'int lld_probe(void) { return 0; }\n' > "$LLD/probe.c"
: > "$LLD/provenance"
if ! cc -c -o "$LLD/probe.o" "$LLD/probe.c" > "$LLD/cc.log" 2>&1; then
	bad "the fixture object did not compile: $(tail -n 2 "$LLD/cc.log" | tr '\n' ' ')"
else
	OBJCOPY=$(command -v llvm-objcopy 2>/dev/null || command -v objcopy 2>/dev/null || true)
	LLD_BIN=$(command -v ld.lld 2>/dev/null || true)
	[ -n "$LLD_BIN" ] || LLD_BIN=/usr/bin/ld.lld
	: > "$LLD/empty.ko"
	printf 'Linker: GNU gold\n' > "$LLD/gold.txt"
	printf 'Linker: LLD\n' > "$LLD/lld.txt"
	if [ -n "$OBJCOPY" ]; then
		"$OBJCOPY" --update-section ".comment=$LLD/gold.txt" "$LLD/probe.o" "$LLD/gold.o" >> "$LLD/cc.log" 2>&1
		"$OBJCOPY" --update-section ".comment=$LLD/lld.txt" "$LLD/probe.o" "$LLD/lld.o" >> "$LLD/cc.log" 2>&1
		"$OBJCOPY" --remove-section .comment "$LLD/probe.o" "$LLD/plain.o" >> "$LLD/cc.log" 2>&1
	fi
	if lld_refuses "$LLD/empty.ko"; then
		ok "lld_check refuses a module that cannot be read as an ELF module"
	else
		bad "lld_check accepted an empty file"
	fi
	if lld_refuses "$LLD/probe.o"; then
		ok "lld_check refuses a module with no linker identity and no record"
	else
		bad "lld_check accepted a module nothing recorded and no comment identifies"
	fi
	if [ -f "$LLD/gold.o" ] && lld_refuses "$LLD/gold.o"; then
		ok "lld_check refuses a module whose comment names another linker"
	else
		bad "lld_check accepted a module linked by another linker"
	fi
	if [ -f "$LLD/lld.o" ] && ! lld_refuses "$LLD/lld.o"; then
		ok "lld_check accepts a module whose comment says Linker: LLD with no build record"
	else
		bad "lld_check refused a module whose comment says Linker: LLD"
	fi
	# arm64 modules are ET_DYN, amd64 modules ET_REL: the kind a module has
	# has to be the kind its architecture uses.
	if cc -shared -nostdlib -fuse-ld=lld -o "$LLD/dyn.so" "$LLD/probe.o" >> "$LLD/cc.log" 2>&1; then
		if ! lld_refuses "$LLD/dyn.so" aarch64; then
			ok "lld_check accepts an ET_DYN module LLD linked for aarch64"
		else
			bad "lld_check refused an ET_DYN module for aarch64: $(lld_refuse_msg "$LLD/dyn.so" aarch64)"
		fi
		if lld_refuses "$LLD/dyn.so" amd64; then
			ok "lld_check refuses an ET_DYN module for amd64"
		else
			bad "lld_check accepted an ET_DYN module for amd64"
		fi
		if ! lld_refuses "$LLD/lld.o" riscv64; then
			ok "lld_check keeps the relocatable kind for an architecture it has no other rule for"
		else
			bad "lld_check refused an ET_REL module for riscv64"
		fi
		if ( . "$S/lld-fns.sh"; hookarch() { echo amd64; }; lld_provenance=$LLD_PROV; lld_check "$LLD/lld.o" ) >/dev/null 2>&1; then
			ok "lld_check with no architecture asks hookarch"
		else
			bad "lld_check with no architecture did not use hookarch"
		fi
		if lld_refuses "$LLD/lld.o" aarch64; then
			ok "lld_check refuses an ET_REL module for aarch64"
		else
			bad "lld_check accepted an ET_REL module for aarch64"
		fi
	else
		bad "the ET_DYN fixture did not link: $(tail -n 2 "$LLD/cc.log" | tr '\n' ' ')"
	fi
	# The record ties a linker to one exact file: the same bytes under
	# another name are not covered by it.
	_h=$(sha256 -q "$LLD/probe.o")
	printf '%s %s\n' "$_h" "$LLD_BIN" > "$LLD_PROV"
	if ! lld_refuses "$LLD/probe.o"; then
		ok "lld_check accepts a module the build recorded as LLD-linked"
	else
		bad "lld_check refused a module the build recorded as LLD-linked"
	fi
	if [ -f "$LLD/plain.o" ] && lld_refuses "$LLD/plain.o"; then
		ok "lld_check refuses a file the record does not cover"
	else
		bad "lld_check accepted a file the record does not cover"
	fi
	if [ -x "$LLD_BIN" ]; then
		printf '%s %s\n' "$_h" "$LLD/not-a-linker" > "$LLD_PROV"
		if lld_refuses "$LLD/probe.o"; then
			ok "lld_check refuses a module whose recorded linker is not LLD"
		else
			bad "lld_check accepted a module whose recorded linker is not LLD"
		fi
	else
		bad "no LLD on this host ($LLD_BIN): the linker check cannot be proved"
	fi
	# The linker the build links with has to be LLD, and the record has to
	# name it by its absolute path.
	_ll=$(. "$S/lld-fns.sh"; lld_linker 2>/dev/null)
	case $_ll in
	/*) ;;
	*) _ll= ;;
	esac
	if [ -n "$_ll" ]; then
		ok "the linker the build links with is LLD, named by an absolute path"
	else
		bad "the linker the build links with is not LLD on this host"
	fi
	mkdir -p "$LLD/fakebin"
	printf '#!/bin/sh\necho "GNU ld (GNU Binutils) 2.40"\n' > "$LLD/fakebin/ld"
	chmod 755 "$LLD/fakebin/ld"
	if ( PATH="$LLD/fakebin:$PATH"; . "$S/lld-fns.sh"; lld_linker ) >/dev/null 2>&1; then
		bad "the build would link with a linker that is not LLD"
	else
		ok "the build refuses a linker that is not LLD"
	fi
	# The record is written by the build, with the linker the build pinned
	# before it linked anything: a record written with the host's linker
	# after the fact says nothing about one file.
	: > "$LLD_PROV"
	_msg=$( . "$S/lld-fns.sh"; lld_provenance=$LLD_PROV; lld_record "$LLD/probe.o" 2>&1 )
	case $_msg in
	*"pin a linker"*) ok "the record needs the linker the build pinned" ;;
	*) bad "the record does not need a pinned linker: [$_msg]" ;;
	esac
	if [ -x "$LLD_BIN" ]; then
		: > "$LLD_PROV"
		( . "$S/lld-fns.sh"; lld_provenance=$LLD_PROV; lld_linker_path=$LLD_BIN; lld_record "$LLD/probe.o" ) >/dev/null 2>&1
		if grep -q "$LLD_BIN" "$LLD_PROV" && ! lld_refuses "$LLD/probe.o"; then
			ok "the record names the pinned linker, and the check accepts the file it covers"
		else
			bad "the record does not name the pinned linker: [$(cat "$LLD_PROV")]"
		fi
	fi

	# Every link the build starts takes the pinned linker explicitly: the
	# drm-kmod make runs of make.sh, build-shim.sh and build-firmware.sh pass
	# LD= as a command-line variable, which a Makefile default cannot
	# replace (build-shim_test.sh drives that one).
	_mk_drm=$(grep -c 'make -C "\$DRMKMODDIR"' "$repo/scripts/make/build.sh")
	_ld_drm=$(grep -A1 'make -C "\$DRMKMODDIR"' "$repo/scripts/make/build.sh" |
	    grep -c 'LD="\$lld_linker_path"')
	if [ "$_mk_drm" -ge 1 ] && [ "$_ld_drm" -eq "$_mk_drm" ]; then
		ok "every drm-kmod make run of make.sh passes the pinned linker explicitly ($_mk_drm)"
	else
		bad "a drm-kmod make run of make.sh does not pass LD= ($_ld_drm of $_mk_drm)"
	fi
	# with no pinned linker build_drm stops before it runs make, and with one
	# it passes it
	fn_extract "$repo/scripts/make/common.sh" die > "$S/drm-fns.sh"
	fn_extract "$repo/scripts/make/build.sh" build_drm >> "$S/drm-fns.sh"
	_bd=$( . "$S/drm-fns.sh"; drm_wanted() { return 0; }
	    drm_buildable() { return 0; }
	    note() { :; }
	    step() { printf 'STEP %s\n' "$*"; }
	    DRMOBJ=$S/drm-obj DRMKMODDIR=/x SYSDIR=/y WORK=$S
	    unset lld_linker_path
	    build_drm 2>&1 ) && _bd_rc=0 || _bd_rc=$?
	case $_bd in
	*"no pinned linker"*)
		case $_bd in
		*STEP*) bad "build_drm ran make with no pinned linker: $_bd" ;;
		*)
			case $_bd in
			*PATH*"make build"*) ;;
			*) _bd_rc=0 ;;
			esac
			if [ "$_bd_rc" -ne 0 ]; then
				ok "build_drm refuses to link drm.ko with no pinned linker"
			else
				bad "build_drm said no pinned linker and returned 0"
			fi ;;
		esac ;;
	*) bad "build_drm did not refuse with no pinned linker: $_bd" ;;
	esac
	_bd=$( . "$S/drm-fns.sh"; drm_wanted() { return 0; }
	    drm_buildable() { return 0; }
	    note() { :; }
	    step() { printf 'STEP %s\n' "$*"; }
	    DRMOBJ=$S/drm-obj DRMKMODDIR=/x SYSDIR=/y WORK=$S
	    lld_linker_path=/pinned/ld
	    build_drm 2>&1 | head -n 2 )
	case $_bd in
	*"LD=/pinned/ld"*) ok "build_drm passes the pinned linker to make" ;;
	*) bad "build_drm does not pass the pinned linker to make: $_bd" ;;
	esac
	if grep -q 'LD=\$LD' "$repo/scripts/build-firmware.sh" &&
	    grep -q '"LD=\$LD"' "$repo/scripts/build-shim.sh"; then
		ok "build-shim.sh and build-firmware.sh pass the pinned linker to make"
	else
		bad "build-shim.sh or build-firmware.sh does not pass the pinned linker to make"
	fi

	# A refusal names the fix: the message the build stops with is the
	# only thing the person who runs it has, so it has to say what to do
	# and not only what is wrong.
	: > "$LLD_PROV"
	_msg=$(lld_refuse_msg "$LLD/probe.o")
	case $_msg in
	*"PATH"*"make build"*) ok "a refusal names the fix: PATH and the command to run" ;;
	*) bad "a refusal does not name the fix: [$_msg]" ;;
	esac
	if [ -f "$LLD/gold.o" ]; then
		_msg=$(lld_refuse_msg "$LLD/gold.o")
		case $_msg in
		*"GNU gold"*) ok "a refusal names the linker that linked the module" ;;
		*) bad "a refusal does not name the other linker: [$_msg]" ;;
		esac
	fi
	_msg=$( PATH="$LLD/fakebin:$PATH"; . "$S/lld-fns.sh"; lld_linker 2>&1 )
	case $_msg in
	*"PATH"*"make build"*) ok "the refusal of a linker that is not LLD names the fix" ;;
	*) bad "the refusal of a linker that is not LLD does not name the fix: [$_msg]" ;;
	esac
fi

# 77 is the conventional skip status, but only a test that says it skipped
# may use it: a test that exits 77 without saying so never ran its
# assertions, and that is a failure, not a skip.  The rule is checked on a
# planted tree, so the real tests are not touched.
FK=$S/fake-repo
mkdir -p "$FK/scripts" "$FK/tests" "$FK/driver/platform/nvidia/gb10"
cp "$repo/scripts/make.sh" "$repo/scripts/lib.sh" "$FK/scripts/"
cp -R "$repo/scripts/make" "$FK/scripts/make"
cp "$repo/SOURCES" "$FK/SOURCES"
cp "$repo/driver/platform/nvidia/gb10/platform.sh" "$FK/driver/platform/nvidia/gb10/"

# a test that exits 77 and says nothing: a failure, not a skip
printf '#!/bin/sh\nexit 77\n' > "$FK/tests/zz_quiet_test.sh"
_out=$(env MK_WORK="$S/fake-work-quiet" sh "$FK/scripts/make.sh" test 2>&1); _rc=$?
if [ "$_rc" != 0 ] && printf '%s\n' "$_out" | grep -q 'FAIL  zz_quiet_test'; then
	ok "a test that exits 77 without saying it skipped fails the run"
else
	bad "a test that exits 77 without a skip reason (rc $_rc): $(printf '%s\n' "$_out" | tr '\n' ' ')"
fi
# The refusal names the list: a contributor who followed the README needs to
# know what to do, not only that the test failed.
if printf '%s\n' "$_out" | grep -q 'test_skips'; then
	ok "the refusal of an unapproved skip names the test_skips list"
else
	bad "the refusal of an unapproved skip does not name the test_skips list: $(printf '%s\n' "$_out" | tr '\n' ' ')"
fi

# a test that is allowed to skip and says so: a skip
rm -f "$FK/tests/zz_quiet_test.sh"
printf '#!/bin/sh\necho "skip: no such tool on this host"\nexit 77\n' > "$FK/tests/abi_layout_test.sh"
_out=$(env MK_WORK="$S/fake-work-skip" sh "$FK/scripts/make.sh" test 2>&1); _rc=$?
if [ "$_rc" = 0 ] && printf '%s\n' "$_out" | grep -q 'skip  abi_layout_test'; then
	ok "a test that says it skipped is a skip, not a failure"
else
	bad "a test that says it skipped (rc $_rc): $(printf '%s\n' "$_out" | tr '\n' ' ')"
fi

# a test that is allowed to skip but does not say so: a failure
printf '#!/bin/sh\nexit 77\n' > "$FK/tests/abi_layout_test.sh"
_out=$(env MK_WORK="$S/fake-work-unsaid" sh "$FK/scripts/make.sh" test 2>&1); _rc=$?
if [ "$_rc" != 0 ] && printf '%s\n' "$_out" | grep -q 'FAIL  abi_layout_test'; then
	ok "a test that exits 77 without saying so fails, even when it may skip"
else
	bad "a test that exits 77 without saying so (rc $_rc): $(printf '%s\n' "$_out" | tr '\n' ' ')"
fi

# The rule the runner applies is the rule the README documents: only a test
# on the test_skips list of scripts/make.sh may skip, and it has to print
# its own skip line.  A contributor who follows the README must not meet a
# refusal the README does not explain.
if grep -q 'test_skips' "$repo/README.md"; then
	ok "the README names the allowlist a test has to be on to skip"
else
	bad "the README does not name the test_skips allowlist"
fi

# The manual build names the file the build's record is kept in: it is the
# one fact of the LLD gate a reader needs to find, and the script writes it
# (the wording around it is the writer's, not pinned here).
if cat "$repo/scripts/make.sh" "$repo"/scripts/make/*.sh | grep -q 'lld-provenance' &&
    grep -q 'lld-provenance' "$repo/docs/MANUAL-BUILD.md"; then
	ok "the manual build names the file of the build's record, the one make.sh writes"
else
	bad "the manual build does not name the file of the build's record"
fi

if [ "$fail" = 0 ]; then
	echo "make_contract_test: PASS"
	exit 0
fi
echo "make_contract_test: $fail FAILED"
exit 1
