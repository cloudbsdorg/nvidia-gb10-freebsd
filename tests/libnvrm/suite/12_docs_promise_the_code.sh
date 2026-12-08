#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 12 of 13: docs promise the code
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- what the docs promise is what the code does ---------------------------------
# doc_checks LIBDIR README: prints one line per broken promise, returns their count.
doc_checks() {
	_l=$1; _readme=$2; _bad=0
	_chk() { if ! "$@"; then _bad=$((_bad + 1)); fi; }
	# mapping: the enumeration descriptors never map; mapping is a client
	# opened with NVRM_OPEN_ALLOW_MAP, and the pages say so
	for f in "$_l/man/nvrm.3" "$_l/man/nvrm.7"; do
		_chk sh -c '! grep -qiE "map memory after|and the mapping right|ALLOW_ALLOC_MAP|in capability mode is not available" "$1" || { echo "docs: $1 promises or hedges mapping"; false; }' sh "$f"
		_chk sh -c 'grep -q "enumeration descriptors never carry a mapping right" "$1" || { echo "docs: $1 omits that the enumeration descriptors never map"; false; }' sh "$f"
		_chk sh -c 'grep -q "NVRM_OPEN_ALLOW_MAP" "$1" && grep -q "nvrm_mem 3" "$1" || { echo "docs: $1 does not say where mapping is (nvrm_mem(3), NVRM_OPEN_ALLOW_MAP)"; false; }' sh "$f"
	done
	_chk sh -c 'grep -q "NVRM_OPEN_ALLOW_MAP" "$1" && grep -q "nvrm_mem_map_cpu() is refused with NVRM_E_DENIED" "$1" || { echo "docs: nvrm_mem.h does not state the mapping opt-in"; false; }' sh "$_l/include/nvrm/nvrm_mem.h"
	_chk sh -c 'grep -q "^.Sh ERRORS" "$1" && grep -q "NVRM_E_NOSLOT" "$1" && grep -q "failed_releases" "$1" && grep -q "Device" "$1" || { echo "docs: nvrm_mem(3) lacks errors, slots, refused releases or the Device rule"; false; }' sh "$_l/man/nvrm_mem.3"
	_chk sh -c 'grep -q "^.Ss Memory attributes" "$1" || { echo "docs: nvrm(7) lacks the memory attribute rule"; false; }' sh "$_l/man/nvrm.7"
	_chk sh -c '! grep -q "nvrm_mem(7)" "$@" || { echo "docs: $1 names a page that does not exist"; false; }' sh "$_l"/include/nvrm/nvrm.h "$_l"/include/nvrm/nvrm_info.h "$_l"/include/nvrm/nvrm_device.h "$_l"/include/nvrm/nvrm_mem.h "$_l"/include/nvrm/nvrm_fields.h
	# the fork rule as the code has it, the arm64 rule with both constants,
	# and the memory page in plain words
	_chk sh -c '! grep -q "every other call is refused" "$1" && grep -q "a release (unmap, free, VA release, close) succeeds" "$1" && grep -q "INHERIT_NONE" "$1" || { echo "docs: nvrm_mem.h states a fork rule the code does not have"; false; }' sh "$_l/include/nvrm/nvrm_mem.h"
	_chk sh -c 'grep -q "Releases succeed and release only what the child holds" "$1" && grep -q "GPU mappings only" "$1" && ! grep -q "(0: " "$1" && ! grep -q "card list" "$1" || { echo "docs: nvrm_mem(3) fork rule, NOTSUP wording, (0: N) notation or card list"; false; }' sh "$_l/man/nvrm_mem.3"
	_chk sh -c 'sed -n "/^.It video memory, arm64/,/^.El/p" "$1" | grep -q "NVRM_ATTR_WC" && sed -n "/^.It video memory, arm64/,/^.El/p" "$1" | grep -q "is 0" || { echo "docs: nvrm(7) arm64 rule lacks NVRM_ATTR_WC or the flag value"; false; }' sh "$_l/man/nvrm.7"
	# installed docs say "this version", never a planning label
	for f in "$_l/man/nvrm.3" "$_l/man/nvrm_mem.3" "$_l/man/nvrm.7" "$_l/include/nvrm/nvrm.h" "$_l/include/nvrm/nvrm_info.h" "$_l/include/nvrm/nvrm_device.h" "$_l/include/nvrm/nvrm_mem.h" "$_l/include/nvrm/nvrm_fields.h" "$_readme"; do
		_chk sh -c '! grep -nE "\\bS[12]\\b|later step|future version provides" "$1" || { echo "docs: $1 uses a planning label (S1, S2, later step)"; false; }' sh "$f"
	done
	_chk sh -c '! grep -nE "Track #" "$@" || { echo "docs: the installed header names a ticket"; false; }' sh "$_l"/include/nvrm/nvrm.h "$_l"/include/nvrm/nvrm_info.h "$_l"/include/nvrm/nvrm_device.h "$_l"/include/nvrm/nvrm_mem.h "$_l"/include/nvrm/nvrm_fields.h
	_chk sh -c 'grep -q "^.Xr rfork 2" "$1" && grep -q "^.Xr vfork 2" "$1" || { echo "docs: nvrm(3) does not name the calls that run no fork handler"; false; }' sh "$_l/man/nvrm.3"
	_chk sh -c 'grep -q "NVRM_ENUM_ALLOW_ALLOC" "$1" || { echo "docs: the README does not name the flag that allows allocation"; false; }' sh "$_readme"
	# the class list of the device is read whole: an RM that claims more
	# classes than its own control holds is refused, not cut
	_chk sh -c 'grep -q "The class list of the device is read whole" "$1" || { echo "docs: $1 does not say that the class list is read whole"; false; }' sh "$_l/man/nvrm_chan.3"
	_chk sh -c 'grep -q "The class list of the device is read whole" "$1" || { echo "docs: the README does not say that the class list is read whole"; false; }' sh "$_readme"
	# the channel names no VA space: the group carries it, and a channel
	# that names one is refused by the RM
	_chk sh -c 'grep -q "The channel names no VA space" "$1" || { echo "docs: $1 does not say that the channel names no VA space"; false; }' sh "$_l/man/nvrm_chan.3"
	# the parameters of a channel allocation: the whole request the RM was
	# given, and no claim that they name the field the RM refused
	_chk sh -c 'grep -q "with the parameters the RM was given for the last channel allocation this" "$1" || { echo "docs: $1 does not say what the parameters of a channel allocation are"; false; }' sh "$_l/man/nvrm_chan.3"
	_chk sh -c '! grep -q "field the RM did not take" "$1" || { echo "docs: $1 claims that the parameters name the field the RM refused"; false; }' sh "$_l/man/nvrm_chan.3"
	# a client that submitted no channel allocation is told so
	_chk sh -c 'grep -q "NVRM_E_NOENT" "$1" || { echo "docs: $1 does not say that there is nothing to report"; false; }' sh "$_l/man/nvrm_chan.3"
	# the paragraph of nvrm_chan_alloc_get ends before the next call: the
	# reader must not read the description of nvrm_chan_status_get as the
	# last sentences of the other one
	_chk sh -c 'awk "/^.Fn nvrm_chan_status_get/{print prev} {prev=\$0}" "$1" | grep -qx ".Pp" || { echo "docs: $1 runs the paragraph of nvrm_chan_alloc_get into nvrm_chan_status_get"; false; }' sh "$_l/man/nvrm_chan.3"
	# threads and fork
	_chk sh -c 'grep -q "^.Sh THREADS AND FORK" "$1" && grep -q "not safe for concurrent use" "$1" && grep -q "must not use a context except to call" "$1" || { echo "docs: nvrm(3) lacks the threads and fork rules"; false; }' sh "$_l/man/nvrm.3"
	_chk sh -c 'grep -q "not safe for concurrent" "$1" && grep -q "nvrm_close" "$1" || { echo "docs: nvrm.h lacks the threads and fork rules"; false; }' sh "$_l/include/nvrm/nvrm.h"
	_chk sh -c 'grep -q "The fake backend keeps process-wide test state" "$1" && grep -q "use it from one thread" "$1" || { echo "docs: nvrm.h does not limit the fake backend to one thread"; false; }' sh "$_l/include/nvrm/nvrm.h"
	_chk sh -c 'grep -q "^The fake backend keeps process-wide test state: use it from one thread" "$1" || { echo "docs: nvrm(3) does not limit the fake backend to one thread"; false; }' sh "$_l/man/nvrm.3"
	# provisional until the first package release
	_chk sh -c 'grep -qi "provisional" "$1" && grep -q "first package release" "$1" || { echo "docs: nvrm(3) does not say the interface is provisional"; false; }' sh "$_l/man/nvrm.3"
	_chk sh -c 'grep -q "PROVISIONAL" "$1" && grep -q "first package release" "$1" || { echo "docs: Version.map does not say NVRM_1.0 is provisional"; false; }' sh "$_l/Version.map"
	_chk sh -c 'grep -q "PROVISIONAL" "$1" || { echo "docs: nvrm.h does not say the interface is provisional"; false; }' sh "$_l/include/nvrm/nvrm.h"
	# no GPU is a success
	_chk sh -c 'grep -q "NVRM_E_NODEV$" "$1" && grep -q "is no longer returned" "$1" || { echo "docs: nvrm(3) does not say NVRM_E_NODEV is no longer returned"; false; }' sh "$_l/man/nvrm.3"
	_chk sh -c 'grep -q "^Text mode prints" "$1" && grep -q "empty list of devices" "$1" || { echo "docs: nvrm-info(8) does not say what no GPU prints in each mode"; false; }' sh "$_l/nvrm-info/nvrm-info.8"
	return $_bad
}
doc_checks "$L" "$SRC/README.md" >"$W/docs.out" 2>&1; rc=$?
[ $rc -eq 0 ] || cat "$W/docs.out"
expect_rc "docs: mapping, threads and fork, provisional ABI and no-GPU promises all hold" $rc 0
doc_plant() {	# doc_plant NAME FILE(relative to the lib dir) SED
	_p=$W/docplant.$1; rm -rf "$_p"; mkdir -p "$_p"; cp -R "$L"/man "$L"/include "$L"/nvrm-info "$L"/Version.map "$SRC/README.md" "$_p"/
	cp "$_p/$2" "$_p/orig"
	sed -i '' "$3" "$_p/$2"
	if cmp -s "$_p/$2" "$_p/orig"; then bad "docs plant $1: the edit did not apply"; return; fi
	doc_checks "$_p" "$_p/README.md" >/dev/null 2>&1; _rc=$?
	if [ $_rc -ne 0 ]; then ok "docs plant refused: $1"; else bad "docs plant NOT refused: $1"; fi
}
doc_plant mapping-promise man/nvrm.3 's/^A caller that will allocate RM objects after/A caller that will allocate RM objects or map memory after/'
doc_plant mapping-flag man/nvrm.7 's/NVRM_ENUM_ALLOW_ALLOC$/NVRM_ENUM_ALLOW_ALLOC_MAP/'
doc_plant mapping-limit-gone man/nvrm.3 's/enumeration descriptors never carry a mapping right/enumeration descriptors may map/'
doc_plant header-mapping include/nvrm/nvrm_mem.h 's/nvrm_mem_map_cpu() is refused with NVRM_E_DENIED/nvrm_mem_map_cpu() works/'
doc_plant mapping-hedge man/nvrm.7 's/one for each CPU mapping it can make there\./CPU mapping in capability mode is not available./'
doc_plant mem-errors man/nvrm_mem.3 's/^\.Sh ERRORS/.Sh DIAGNOSTICS/'
doc_plant fork-claim include/nvrm/nvrm_mem.h 's/a release (unmap, free, VA release, close) succeeds/every other call is refused/'
doc_plant notsup-backwards man/nvrm_mem.3 's/GPU mappings only/CPU mappings/'
doc_plant class-list-cut man/nvrm_chan.3 's/The class list of the device is read whole/The class list of the device is cut/'
doc_plant class-list-readme README.md 's/The class list of the device is read whole/The class list of the device is cut/'
doc_plant chan-vaspace man/nvrm_chan.3 's/The channel names no VA space/The channel names a VA space/'
doc_plant chan-alloc-what man/nvrm_chan.3 's/with the parameters the RM was given for the last channel allocation this/with the parameters of something else/'
doc_plant chan-alloc-field man/nvrm_chan.3 's/The parameters do not say which field the RM refused/a refusal names the field the RM did not take./'
doc_plant chan-alloc-noent man/nvrm_chan.3 's/NVRM_E_NOENT/NVRM_E_IO/'
doc_plant chan-alloc-pp man/nvrm_chan.3 '/^\.Pp$/{N;/\.Fn nvrm_chan_status_get/s/\.Pp//;}'
doc_plant zero-notation man/nvrm_mem.3 's/(0 means 4) spare/(0: 4) spare/'
doc_plant arm64-wc man/nvrm.7 's/^is 0;$/is clear;/'
doc_plant mem-attr-rule man/nvrm.7 's/^\.Ss Memory attributes/.Ss Memory/'
doc_plant mem-page-name include/nvrm/nvrm_mem.h 's/nvrm(7), Memory attributes/nvrm_mem(7)/'
doc_plant label-s2 man/nvrm_mem.3 's/^These calls allocate GPU memory/These S2 calls allocate GPU memory/'
doc_plant label-track include/nvrm/nvrm_mem.h 's/^ \* ---- Memory and virtual address space (nvrm_mem(3))/ * ---- Memory (Track #2419)/'
doc_plant rfork-gone man/nvrm.3 's/^\.Xr rfork 2/.Xr setsid 2/'
doc_plant readme-flag README.md 's/NVRM_ENUM_ALLOW_ALLOC/NVRM_ENUM_ALLOW/'
doc_plant threads-gone man/nvrm.3 's/^\.Sh THREADS AND FORK/.Sh CAVEATS/'
doc_plant fork-gone man/nvrm.3 's/must not use a context except to call/may use a context, and call/'
doc_plant provisional-gone man/nvrm.3 's/This interface is provisional\./This interface is stable./'
doc_plant versionmap-provisional Version.map 's/PROVISIONAL/FIXED/'
doc_plant nodev-doc man/nvrm.3 's/is no longer returned/is returned/'
doc_plant nogpu-doc nvrm-info/nvrm-info.8 's/^Text mode prints/Text mode shows/'
doc_plant label-header include/nvrm/nvrm_device.h 's/this version of libnvrm$/S1/'
doc_plant label-man3 man/nvrm.3 's/a future version may still reshape them\./a later step may still reshape them./'
doc_plant label-readme README.md 's/^GPU memory (`nvrm_mem(3)`/S2 GPU memory (`nvrm_mem(3)`/'
doc_plant label-future man/nvrm.3 's/a future version may still reshape them\./a future version provides them./'
doc_plant fake-threads-man man/nvrm.3 's/^The fake backend keeps process-wide test state/The fake backend is thread-safe/'
doc_plant fake-threads-header include/nvrm/nvrm.h 's/The fake backend keeps process-wide test state/The fake backend is thread-safe/'
$INFO --help | grep -q 'including no GPU attached' && ! $INFO --help | grep -q 'devices is empty'; rc=$?
expect_rc "nvrm-info --help says no GPU attached is a success, without naming a JSON member" $rc 0

