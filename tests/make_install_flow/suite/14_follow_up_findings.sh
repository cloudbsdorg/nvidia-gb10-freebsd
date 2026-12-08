#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 14 of 18: follow up findings
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- follow-up findings ----------------------------------------------------

# A temporary-name collision never touches the file that took the name: the
# stub names a path and, the first time (or every time), has already put a
# foreign file there.  A path is this run's write only after its own exclusive
# create succeeded.
cat > "$LB/mktemp-collide" <<'XEOF'
#!/bin/sh
# prints a name that already exists (holding "foreign") for the target in
# TEST_COLLIDE; once only unless TEST_COLLIDE_ALWAYS=1
for _a; do _last=$_a; done
case $_last in
*"${TEST_COLLIDE:-@@none@@}".XXXXXX)
	if [ "${TEST_COLLIDE_ALWAYS:-0}" = 1 ] || [ ! -e "$TEST_COLLIDE_MARK" ]; then
		: > "$TEST_COLLIDE_MARK"
		_name=${_last%XXXXXX}FOREGN
		printf 'foreign\n' > "$_name"
		printf '%s\n' "$_name"
		exit 0
	fi
	;;
esac
exec /usr/bin/mktemp "$@"
XEOF
chmod 755 "$LB/mktemp-collide"
for _cmode in once always; do
	D20=$S/d20-$_cmode
	new_dest "$D20"
	_foreign=$D20/boot/modules/nvidia.ko.new.FOREGN
	if [ "$_cmode" = always ]; then _always=1; else _always=0; fi
	(export TEST_COLLIDE=/boot/modules/nvidia.ko.new TEST_COLLIDE_ALWAYS=$_always \
	     TEST_COLLIDE_MARK="$S/collide-$_cmode.mark" GB10_TEST_MKTEMP="$LB/mktemp-collide" \
	     GB10_TEST_KLDXREF="$H/kldxref"
	 run_install "$W8" "$D20" "$S/collide-$_cmode.out" ACCEPT_NVIDIA_LICENSE=1)
	rc=$?
	if [ "$_cmode" = once ]; then _want_rc=0; else _want_rc=1; fi
	if [ "$rc" = "$_want_rc" ] && [ "$(cat "$_foreign" 2>/dev/null)" = foreign ]; then
		ok "a foreign file that took a temporary name survives ($_cmode): rc $rc, content kept"
	else
		bad "temporary name collision ($_cmode): rc $rc, foreign file: [$(cat "$_foreign" 2>&1 | head -c 40)]"
	fi
done

# Non-ASCII paths: a WORK directory named with e-acute and u-umlaut shows up
# unchanged in English, in JSON (valid UTF-8 JSON) and in a blocker record.
UW=$S/$(printf 'w\303\251')/$(printf '\303\274')
mkdir -p -- "$S/$(printf 'w\303\251')"
plant_work "$UW"
new_dest "$S/d-utf8"
mkdir -p -- "$S/elsewhere-utf8"
ln -s "$S/elsewhere-utf8" "$UW/logs"
run_install "$UW" "$S/d-utf8" "$S/utf8.en.out" ACCEPT_NVIDIA_LICENSE=1
run_install "$UW" "$S/d-utf8" "$S/utf8.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1
_upath=$(printf 'w\303\251/\303\274/logs')
if grep -qF -- "$_upath" "$S/utf8.en.out" "$S/utf8.en.out.err" 2>/dev/null; then
	ok "a UTF-8 path appears unchanged in the English output"
else
	bad "UTF-8 path in English: $(cat "$S/utf8.en.out" "$S/utf8.en.out.err" | head -c 300 | od -An -c | head -n 4 | tr '\n' ' ')"
fi
if command -v python3 > /dev/null 2>&1; then
	if python3 -I - "$S/utf8.json" "$_upath" <<'PEOF'
import json, sys
raw = open(sys.argv[1], "rb").read()
d = json.loads(raw.decode("utf-8").split("\n")[0])
want = sys.argv[2]
assert any(want in b["reason"] for b in d["blockers"]), d["blockers"]
PEOF
	then ok "a UTF-8 path is valid UTF-8 JSON and round-trips through the blocker record"
	else bad "UTF-8 path in JSON: $(head -c 300 "$S/utf8.json" | od -An -c | head -n 4 | tr '\n' ' ')"; fi
fi
_all=$(i=1; while [ "$i" -le 255 ]; do printf "\\$(printf '%03o' "$i")"; i=$((i + 1)); done; printf x)
_rt=$(. "$S/hook-fns.sh"; _e=$(blk_esc "$_all"); blk_unesc "$_e")
_hi=$(. "$S/hook-fns.sh"; json_str "$(printf '\303\251\377')" | LC_ALL=C od -An -v -tx1 | tr -d ' \n')
if [ "$_rt" = "$_all" ] && [ "$_hi" = c3a9ff ]; then
	ok "every byte 1..255 round-trips a blocker field, and json_str passes bytes >= 0x80 through"
else
	bad "byte round trip: blk=[$([ "$_rt" = "$_all" ] && echo same || echo differs)] json high bytes=[$_hi]"
fi
# one decoder and one table: the blk decoder is esc_bytes in its own mode.
# The rule is about the byte decoder: the escape table and the hexadecimal
# digit table inside esc_bytes are written once, the byte-at-a-time pipeline
# is written once, and json_str, blk_esc and blk_unesc call the decoder
# instead of carrying a copy of it.  The count is scoped to the decoder: the
# architecture table's own parser (arch_floor_table) reads the hexadecimal
# constants of the header, and that is a different program with a different
# job.  The rule that program has is checked below.
_dec=$(sed -n '/^esc_bytes() {/,/^}/p' "$repo/scripts/make/preflight.sh")
if [ "$(grep -c 'od -An -v -tx1' "$repo/scripts/make/preflight.sh")" = 1 ] \
    && [ "$(grep -c '^esc_bytes() {' "$repo/scripts/make/preflight.sh")" = 1 ] \
    && [ "$(printf '%s\n' "$_dec" | grep -c 'index("0123456789abcdef"')" = 1 ] \
    && [ "$(printf '%s\n' "$_dec" | grep -c 'function hv')" = 1 ] \
    && [ "$(grep -c '^blk_esc() {' "$repo/scripts/make/stage.sh")" = 1 ] \
    && [ "$(grep -c '^blk_unesc() {' "$repo/scripts/make/stage.sh")" = 1 ] \
    && [ "$(grep -c '^json_str() {' "$repo/scripts/make/preflight.sh")" = 1 ] \
    && sed -n '/^blk_esc() {/,/^}/p' "$repo/scripts/make/stage.sh" | grep -q 'esc_bytes blk' \
    && sed -n '/^blk_unesc() {/,/^}/p' "$repo/scripts/make/stage.sh" | grep -q 'esc_bytes unblk' \
    && sed -n '/^json_str() {/,/^}/p' "$repo/scripts/make/preflight.sh" | grep -q 'esc_bytes json'; then
	ok "the byte decoder and the escape table are written once"
else
	bad "make.sh has more than one byte decoder"
fi

# The hexadecimal constants of the architecture table are read as numbers: the
# digit b is eleven, not ten.  The GB20x row is 0x1b (27) and the GB10x row
# is 0x1a (26); a parser that reads every digit from b to f as ten reads the
# GB20x row as 0x1a, the value of the GB10x row, and the two chip families
# stop telling themselves apart.
fn_extract "$repo/scripts/make/archfloor.sh" arch_floor_header arch_floor_table > "$S/arch-fns.sh"
_at=$(. "$S/arch-fns.sh"; repo="$repo"; arch_floor_table 2>/dev/null)
_gb10=$(printf '%s\n' "$_at" | awk '$1 == "arch" && $3 == "GB10x" { print $2; exit }')
_gb20=$(printf '%s\n' "$_at" | awk '$1 == "arch" && $3 == "GB20x" { print $2; exit }')
if [ "$_gb10" = 26 ] && [ "$_gb20" = 27 ]; then
	ok "the architecture table reads a hexadecimal digit as its number (GB10x 26, GB20x 27)"
else
	bad "the architecture table reads the hexadecimal digits wrongly: GB10x=$_gb10 GB20x=$_gb20"
fi

# A test hook never reaches the package step, which runs as root on the live
# system: with the hook set and no DESTDIR the step is refused, not run.
_hr=$(env GB10_TEST_HOOKS=1 GB10_TEST_PKG_NEEDED=nvgb10-test-pkg GB10_TEST_ROOT_METHOD=none \
    MK_YES=1 MK_WORK="$S/w-hookpkg" sh "$repo/scripts/make.sh" install-prereqs 2>&1 < /dev/null)
rc=$?
if [ "$rc" != 0 ] && printf '%s\n' "$_hr" | grep -q 'refusing test hook GB10_TEST_PKG_NEEDED' \
    && ! printf '%s\n' "$_hr" | grep -q 'packages to install'; then
	ok "GB10_TEST_PKG_NEEDED is refused before the root package step"
else
	bad "package hook reached the package step (rc $rc): $(printf '%s' "$_hr" | head -c 300 | tr '\n' ' ')"
fi
_hr2=$(env GB10_TEST_HOOKS=1 GB10_TEST_PKG_NEEDED=nvgb10-test-pkg GB10_TEST_ROOT_METHOD=none \
    MK_YES=1 MK_WORK="$S/w-hookpkg" MK_DESTDIR="$S/d-hookpkg" sh "$repo/scripts/make.sh" _install-prereqs-auto 2>&1 < /dev/null)
rc=$?
if [ "$rc" != 0 ] && printf '%s\n' "$_hr2" | grep -q 'refusing test hook GB10_TEST_PKG_NEEDED' \
    && ! printf '%s\n' "$_hr2" | grep -q 'packages to install'; then
	ok "GB10_TEST_PKG_NEEDED is refused for the automatic package step with a DESTDIR too"
else
	bad "package hook with a DESTDIR (rc $rc): $(printf '%s' "$_hr2" | head -c 300 | tr '\n' ' ')"
fi

# A tool table or probe failure is a failed query, never "nothing needed".
_tf1=$(. "$S/hook-fns.sh"; tool_table() { return 1; }; pkgs_needed_list; echo "rc=$?")
_tf2=$(. "$S/hook-fns.sh"; tool_table() { :; }; pkgs_needed_list; echo "rc=$?")
_tf3=$(. "$S/hook-fns.sh"; tool_table() { printf '%s\n' "cc"; }; pkgs_needed_list; echo "rc=$?")
case $_tf1:$_tf2:$_tf3 in
*rc=1:*rc=1:*rc=1)
	if [ "$(printf '%s\n' "$_tf1" | wc -l | tr -d ' ')" = 2 ]; then
		ok "a failing, empty or malformed tool table is a failed package query with a reason"
	else
		bad "tool table failure has no reason: [$_tf1]"
	fi
	;;
*) bad "tool table failure fails open: [$_tf1] [$_tf2] [$_tf3]" ;;
esac

# A failed package query is a blocker in the preflight whatever the root method.
_pq=$(env GB10_TEST_HOOKS=1 GB10_TEST_PKG_FAIL=boom GB10_TEST_ROOT_METHOD=doas MK_WORK="$W7" \
    MK_DESTDIR="$D7" MK_SYSDIR="$W7/src/sys" MK_BSDSRCTOP="$W7/src" MK_DRMKMODDIR="$W7-drm" \
    MK_ACCEPT_NVIDIA_LICENSE=1 sh "$repo/scripts/make.sh" preflight --json 2>/dev/null)
if printf '%s\n' "$_pq" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
p = [x for x in d["status"] if x["name"] == "packages"]
assert len(p) == 1 and p[0]["state"] == "missing" and "boom" in p[0]["reason"], p'; then
	ok "a failed package query is a missing item in the preflight with a root method present"
else
	bad "preflight with a failed query and doas: $(printf '%s' "$_pq" | head -c 300)"
fi

# The header's stderr promise: an accepted hook says so on stderr.
_hn=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= sh "$repo/scripts/make.sh" _next-steps 2>&1 >/dev/null)
if printf '%s\n' "$_hn" | grep -q 'test hook GB10_TEST_ROOT_METHOD'; then
	ok "an accepted root-method hook says so on stderr"
else
	bad "root-method hook is silent: [$_hn]"
fi

