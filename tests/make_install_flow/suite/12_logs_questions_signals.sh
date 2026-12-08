#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 12 of 18: logs questions signals
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# ---- install flow: logs, questions, signals, output switches ---------------

# Hooks for these tests: a kldxref that can tamper with a written path and
# signal its parent.
cat > "$H/kldxref" <<'XEOF'
#!/bin/sh
[ -z "${TEST_TAMPER:-}" ] || { rm -f "$TEST_TAMPER"; printf 'changed by someone else\n' > "$TEST_TAMPER"; }
[ -z "${TEST_SIGNAL:-}" ] || kill -TERM "$PPID"
exit 0
XEOF
chmod 755 "$H/kldxref"

# run_tty WORK DESTDIR OUTPUT INPUT [make variables...]: the same install on a
# pseudo terminal; INPUT (printf %b) is typed after a short wait.
run_tty() {
	_w=$1
	_d=$2
	_o=$3
	_in=$4
	shift 4
	(sleep 2; printf '%b' "$_in"; sleep 2) | script -q /dev/null sh -c '
		cd "$1" && shift
		exec env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES -u ACCEPT_EULA \
		    GB10_TEST_HOOKS=1 FETCH=/bin/false SHA256="$HOOKDIR/sha256" GIT="$HOOKDIR/git" \
		    PAGER=cat GB10_TEST_ROOT_METHOD=${TEST_ROOT_METHOD:-none} make install "$@"' \
	    sh "$repo" WORK="$_w" DESTDIR="$_d" SYSDIR="$_w/src/sys" \
	    BSDSRCTOP="$_w/src" DRMKMODDIR="$_w-drm" "$@" > "$_o" 2>&1
}
export HOOKDIR=$H

# Phase logs: a planted symlink at a log name is never written through,
# and a symbolic link where the log directory goes is refused.
W5=$S/w5
D5=$S/d5
plant_work "$W5"
new_dest "$D5"
mkdir -p -- "$W5/logs/make-install"
printf 'precious\n' > "$S/victim"
for _p in prereqs build stage install; do
	ln -s "$S/victim" "$W5/logs/make-install/$_p.log"
done
run_install "$W5" "$D5" "$S/log1.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
if [ "$rc" = 0 ] && [ "$(cat "$S/victim")" = precious ]; then
	ok "a planted symlink at a phase log name is not written through"
else
	bad "planted log symlink (rc $rc, victim now: $(head -c 20 "$S/victim"))"
fi
W6=$S/w6
D6=$S/d6
plant_work "$W6"
new_dest "$D6"
mkdir -p -- "$S/elsewhere"
ln -s "$S/elsewhere" "$W6/logs"
run_install "$W6" "$D6" "$S/log2.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
if [ "$rc" = 1 ] && [ -z "$(ls -A "$S/elsewhere")" ] && grep -q 'symbolic link' "$S/log2.out.err" "$S/log2.out"; then
	ok "a symbolic link in place of the log directory is refused"
else
	bad "logs symlink (rc $rc, elsewhere: $(ls -A "$S/elsewhere" | tr '\n' ' '))"
fi

# One question up front, before any root step.
W7=$S/w7
D7=$S/d7
plant_work "$W7"
new_dest "$D7"
snap "$D7" > "$S/ask.before"
(export GB10_TEST_PKG_NEEDED=nvgb10-test-pkg GB10_TEST_ROOT_METHOD=none
 run_install "$W7" "$D7" "$S/ask1.out" ACCEPT_NVIDIA_LICENSE=1)
rc=$?
snap "$D7" > "$S/ask.after"
if [ "$rc" = 1 ] && grep -q 'blocked root:' "$S/ask1.out" \
    && grep -qF '(nvgb10-test-pkg)' "$S/ask1.out" \
    && ! grep -q 'blocked confirm:' "$S/ask1.out" \
    && cmp -s "$S/ask.before" "$S/ask.after" && [ ! -e "$W7/logs" ]; then
	ok "missing packages and no root method block before any write"
else
	bad "package/root preflight (rc $rc): $(tail -n 3 "$S/ask1.out" | tr '\n' ' ')"
fi
_pkg_preflight=$(env GB10_TEST_HOOKS=1 GB10_TEST_PKG_NEEDED=nvgb10-test-pkg \
    GB10_TEST_ROOT_METHOD=none MK_WORK="$W7" MK_DESTDIR="$D7" MK_SYSDIR="$W7/src/sys" \
    MK_BSDSRCTOP="$W7/src" MK_DRMKMODDIR="$W7-drm" MK_ACCEPT_NVIDIA_LICENSE=1 \
    sh "$repo/scripts/make.sh" preflight --json 2>/dev/null)
if printf '%s\n' "$_pkg_preflight" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
r = [x for x in d["status"] if x["name"] == "root"][0]
assert r["state"] == "missing" and "nvgb10-test-pkg" in r["reason"], r
assert "no root helper needed" not in r["reason"], r'; then
	ok "preflight never says root is unneeded when packages are missing"
else
	bad "package/root JSON: $(printf '%s' "$_pkg_preflight" | head -c 300)"
fi
(export GB10_TEST_PKG_NEEDED=nvgb10-test-pkg TEST_ROOT_METHOD=doas
 run_tty "$W7" "$D7" "$S/ask2.out" 'n\n' ACCEPT_NVIDIA_LICENSE=1)
snap "$D7" > "$S/ask.after2"
if [ "$(grep -c '\[y/N\]' "$S/ask2.out")" = 1 ] && grep -q 'nvgb10-test-pkg' "$S/ask2.out" \
    && grep -qi 'as root' "$S/ask2.out" && cmp -s "$S/ask.before" "$S/ask.after2" \
    && [ ! -e "$W7/logs" ] && grep -q 'not confirmed' "$S/ask2.out"; then
	ok "one question lists the root steps; no answer means nothing is done"
else
	bad "terminal question: $(tr -d '\r' < "$S/ask2.out" | tail -n 6 | tr '\n' ' ')"
fi

# An interrupt during the install step: rolled back, outcome
# interrupted, exit 1; a path another process changed is left and reported.
W8=$S/w8
D8=$S/d8
plant_work "$W8"
new_dest "$D8"
snap "$D8" > "$S/sig.before"
(export TEST_SIGNAL=1 GB10_TEST_KLDXREF=$H/kldxref
 run_install "$W8" "$D8" "$S/sig.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1)
rc=$?
snap "$D8" > "$S/sig.after"
if [ "$rc" = 1 ] && cmp -s "$S/sig.before" "$S/sig.after" && python3 -I - "$S/sig.json" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
assert d["outcome"] == "interrupted", d["outcome"]
assert d["installed"] == [] and d["next"] == []
assert any("restored" in b["reason"] for b in d["blockers"]), d["blockers"]
PEOF
then ok "a signal during the install is interrupted, exit 1, rollback reported restored"
else bad "signal (rc $rc): $(head -c 400 "$S/sig.json" | tr '\n' ' ')"; fi
D9=$S/d9
new_dest "$D9"
(export TEST_SIGNAL=1 TEST_TAMPER=$D9/boot/modules/nvidia.ko GB10_TEST_KLDXREF=$H/kldxref
 run_install "$W8" "$D9" "$S/tamper.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1)
rc=$?
if [ "$rc" = 1 ] && [ "$(cat "$D9/boot/modules/nvidia.ko")" = 'changed by someone else' ] \
    && [ ! -e "$D9/boot/modules/nvidia-drm.ko" ] \
    && python3 -I - "$S/tamper.json" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
assert d["outcome"] == "interrupted", d["outcome"]
b = [x for x in d["blockers"] if "/boot/modules/nvidia.ko" in x["reason"]]
assert b and "not restored" in " ".join(x["reason"] for x in d["blockers"]), d["blockers"]
assert not any("were restored" in x["reason"] for x in d["blockers"]), d["blockers"]
PEOF
then ok "a path changed by another process is left alone and reported"
else bad "tamper (rc $rc): $(head -c 400 "$S/tamper.json" | tr '\n' ' ')"; fi
# an upgrade whose module another process then replaced is not restored over it
D10=$S/d10
new_dest "$D10"
run_install "$W8" "$D10" "$S/up1.out" ACCEPT_NVIDIA_LICENSE=1
printf 'upgraded nvidia module\n' > "$W8/build/tree/nvidia/nvidia.ko"
(export TEST_SIGNAL=1 TEST_TAMPER=$D10/boot/modules/nvidia.ko GB10_TEST_KLDXREF=$H/kldxref
 run_install "$W8" "$D10" "$S/up2.out" ACCEPT_NVIDIA_LICENSE=1)
rc=$?
if [ "$rc" = 1 ] && [ "$(cat "$D10/boot/modules/nvidia.ko")" = 'changed by someone else' ] \
    && grep -q 'interrupted' "$S/up2.out"; then
	ok "an upgrade rollback does not restore over another process's change"
else
	bad "upgrade tamper (rc $rc): $(tail -n 4 "$S/up2.out" | tr '\n' ' ')"
fi

# linker.hints is not a blanket rollback exception.  A kldxref-time change
# which is not a recorded write of this run stays in place with its own fix.
D13=$S/d13
new_dest "$D13"
(export TEST_SIGNAL=1 TEST_TAMPER=$D13/boot/modules/linker.hints GB10_TEST_KLDXREF=$H/kldxref
 run_install "$W8" "$D13" "$S/hints.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1)
rc=$?
if [ "$rc" = 1 ] && [ "$(cat "$D13/boot/modules/linker.hints" 2>/dev/null)" = 'changed by someone else' ] \
    && python3 -I - "$S/hints.json" "$D13" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
b = [x for x in d["blockers"] if "/boot/modules/linker.hints" in x["reason"]]
r = " ".join(x["reason"] for x in b)
assert b and ("kldxref %s/boot/modules needs to run" % sys.argv[2]) in r, d["blockers"]
assert "kldxref /boot/modules" not in r, r
assert "changed by another process" in r, r
assert not any("were restored" in x["reason"] for x in d["blockers"]), d["blockers"]
PEOF
then ok "linker.hints is restored only across a recorded write"
else bad "linker.hints guard (rc $rc): $(head -c 500 "$S/hints.json" | tr '\n' ' ')"; fi

# install(1) failing part way (a partial file) and a signal between install(1)
# and the move: both are this run's own temporary file and roll back cleanly.
IB=$S/instbin
mkdir -p -- "$IB"
cat > "$IB/install" <<'XEOF'
#!/bin/sh
for _a; do _dest=$_a; done
case $_dest in
*"${TEST_INSTALL_FAIL:-@@none@@}"*)
	for _a; do [ "$_a" = "$_dest" ] || _src=$_a; done
	head -c 5 "$_src" > "$_dest"
	exit 1 ;;
esac
/usr/bin/install "$@"
_rc=$?
case $_dest in *"${TEST_INSTALL_KILL:-@@none@@}"*) kill -TERM "$PPID" ;; esac
exit $_rc
XEOF
chmod 755 "$IB/install"
for _icase in fail kill; do
	D16=$S/d16-$_icase
	new_dest "$D16"
	snap "$D16" > "$S/inst-$_icase.before"
	if [ "$_icase" = fail ]; then _ienv=TEST_INSTALL_FAIL; else _ienv=TEST_INSTALL_KILL; fi
	(export GB10_TEST_INSTALL="$IB/install" "$_ienv=/boot/modules/nvidia.ko.new"
	 run_install "$W8" "$D16" "$S/inst-$_icase.out" ACCEPT_NVIDIA_LICENSE=1)
	rc=$?
	snap "$D16" > "$S/inst-$_icase.after"
	if [ "$rc" = 1 ] && cmp -s "$S/inst-$_icase.before" "$S/inst-$_icase.after" \
	    && ! grep -q 'another process' "$S/inst-$_icase.out" \
	    && grep -q 'was restored' "$S/inst-$_icase.out"; then
		ok "install(1) $_icase: the temporary file is removed and the destination is as before"
	else
		bad "install(1) $_icase (rc $rc): $(diff "$S/inst-$_icase.before" "$S/inst-$_icase.after" | head -n 4 | tr '\n' ' ') $(tail -n 6 "$S/inst-$_icase.out" | tr '\n' ' ')"
	fi
done

# A newline in a path must not split a blocker record into a second blocker.
W16="$S/w
16"
D17=$S/d17
plant_work "$W16"
new_dest "$D17"
mkdir -p -- "$S/elsewhere16"
ln -s "$S/elsewhere16" "$W16/logs"
(export MK_ACCEPT_NVIDIA_LICENSE=1; run_blocked_driver_json "$W16" "$D17" "$S/nl.json")
rc=$?
if [ "$rc" = 1 ] && python3 -I - "$S/nl.json" "$W16" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().strip().split('\n')[0])
b = [x for x in d["blockers"] if x["name"] == "logs"]
assert len(b) == 1 and len(d["blockers"]) == 1, d["blockers"]
assert b[0]["reason"].startswith(sys.argv[2] + "/logs is a symbolic link"), b
assert b[0]["fix"] == "remove the symbolic link", b
PEOF
then ok "a newline in a path survives the blocker record as one blocker"
else bad "newline path (rc $rc): $(head -c 300 "$S/nl.json" | tr '\n' ' ')"; fi

# A failed package query is a blocker, never "no packages needed".
D18=$S/d18
new_dest "$D18"
snap "$D18" > "$S/pkgfail.before"
(export GB10_TEST_PKG_FAIL=boom GB10_TEST_ROOT_METHOD=none
 run_install "$W7" "$D18" "$S/pkgfail.out" ACCEPT_NVIDIA_LICENSE=1)
rc=$?
snap "$D18" > "$S/pkgfail.after"
if [ "$rc" = 1 ] && grep -q 'blocked packages: could not ask pkg which packages are missing: .*boom' "$S/pkgfail.out" \
    && ! grep -q 'no root helper needed' "$S/pkgfail.out" \
    && cmp -s "$S/pkgfail.before" "$S/pkgfail.after"; then
	ok "a failed package query blocks the preflight instead of saying no root is needed"
else
	bad "package query failure, no root method (rc $rc): $(tail -n 3 "$S/pkgfail.out" | tr '\n' ' ')"
fi
(export GB10_TEST_PKG_FAIL=boom GB10_TEST_ROOT_METHOD=doas
 run_install "$W7" "$D18" "$S/pkgfail2.out" ACCEPT_NVIDIA_LICENSE=1)
rc=$?
if [ "$rc" = 1 ] && grep -q 'blocked packages: could not ask pkg which packages are missing: .*boom' "$S/pkgfail2.out" \
    && ! grep -q 'blocked confirm:' "$S/pkgfail2.out" && snap "$D18" | cmp -s "$S/pkgfail.before" -; then
	ok "a failed package query blocks the install plan with a root method present"
else
	bad "package query failure, root method (rc $rc): $(tail -n 3 "$S/pkgfail2.out" | tr '\n' ' ')"
fi

# Root steps with no terminal and no YES=1 are a blocker, with a root method.
(export GB10_TEST_PKG_NEEDED=nvgb10-test-pkg GB10_TEST_ROOT_METHOD=doas
 run_install "$W7" "$D18" "$S/noconfirm.out" ACCEPT_NVIDIA_LICENSE=1)
rc=$?
if [ "$rc" = 1 ] && grep -q '^blocked confirm:' "$S/noconfirm.out" \
    && grep -q 'YES=1 or on a terminal' "$S/noconfirm.out" \
    && snap "$D18" | cmp -s "$S/pkgfail.before" -; then
	ok "root steps without a terminal and without YES=1 are a blocker and change nothing"
else
	bad "no-terminal confirm blocker (rc $rc): $(tail -n 3 "$S/noconfirm.out" | tr '\n' ' ')"
fi

