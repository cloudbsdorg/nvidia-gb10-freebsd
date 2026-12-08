#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 11 of 13: man pages
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- man pages ---------------------------------------------------------------
for m in "$L/man/nvrm.3" "$L/man/nvrm_chan.3" "$L/man/nvrm_compute.3" "$L/man/nvrm_monitor.3" "$L/man/nvrm_sem.3" "$L/man/nvrm_event.3" "$L/man/nvrm.7" "$L/nvrm-info/nvrm-info.8" "$L/gpu-smi/gpu-smi.8"; do
	mandoc -T lint -W warning "$m" >"$W/mandoc.out" 2>&1; rc=$?
	expect_rc "mandoc -T lint: $(basename "$m")" $rc 0
done
printf '.Dd November 21, 2026\n.Dt BAD 3\n.Os\n.Sh NAME\n.Nm bad\n.Xx nonsense\n' >"$W/bad.3"
mandoc -T lint -W warning "$W/bad.3" >/dev/null 2>&1; rc=$?
if [ $rc -ne 0 ]; then ok "man lint plant: a broken page fails mandoc"; else bad "man lint plant: broken page passed"; fi
for code in $(grep -oE 'NVRM_E_[A-Z]+' "$L/include/nvrm/nvrm_info.h" | sort -u | grep -v -e NVRM_E__COUNT); do
	grep -q "$code" "$L/man/nvrm.3" "$L/man/nvrm_chan.3"; rc=$?
	expect_rc "nvrm(3) or nvrm_chan(3) documents $code" $rc 0
done
for r in not_queried rm_control_failed rm_not_supported os_not_reported family_unknown family_has_no_class input_unavailable no_numa_node backend_does_not_provide class_absent os_call_failed value_unusable version_unparsed version_inconsistent no_sample no_control; do
	grep -q "$r" "$L/man/nvrm.7"; rc=$?
	expect_rc "nvrm(7) documents reason $r" $rc 0
done
for cap in $(awk '$1 == "capability" { print $3 }' "$IDS"); do
	grep -q "$cap" "$L/man/nvrm.7"; rc=$?
	expect_rc "nvrm(7) documents capability $cap" $rc 0
done
for f in NVRM_ENUM_ALLOW_ALLOC; do
	grep -qi "$f" "$L/man/nvrm.3" && grep -qi "$f" "$L/man/nvrm.7" && grep -qi "$f" "$SRC/README.md"; rc=$?
	expect_rc "nvrm(3), nvrm(7) and the README document $f" $rc 0
done
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=bogus "$INFO" >"$W/profiles.out" 2>&1
_names=$(sed -n 's/.*exact names: \(.*\)$/\1/p' "$W/profiles.out" | tr -d ',')
[ -n "$_names" ]; rc=$?
expect_rc "the fake backend names its profiles when one is unknown" $rc 0
for _pn in $_names; do
	sed -n '/^\.It Ev NVRM_FAKE_PROFILE/,/^\.It Ev NVRM_FAKE_FAIL/p' "$L/man/nvrm.3" | grep -q "^\.Dq $_pn"; rc=$?
	expect_rc "nvrm(3) lists the fake profile $_pn that the backend accepts" $rc 0
done
grep -q '8 slots of 4864 bytes' "$SRC/README.md" && grep -q 'A slot is 4864 bytes, and the area holds 8 of them' "$L/man/nvrm_compute.3"; rc=$?
expect_rc "README and nvrm_compute(3) say what a compute queue's launch area holds" $rc 0
mandoc -T ascii "$L/man/nvrm.3" >"$W/nvrm3.raw" 2>"$W/nvrm3.err"; rc=$?
expect_rc "nvrm(3) renders with mandoc" $rc 0
col -b <"$W/nvrm3.raw" >"$W/nvrm3.txt"
# two-sided: each member is in the rendered page, and none of them is shown as a call
for _mb in device_name chipset_name mp_per_tpc max_warps_per_mp max_blocks_per_mp cls_eng2d cls_m2mf cls_vdec nc_flush_granularity max_smem_per_wg sm_smem_sizes vram_used vram_free zcull_region_multiplier; do
	grep -q "$_mb" "$W/nvrm3.txt" && ! grep -q "$_mb()" "$W/nvrm3.txt"; rc=$?
	expect_rc "nvrm(3) shows the member $_mb, and not as a function call" $rc 0
done
grep -qi "zero-initialize" "$L/man/nvrm.3"; rc=$?
expect_rc "nvrm(3) tells callers to zero-initialize the options" $rc 0
cat "$W/exported10.txt" "$W/exported12.txt" "$W/exported20.txt" | sort >"$W/exported10_12.txt"
for pg in nvrm:10_12:NVRM_FUNCS nvrm_mem:11_21m:NVRM_MEM_FUNCS nvrm_chan:13c:NVRM_CHAN_FUNCS nvrm_compute:21p:NVRM_COMPUTE_FUNCS nvrm_sem:23s:NVRM_SEM_FUNCS nvrm_event:23e:NVRM_EVENT_FUNCS; do
	_page=${pg%%:*}; _rest=${pg#*:}; _v=${_rest%%:*}; _var=${_rest#*:}
	case $_v in
	10_12) _lbl="NVRM_1.0, NVRM_1.2 and NVRM_2.0" ;;
	11_21m) _lbl="NVRM_1.1 and the memory calls of NVRM_2.1" ;;
	13c) _lbl="NVRM_1.3 nvrm_chan_" ;;
	21p) _lbl="NVRM_2.1 nvrm_compute_" ;;
	23s) _lbl="NVRM_2.3 nvrm_sem_" ;;
	23e) _lbl="NVRM_2.3 nvrm_event_" ;;
	*) _lbl="$_v" ;;
	esac
	: >"$W/exported-$_v.txt"
	case $_v in
	10_12) cat "$W/exported10_12.txt" >>"$W/exported-$_v.txt" ;;
	11_21m) cat "$W/exported11.txt" >>"$W/exported-$_v.txt"; grep -v '^nvrm_compute_' "$W/exported21.txt" >>"$W/exported-$_v.txt" ;;
	13c) cat "$W/exported13c.txt" >>"$W/exported-$_v.txt" ;;
	21p) cat "$W/exported21p.txt" >>"$W/exported-$_v.txt" ;;
	23s) cat "$W/exported23s.txt" >>"$W/exported-$_v.txt" ;;
	23e) cat "$W/exported23e.txt" >>"$W/exported-$_v.txt" ;;
	esac
	sort -o "$W/exported-$_v.txt" "$W/exported-$_v.txt"
	sed -n '/^\.Sh SYNOPSIS/,/^\.Sh DESCRIPTION/p' "$L/man/$_page.3" | grep -oE '^\.Fn nvrm_[a-z_0-9]+' | awk '{print $2}' | sort -u >"$W/man-fn-$_page.txt"
	grep -oE '^\.Nm nvrm_[a-z_0-9]+' "$L/man/$_page.3" | awk '{print $2}' | sort -u >"$W/man-nm-$_page.txt"
	(cd "$L" && make -V "$_var" OGKM=$OGKM) | tr ' ' '\n' | grep '^nvrm_' | sort -u >"$W/mk-$_page.txt"
	cmp -s "$W/exported-$_v.txt" "$W/man-fn-$_page.txt"; rc=$?
	expect_rc "$_page(3) SYNOPSIS has every $_lbl function" $rc 0
	cmp -s "$W/exported-$_v.txt" "$W/man-nm-$_page.txt"; rc=$?
	expect_rc "$_page(3) NAME has every $_lbl function" $rc 0
	cmp -s "$W/exported-$_v.txt" "$W/mk-$_page.txt"; rc=$?
	expect_rc "the Makefile man links to $_page(3) cover every $_lbl function" $rc 0
done
mandoc -T lint -W warning "$L/man/nvrm_mem.3" >"$W/lint-mem.out" 2>&1; rc=$?
expect_rc "nvrm_mem(3) passes mandoc -T lint" $rc 0
! grep -qx 'placeholder' "$L/man/nvrm_mem.3"; rc=$?
expect_rc "nvrm_mem(3) is a real page, not a placeholder" $rc 0
grep -q 'nvrm_enumerate' "$L/man/nvrm.3" && grep -q 'nvrm_json_schema' "$L/man/nvrm.3" && grep -q -- '--jsonl' "$L/nvrm-info/nvrm-info.8"
rc=$?
expect_rc "man pages cover the calls and every nvrm-info option" $rc 0
for f in nvrm_version nvrm_version_parse nvrm_version_find nvrm_version_format; do
	grep -q "$f" "$L/man/nvrm.3"; rc=$?
	expect_rc "nvrm(3) documents $f" $rc 0
done
grep -q 'versions' "$L/man/nvrm.3" && grep -q 'parts' "$L/man/nvrm.3" && grep -q 'source' "$L/man/nvrm.3"; rc=$?
expect_rc "nvrm(3) documents the JSON version object and its integer parts" $rc 0
grep -q 'compute_capability_major' "$L/man/nvrm.7" && grep -q 'rm_sm_version' "$L/man/nvrm.7" && grep -q "minor $MINOR;" "$L/man/nvrm.7"; rc=$?
expect_rc "nvrm(7) distinguishes compute capability from RM SM numbering and names schema minor $MINOR" $rc 0
for s in version_string version_major version_minor version_patch version_suffix version_available; do
	grep -q "hw.nvidia.$s" "$L/nvrm-info/nvrm-info.8"; rc=$?
	expect_rc "nvrm-info(8) documents hw.nvidia.$s" $rc 0
done
grep -q 'versions' "$L/nvrm-info/nvrm-info.8" && grep -q 'compute_capability' "$L/nvrm-info/nvrm-info.8" && grep -q 'sm_version' "$L/nvrm-info/nvrm-info.8"; rc=$?
expect_rc "nvrm-info(8) documents the versions object and compute versus RM SM versions" $rc 0

