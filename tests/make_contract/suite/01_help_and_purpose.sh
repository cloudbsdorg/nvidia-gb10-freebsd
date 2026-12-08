#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh, part 1 of 6: help and purpose
# Sourced by make_contract_test.sh; not a program of its own.
#

# (a) help and purpose under both makes
for m in make gmake; do
	command -v "$m" >/dev/null 2>&1 || { bad "$m not installed"; continue; }
	out=$(cd "$repo" && "$m" -s 2>&1)
	first=$(printf '%s\n' "$out" | sed -n 1p)
	[ "$first" = "purpose: application" ] && ok "$m help first line" || bad "$m help first line: $first"
	for t in preflight install-prereqs configure build test install deinstall test-install YES=1 JSON=1; do
		printf '%s\n' "$out" | grep -q -- "$t" || bad "$m help does not list $t"
	done
	p=$(cd "$repo" && "$m" -s purpose)
	[ "$p" = application ] && ok "$m purpose" || bad "$m purpose: $p"
	(cd "$repo" && "$m" -r -n install deinstall deps install-deps >/dev/null 2>&1) \
	    && ok "$m -n install deinstall deps install-deps" || bad "$m -n of the install targets"
done

# The help fits an 80-column terminal.
if (cd "$repo" && make -s help) | awk 'length > 79 { exit 1 }'; then
	ok "make help fits in 80 columns"
else
	bad "make help has a line longer than 79 columns"
fi

# (y) the environment rule is part of the user-facing contract: staging
# roots may come from the environment, but confirmation and licence choices
# are command-line-only.  Check the values without running an install.
_mhelp=$(cd "$repo" && make -s help)
if sed -n '1,45p' "$repo/Makefile" | grep -qF 'DESTDIR and PREFIX may come from the environment' \
    && sed -n '1,45p' "$repo/Makefile" | grep -qF 'ASSUME_YES and the licence settings never do (only the command line)' \
    && printf '%s\n' "$_mhelp" | grep -qF 'DESTDIR and PREFIX may come from the environment' \
    && printf '%s\n' "$_mhelp" | grep -qF 'ASSUME_YES and the licence settings never do (only the command line)'; then
	ok "Makefile header and help document the environment rule"
else
	bad "(y) Makefile header or help omits the environment rule"
fi
for _v in YES ASSUME_YES ACCEPT_NVIDIA_LICENSE ACCEPT_ALL_LICENSES; do
	_value=$(cd "$repo" && env "$_v=1" make -s -V "$_v")
	[ "$_value" = 0 ] && ok "environment $_v cannot enable $_v" \
	    || bad "(y) environment $_v=1 produced $_value"
done

# (x) local work is tested by default; E2E_REF overrides the checkout HEAD
_e2e=$(sed -n '/^do_test_install() {/,/^}/p' "$repo/scripts/make/test-install.sh")
if printf '%s\n' "$_e2e" | grep -qF '_ref=${MK_E2E_REF:-}' \
    && printf '%s\n' "$_e2e" | grep -qF '[ -n "$_ref" ] || _ref=$(git -C "$repo" rev-parse HEAD)' \
    && printf '%s\n' "$_e2e" | grep -qF 'set -- "$@" --ref "$_ref"' \
    && grep -q '^E2E_REF =' "$repo/Makefile" \
    && grep -qF 'MK_E2E_REF="$(E2E_REF)"' "$repo/Makefile" \
    && (cd "$repo" && make -s help) | grep -q 'E2E_REF=.*default: checkout HEAD' \
    && grep -q 'mirror must carry that commit' "$repo/tests/install-e2e/README.md"; then
	ok "test-install: checkout HEAD is the default and E2E_REF overrides it"
else
	bad "(x) test-install does not default to checkout HEAD with an E2E_REF override"
fi

# (b) preflight on an empty WORK
W=$S/work
mkdir -p "$W"
MK_WORK=$W mk preflight --json --purpose application > "$S/pf.json" 2> "$S/pf.err"
rc=$?
[ "$rc" = 1 ] && ok "preflight exit 1 with nothing fetched" || bad "preflight exit $rc with nothing fetched"
if python3 -I - "$S/pf.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["schema_version"] == "2.0" and d["tool"] == "preflight"
assert d["schema_major"] == 2 and d["schema_minor"] == 0
assert d["purpose"] == "application"
assert d["device"] in ("no NVIDIA device", "NVIDIA device present", "device check unavailable")
assert isinstance(d["status"], list) and isinstance(d["items"], list)
names = [s["name"] for s in d["status"]]
assert "sources" in names and "sysdir" in names and "drmkmoddir" in names and "root" in names
for i, s in enumerate(d["status"]):
    assert s["index"] == i and s["state"] in ("ok", "missing", "warn")
    assert s["available"] == (s["state"] == "ok")
src = [s for s in d["status"] if s["name"] == "sources"][0]
assert src["state"] == "missing" and src["fix"] == "make install-prereqs"
assert d["missing"] == sum(1 for s in d["status"] if s["state"] == "missing")
assert (d["device"] == "NVIDIA device present") == (len(d["items"]) > 0)
EOF
then ok "preflight --json contract"; else bad "preflight --json contract"; fi
MK_WORK=$W mk preflight > "$S/pf.txt" 2>&1
grep -q '^miss  sources: ' "$S/pf.txt" && grep -q '^preflight: [1-9][0-9]* missing$' "$S/pf.txt" \
    && ok "preflight text" || bad "preflight text: $(tail -n 2 "$S/pf.txt")"

