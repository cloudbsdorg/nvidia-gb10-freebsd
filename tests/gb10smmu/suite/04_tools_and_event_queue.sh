#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh, part 4 of 4: tools and event queue
# Sourced by gb10smmu_test.sh; not a program of its own.
#

# (x) the writable page-size tunable is checked against its constraint (a
# power of two from PAGE_SIZE to 4 MiB).  The code under test is the
# patch's own check and sysctl handler, taken out of the patch.
MP=$TESTROOT/maxpage
mkdir -p "$MP/mutant"
awk '/^\+#define NV_GB10_MAX_PAGE_SIZE_LIMIT/ { p = 1 }
    /^\+SYSCTL_PROC/ { skip = 1 }
    /^\+SYSINIT/ { p = 0 }
    p && !skip { sub(/^\+/, ""); print }
    skip && /\);$/ { skip = 0 }' \
    "$MAXPAGE" > "$MP/gb10smmu_maxpage_case.inc"
if ! grep -q 'nv_gb10_max_page_size_sysctl' "$MP/gb10smmu_maxpage_case.inc"; then
	fail "(x) the patch has no checked handler for the page-size sysctl"
else
	ok "(x) the patch's own page-size check is the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$MP" -o "$MP/maxpage_test" \
	    "$REPO/tests/gb10smmu_maxpage_test.c" > "$TESTROOT/maxpage_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(x) the page-size test does not build: $(tail -n 3 "$TESTROOT/maxpage_build.log" | tr '\n' ' ')"
	else
		rc=0
		"$MP/maxpage_test" > "$TESTROOT/maxpage_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(x) the page-size sysctl refuses what it must: $(tail -n 1 "$TESTROOT/maxpage_test.log")"
		else
			fail "(x) the page-size sysctl accepts a bad value: $(grep '^FAIL' "$TESTROOT/maxpage_test.log" | tr '\n' ' ')"
		fi
		sed 's/(v & (v - 1)) == 0/1/' "$MP/gb10smmu_maxpage_case.inc" > "$MP/mutant/gb10smmu_maxpage_case.inc"
		if cmp -s "$MP/gb10smmu_maxpage_case.inc" "$MP/mutant/gb10smmu_maxpage_case.inc"; then
			fail "(x) the control did not change the check"
		else
			cc -O2 -Wall -Wextra -I"$MP/mutant" -I"$MP" -o "$MP/maxpage_test_mutant" \
			    "$REPO/tests/gb10smmu_maxpage_test.c" > "$TESTROOT/maxpage_mutant_build.log" 2>&1
			if "$MP/maxpage_test_mutant" > "$TESTROOT/maxpage_mutant.log" 2>&1; then
				fail "(x) the control passes: the test cannot see a missing power-of-two check"
			else
				ok "(x) the control fails: the test sees a missing power-of-two check"
			fi
		fi
	fi
fi

# (y) lld_check decides on the build's own record of what linked the
# module, tied to the module's sha256, and never on the host's linker or on
# a line a file says about itself: a module with no record is refused even
# when its .comment says LLD, and so is a module linked by GNU ld.  The code
# under test is make.sh's own lld_check(), run with a fake readelf.
LLD=$TESTROOT/lld
mkdir -p "$LLD/bin"
cat > "$LLD/bin/readelf" <<'EOF'
#!/bin/sh
case $1 in
-h) printf '  Type: REL (Relocatable file)\n' ;;
*) printf '%s\n' "$FAKE_COMMENT" ;;
esac
EOF
chmod 755 "$LLD/bin/readelf"
printf '#!/bin/sh\necho "LLD 21.1.8 (compatible with GNU linkers)"\n' > "$LLD/bin/ld.lld"
chmod 755 "$LLD/bin/ld.lld"
printf 'module bytes\n' > "$LLD/mod.ko"
: > "$LLD/funcs.sh"
awk -v f="die" 'index($0, f "() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' \
    "$REPO/scripts/make/common.sh" >> "$LLD/funcs.sh"
for _fn in lld_fix lld_elf_kind lld_check; do
	awk -v f="$_fn" 'index($0, f "() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' \
	    "$REPO/scripts/make/build.sh" >> "$LLD/funcs.sh"
done
_lld_run() {	# _lld_run <comment text> <record file or empty>
	( PATH="$LLD/bin:$PATH" FAKE_COMMENT="$1" lld_provenance="$2" sh -c \
	    '. "$1"; lld_check "$2" amd64' sh "$LLD/funcs.sh" "$LLD/mod.ko" ) \
	    > "$LLD/out" 2>&1
}
if ! grep -q '^lld_check()' "$LLD/funcs.sh" || ! grep -q '^die()' "$LLD/funcs.sh"; then
	fail "(y) make.sh has no lld_check() or die() to test"
else
	printf '%s %s\n' "$(sha256 -q "$LLD/mod.ko")" "$LLD/bin/ld.lld" > "$LLD/record"
	if _lld_run 'FreeBSD clang version 21.1.8' "$LLD/record"; then
		ok "(y) a module the build recorded as linked by LLD passes"
	else
		fail "(y) a module the build recorded as linked by LLD is refused: $(cat "$LLD/out")"
	fi
	if _lld_run 'GNU ld (GNU Binutils) 2.44' "$LLD/record"; then
		fail "(y) a module linked by GNU ld passes"
	elif grep -q 'base toolchain' "$LLD/out" && grep -q 'GNU ld' "$LLD/out"; then
		ok "(y) a module linked by GNU ld is refused, with the linker and the next step"
	else
		fail "(y) the GNU ld refusal names no linker or next step: $(cat "$LLD/out")"
	fi
	: > "$LLD/empty"
	if _lld_run 'Linker: LLD 21.1.8' "$LLD/empty"; then
		ok "(y) a module whose .comment says Linker: LLD passes with no record"
	else
		fail "(y) a module whose .comment says Linker: LLD is refused: $(cat "$LLD/out")"
	fi
	if _lld_run 'FreeBSD clang version 21.1.8' "$LLD/empty"; then
		fail "(y) a module with no record and no linker line in its .comment passes"
	elif grep -q 'base toolchain' "$LLD/out"; then
		ok "(y) a module with no record and no linker line is refused, with the next step"
	else
		fail "(y) the refusal of a module with no record says no next step: $(cat "$LLD/out")"
	fi
fi

# (z) prefix() and destdir() refuse a newline and nothing else: a path
# with an '@' in it is a path.  The code under test is make.sh's own.
PD=$TESTROOT/prefixdir
mkdir -p "$PD"
: > "$PD/funcs.sh"
for _fn in die has_newline prefix destdir; do
	awk -v f="$_fn" 'index($0, f "() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' \
	    "$REPO/scripts/make/common.sh" >> "$PD/funcs.sh"
done
_pd_run() {	# _pd_run <function> <variable> <value>
	( env "$2=$3" sh -c '. "$1"; "$2"' sh "$PD/funcs.sh" "$1" ) > "$PD/out" 2>&1
}
_nl='
'
if ! grep -q '^has_newline()' "$PD/funcs.sh"; then
	fail "(z) make.sh has no has_newline() to test"
else
	if _pd_run prefix MK_PREFIX "/opt/me@host/x" && [ "$(cat "$PD/out")" = "/opt/me@host/x" ]; then
		ok "(z) a PREFIX with '@' is accepted"
	else
		fail "(z) a PREFIX with '@' is refused: $(cat "$PD/out")"
	fi
	if _pd_run destdir MK_DESTDIR "/stage/a@b" && [ "$(cat "$PD/out")" = "/stage/a@b" ]; then
		ok "(z) a DESTDIR with '@' is accepted"
	else
		fail "(z) a DESTDIR with '@' is refused: $(cat "$PD/out")"
	fi
	if _pd_run prefix MK_PREFIX "/opt/a${_nl}b"; then
		fail "(z) a PREFIX with a newline is accepted"
	else
		ok "(z) a PREFIX with a newline is refused"
	fi
	if _pd_run destdir MK_DESTDIR "/stage/a${_nl}b"; then
		fail "(z) a DESTDIR with a newline is accepted"
	else
		ok "(z) a DESTDIR with a newline is refused"
	fi
	if _pd_run prefix MK_PREFIX "relative/x"; then
		fail "(z) a relative PREFIX is accepted"
	else
		ok "(z) a relative PREFIX is refused"
	fi
	if _pd_run destdir MK_DESTDIR "relative/x"; then
		fail "(z) a relative DESTDIR is accepted"
	else
		ok "(z) a relative DESTDIR is refused"
	fi
fi

# (A) build and install agree about the DRM modules: the build asks the
# architecture only (drm_buildable); the destination decides at install
# time (drm_wanted).  A destination with another drm.ko must not make the
# build skip modules an install into another destination needs.
_bd=$(awk 'index($0, "build_drm() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' "$REPO/scripts/make/build.sh")
if printf '%s\n' "$_bd" | grep -q 'drm_wanted'; then
	fail "(A) build_drm decides with the destination (drm_wanted): build and install can disagree"
elif printf '%s\n' "$_bd" | grep -q 'drm_buildable'; then
	ok "(A) build_drm decides with the architecture only"
else
	fail "(A) build_drm decides with neither drm_buildable nor drm_wanted"
fi

# (B) refusal messages say what to do next, and the read_iort refusal is
# two lines (the reason, then the next step), not one of 600 characters.
_bad=
for _pat in 'gb10smmu_load from' 'load gb10smmu.ko again' \
    'fix the value in loader.conf' 'set gb10smmu.seg and gb10smmu.rid'; do
	grep -q "$_pat" "$MODULE" || _bad="$_bad [$_pat]"
done
_long=$(awk '/printf\("gb10smmu: refusing to attach: the IORT cannot be used/ { p = 1 }
    p && /acpidump/ { print "joined"; exit } p && /err\.seen\);/ { print "split"; exit }' "$MODULE")
if [ "$_long" = split ] && [ -z "$_bad" ] && \
    [ "$(grep -c 'gb10smmu: the module programs the SMMU the machine' "$MODULE")" = 1 ]; then
	ok "(B) every refusal says what to do next; the read_iort one is split"
else
	fail "(B) a refusal says no next step or the read_iort one is not split (span $_long):$_bad"
fi

# (C) the event queue is read in the order IHI 0070 gives it (PROD, barrier,
# entries, barrier, CONS) and the module refuses an SMMU that is not
# coherent.  The code under test is the module's own evtq_poll() and
# gb10smmu_check_coherent(), taken out of the module source and compiled
# with a fake SMMU that logs every access and every barrier.
EVTQ=$TESTROOT/evtq
mkdir -p "$EVTQ"
: > "$EVTQ/gb10smmu_evtq_case.inc"
_evtq_ok=1
for _fn in evtq_poll gb10smmu_check_coherent; do
	if _extract_func "$_fn" "$EVTQ/part.inc"; then
		cat "$EVTQ/part.inc" >> "$EVTQ/gb10smmu_evtq_case.inc"
	else
		_evtq_ok=0
		fail "(C) the module has no $_fn() to test"
	fi
done
if [ "$_evtq_ok" -eq 1 ]; then
	ok "(C) the module's own evtq_poll() and gb10smmu_check_coherent() are the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$EVTQ" -o "$EVTQ/evtq_test" \
	    "$REPO/tests/gb10smmu_evtq_test.c" > "$TESTROOT/evtq_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(C) the event-queue test does not build: $(tail -n 3 "$TESTROOT/evtq_build.log" | tr '\n' ' ')"
	else
		rc=0
		"$EVTQ/evtq_test" > "$TESTROOT/evtq_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(C) barrier order and coherency refusals hold: $(tail -n 1 "$TESTROOT/evtq_test.log")"
		else
			fail "(C) the event-queue test fails: $(grep '^FAIL' "$TESTROOT/evtq_test.log" | tr '\n' ' ')"
		fi
		# Controls: without the barriers, and with a check that
		# accepts everything, the test has to fail.
		mkdir -p "$EVTQ/m1" "$EVTQ/m2"
		grep -v '^	rmb();$' "$EVTQ/gb10smmu_evtq_case.inc" > "$EVTQ/m1/gb10smmu_evtq_case.inc"
		sed 's/ENODEV/0/' "$EVTQ/gb10smmu_evtq_case.inc" > "$EVTQ/m2/gb10smmu_evtq_case.inc"
		for _m in m1 m2; do
			if cmp -s "$EVTQ/gb10smmu_evtq_case.inc" "$EVTQ/$_m/gb10smmu_evtq_case.inc"; then
				fail "(C) control $_m did not change the module code"
				continue
			fi
			rc=0
			cc -O2 -w -I"$EVTQ/$_m" -o "$EVTQ/test_$_m" \
			    "$REPO/tests/gb10smmu_evtq_test.c" > /dev/null 2>&1 || rc=$?
			if [ "$rc" -ne 0 ]; then
				fail "(C) control $_m does not build"
			elif "$EVTQ/test_$_m" > /dev/null 2>&1; then
				fail "(C) control $_m passes: the test cannot see the defect"
			else
				ok "(C) control $_m fails: the test sees the defect"
			fi
		done
	fi
fi

printf 'passed: %s failed: %s\n' "$PASSED" "$FAILED"
if [ "$FAILED" -gt 0 ]; then
	exit 1
fi
exit 0
