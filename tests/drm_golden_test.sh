#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# drm_golden_test.sh - the drm-golden(8) recorder and compare, driven against a
# scripted ioctl layer (Track #2381).
#
# The fake ioctl layer is a compile-time seam, not LD_PRELOAD: the test links
# dg_fake.c into a second binary from the same sources, so the real recorder,
# the real document builder and the real compare all run unchanged and only the
# device answers are scripted.  LD_PRELOAD would have to interpose open, ioctl,
# read, mmap and fstat across libc and would not see the bus-id lookup; the
# seam keeps the whole tool under test and needs no GPU.
#
# Run: sh tests/drm_golden_test.sh   (TMPDIR must name a scratch directory)
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
DG=$REPO/tests/drm-golden
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/drm-golden-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT HUP INT QUIT TERM

FAILS=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAILS=$((FAILS + 1)); printf 'FAIL %s\n' "$1"; }

# build OUT SOURCE...: compile the sources of tests/drm-golden with the base cc.
build() {
	_out=$1
	shift
	( cd "$DG" && cc -std=c99 -Wall -Wextra -Werror -I "$DG/include" -I "$DG" -o "$_out" "$@" )
}
set -- dg_main.c dg_count.c dg_json.c dg_json_parse.c dg_json_diff.c dg_util.c dg_record.c dg_props.c dg_graph.c dg_dumb.c dg_nvidia.c dg_legacy.c dg_event.c dg_node.c dg_identity.c

# (a) both binaries build from the base cc with warnings as errors.
build "$W/drm-golden" "$@" dg_syscalls.c 2> "$W/cc1.log" \
	&& ok "the shipped tool builds" || { bad "the shipped tool builds"; cat "$W/cc1.log"; }
build "$W/drm-golden-fake" "$@" dg_fake.c dg_fake_display.c dg_fake_nv.c dg_fake_pci.c \
	2> "$W/cc2.log" \
	&& ok "the fake-layer tool builds" || { bad "the fake-layer tool builds"; cat "$W/cc2.log"; }

# (b) --help prints the usage and exits 0.
"$W/drm-golden" --help > "$W/help.out" 2>&1 && \
	grep -q "usage: drm-golden record" "$W/help.out" \
	&& ok "--help prints the usage" || bad "--help prints the usage"

# The seat tool and state the fake reads (grant and revoke, as the seat daemon).
printf revoked > "$W/seat.state"
cat > "$W/seat-tool.sh" <<'SEAT'
#!/bin/sh
verb=$1
if [ "$verb" = grant ]; then printf granted > "$DRM_GOLDEN_FAKE_SEAT"; else printf revoked > "$DRM_GOLDEN_FAKE_SEAT"; fi
SEAT
chmod +x "$W/seat-tool.sh"

# record_one OUT [SCRIPT]: run the fake recorder for the three identities.
record_one() {
	_out=$1
	_script=${2:-}
	env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$_script" \
		"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 \
		--modeset 1 --user "$(id -un)" --seat-tool "$W/seat-tool.sh" \
		--jsonl > "$_out" 2> "$_out.err"
}

# A tiny helper that prints a DRM request code from the real header, so the
# ioctl-fail case fails a request the recorder really issues.
printf '#include <stdio.h>\n#include "dg_drm.h"\nint main(void){printf("%%lu\\n",(unsigned long)DRM_IOCTL_VERSION);return 0;}\n' > "$W/req.c"
build "$W/req" "$W/req.c" 2> /dev/null && VER=$("$W/req") || VER=0

# The schema validator: the repository has no jsonschema package, so the kit
# of the test boot (tests/drm-golden-testboot) carries the structural check.
cp "$REPO/tests/drm-golden-testboot/validate.py" "$W/validate.py"
SCHEMA=$REPO/schema/drm-golden-2.schema.json

# (c) a fresh recording validates against the schema.
record_one "$W/fresh.jsonl"
python3 -I "$W/validate.py" "$SCHEMA" "$W/fresh.jsonl" > "$W/val.log" 2>&1 \
	&& ok "a fresh recording validates against drm-golden-2" \
	|| { bad "a fresh recording validates against drm-golden-2"; cat "$W/val.log"; }

# (d) the recorded fake fixture in the tree validates too.
python3 -I "$W/validate.py" "$SCHEMA" "$REPO/tests/fixtures/drm-golden.jsonl" > "$W/val2.log" 2>&1 \
	&& ok "the recorded fixture validates against drm-golden-2" \
	|| { bad "the recorded fixture validates against drm-golden-2"; cat "$W/val2.log"; }

# (e) the schema is registered in schema/samples.json with its fixture.
python3 -I - "$REPO" <<'PY' && ok "the sample is registered in schema/samples.json" || bad "the sample is not registered"
import json, os, sys
repo = sys.argv[1]
rows = [r for r in json.load(open(os.path.join(repo, "schema/samples.json")))["samples"]
        if r["schema"] == "schema/drm-golden-2.schema.json"]
assert rows, "no row"
assert os.path.isfile(os.path.join(repo, rows[0]["fixture"])), "fixture missing"
PY

# (f) the bus-id lookup finds the card by id, never by number: two cards whose
# numbers are swapped against the bus order.
python3 -I - "$W/fresh.jsonl" <<'PY' && ok "bus-id lookup picks card1 and renderD128, not card0" || bad "bus-id lookup"
import json, sys
names = [json.loads(l)["node"]["name"] for l in open(sys.argv[1])
         if json.loads(l).get("kind") == "record"]
assert sorted(set(names)) == ["card1", "renderD128"], names
PY
printf 'other\n' > /dev/null
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" "$W/drm-golden-fake" record --fake \
	--pci-busid 0000:02:00.0 --modeset 1 --jsonl > "$W/other.jsonl" 2> /dev/null
python3 -I - "$W/other.jsonl" <<'PY' && ok "the other bus id picks card0 and renderD129" || bad "the other bus id"
import json, sys
names = [json.loads(l)["node"]["name"] for l in open(sys.argv[1])
         if json.loads(l).get("kind") == "record"]
assert sorted(set(names)) == ["card0", "renderD129"], names
PY

# (g) identity handling: ungranted refused, granted and root allowed.
python3 -I - "$W/fresh.jsonl" <<'PY' && ok "identity handling: ungranted EPERM, granted and root allowed" || bad "identity handling"
import json, sys
seen = {}
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") != "record" or d["node"]["name"] != "card1":
        continue
    i = d["identity"]
    seen[i["name"]] = (i["granted"], i["flip"]["flip_rc"], i["flip"]["flip_errno"])
assert seen["ungranted"] == (False, -1, 1), seen
assert seen["granted"] == (True, 0, 0), seen
assert seen["root"] == (True, 0, 0), seen
PY

# (h) a node that cannot be opened is recorded, not fatal.
printf 'open-fail-ungranted /dev/dri/card1\n' > "$W/script.open"
record_one "$W/openfail.jsonl" "$W/script.open"
python3 -I - "$W/openfail.jsonl" <<'PY' && ok "a node that cannot be opened is recorded as unavailable" || bad "open failure"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1":
        i = d["identity"]
        assert i["unavailable"]["reason"] == "open-failed", i["unavailable"]
        assert i["open"]["errno"] == 13, i["open"]
        break
else:
    raise SystemExit("no card1 record")
PY

# (i) an ioctl that fails is recorded with its errno.
printf 'ioctl-fail %s\n' "$VER" > "$W/script.ioctl"
record_one "$W/ioctlfail.jsonl" "$W/script.ioctl"
python3 -I - "$W/ioctlfail.jsonl" <<'PY' && ok "an ioctl that fails is recorded with its errno" || bad "ioctl failure"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1":
        v = d["identity"]["version"]
        assert v["rc"] == -1 and v["errno"] == 5, v
        break
else:
    raise SystemExit("no card1 record")
PY

# (j) a short read is recorded, not a crash.
printf 'short-read\n' > "$W/script.short"
record_one "$W/short.jsonl" "$W/script.short"
python3 -I - "$W/short.jsonl" <<'PY' && ok "a short read is recorded" || bad "short read"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1" \
            and d["identity"]["name"] == "root":
        assert d["identity"]["flip"]["short_read"] is True, d["identity"]["flip"]
        break
else:
    raise SystemExit("no card1 root record")
PY

# (k) compare: a fixture compared with itself exits 0.
"$W/drm-golden" compare "$W/fresh.jsonl" "$W/fresh.jsonl" > /dev/null 2>&1 \
	&& ok "compare of a fixture with itself exits 0" || bad "compare self"

# (l) compare: a changed answer exits 1 and prints the JSON path.
sed 's/"flip_rc":0/"flip_rc":7/' "$W/fresh.jsonl" > "$W/changed.jsonl"
rc=0
"$W/drm-golden" compare "$W/fresh.jsonl" "$W/changed.jsonl" > "$W/cmp.out" 2>&1 || rc=$?
if [ "$rc" -eq 1 ] && grep -q '\.identity\.flip\.flip_rc' "$W/cmp.out"; then
	ok "compare exits 1 with the JSON path of the change"
else
	bad "compare exits 1 with the JSON path of the change (rc=$rc)"
fi

# (m) compare: a missing file is a usage error.
rc=0
"$W/drm-golden" compare "$W/nope.jsonl" "$W/fresh.jsonl" > /dev/null 2>&1 || rc=$?
[ "$rc" -eq 2 ] && ok "compare of a missing file is a usage error" || bad "compare missing file"

# (n) a bus id no node answers is refused.
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" "$W/drm-golden-fake" record --fake \
	--pci-busid 9999:99:99.9 --modeset 1 --jsonl > /dev/null 2>&1 || rc=$?
[ "$rc" -eq 2 ] && ok "a bus id no node answers is refused" || bad "unknown bus id"

# (n2) the real nvidia-drm answers GET_UNIQUE with an empty string: the node is
# then tied to its card by the PCI id the host exposes, still by bus id.
printf 'empty-unique\n' > "$W/script.empty"
record_one "$W/empty.jsonl" "$W/script.empty" || :
python3 -I - "$W/empty.jsonl" <<'PY' && ok "an empty GET_UNIQUE with one card of the id matches its nodes" || bad "empty unique, one card"
import json, sys
names = [json.loads(l)["node"]["name"] for l in open(sys.argv[1])
         if json.loads(l).get("kind") == "record"]
assert sorted(set(names)) == ["card1", "renderD128"], names
PY

# (n3) two cards with the same PCI id and an empty GET_UNIQUE cannot be told
# apart: refused, exit 2, nothing recorded, the message names what was read.
printf 'empty-unique\ntwin-cards\n' > "$W/script.twin"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.twin" \
	"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
	--jsonl > "$W/twin.out" 2> "$W/twin.err" || rc=$?
if [ "$rc" -eq 2 ] && [ ! -s "$W/twin.out" ] && grep -q "2 cards share PCI id 10de:24b7" "$W/twin.err" \
    && grep -q "card0 unique='' pci=10de:24b7" "$W/twin.err" \
    && grep -q "Run with only one of these cards present" "$W/twin.err"; then
	ok "two identical cards with an empty GET_UNIQUE are refused, not guessed"
else
	bad "two identical cards with an empty GET_UNIQUE are refused (rc=$rc)"
	head -3 "$W/twin.err"
fi

# (n3b) the host count of devices may miss a twin: two card nodes that match by
# PCI id are refused all the same.
printf 'empty-unique\ntwin-cards\nhide-twin\n' > "$W/script.hidden"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.hidden" \
	"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
	--jsonl > "$W/hidden.out" 2> "$W/hidden.err" || rc=$?
if [ "$rc" -eq 2 ] && [ ! -s "$W/hidden.out" ] && grep -q "2 cards share PCI id 10de:24b7" "$W/hidden.err"; then
	ok "two card nodes of one PCI id are refused even when the host count misses the twin"
else
	bad "two card nodes of one PCI id are refused when the host count misses the twin (rc=$rc)"
	head -3 "$W/hidden.err"
fi

# (n3c) a card node whose GET_UNIQUE fails for a real reason (EIO) is not
# matched by PCI id: only a render node, which refuses GET_UNIQUE by nature,
# falls back to it.
printf '#include <stdio.h>\n#include "dg_drm.h"\nint main(void){printf("%%lu\\n",(unsigned long)DRM_IOCTL_GET_UNIQUE);return 0;}\n' > "$W/requ.c"
build "$W/requ" "$W/requ.c" 2> /dev/null && UNIQ=$("$W/requ") || { bad "the GET_UNIQUE request code helper builds"; UNIQ=0; }
printf 'ioctl-fail %s\n' "$UNIQ" > "$W/script.eio"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.eio" \
	"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
	--jsonl > "$W/eio.out" 2> "$W/eio.err" || rc=$?
if ! grep -q '"name":"card' "$W/eio.out" && grep -q . "$W/eio.out" \
    && grep -q '"name":"renderD128"' "$W/eio.out"; then
	ok "a card node whose GET_UNIQUE fails with EIO is not matched by PCI id"
else
	bad "a card node whose GET_UNIQUE fails with EIO is not matched (rc=$rc)"
	head -3 "$W/eio.err"
fi

# (n4) with an empty GET_UNIQUE a bus id no card has is refused, naming what
# each node answered.
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.empty" \
	"$W/drm-golden-fake" record --fake --pci-busid 9999:99:99.9 --modeset 1 \
	--jsonl > "$W/nomatch.out" 2> "$W/nomatch.err" || rc=$?
if [ "$rc" -eq 2 ] && [ ! -s "$W/nomatch.out" ] \
    && grep -q "no /dev/dri node answers bus id 9999:99:99.9" "$W/nomatch.err" \
    && grep -q "card1 unique='' pci=10de:24b7" "$W/nomatch.err" \
    && grep -q "no display device at that bus id" "$W/nomatch.err" \
    && grep -q "pciconf -lv" "$W/nomatch.err"; then
	ok "an empty GET_UNIQUE and no card at the bus id is refused, naming what was read"
else
	bad "an empty GET_UNIQUE and no card at the bus id is refused (rc=$rc)"
	head -3 "$W/nomatch.err"
fi

# (n5) the other card, of a different id, is picked by its PCI id alone.
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.empty" \
	"$W/drm-golden-fake" record --fake --pci-busid 0000:02:00.0 --modeset 1 \
	--jsonl > "$W/empty2.jsonl" 2> /dev/null || :
python3 -I - "$W/empty2.jsonl" <<'PY' && ok "with an empty GET_UNIQUE the other bus id picks the other card" || bad "empty unique, other card"
import json, sys
names = [json.loads(l)["node"]["name"] for l in open(sys.argv[1])
         if json.loads(l).get("kind") == "record"]
assert sorted(set(names)) == ["card0", "renderD129"], names
PY

# (p) a fresh fake recording is the committed fixture: only the recording
# user's uid differs, so a refactor of the recorder cannot change an answer
# unseen.
rc=0
"$W/drm-golden" compare "$W/fresh.jsonl" "$REPO/tests/fixtures/drm-golden.jsonl" > "$W/fixcmp.out" 2>&1 || rc=$?
if [ "$rc" -le 1 ] && ! grep -v '\.identity\.uid:' "$W/fixcmp.out" | grep -q .; then
	ok "a fresh recording matches the committed fixture"
else
	bad "a fresh recording matches the committed fixture"
	grep -v '\.identity\.uid:' "$W/fixcmp.out" | head
fi

# (q) the scripted layer answers as the DRM uAPI defines: legacy ioctls fail
# with EOPNOTSUPP, NVIDIA ioctls only on the NVIDIA node, a list ioctl never
# writes past the caller's room, strides and the IN_FORMATS layout are exact,
# the fd table is validated and reset on close, a short read reports only what
# it wrote.  dg_fake_test.c drives it directly.
build "$W/fake-unit" dg_fake_test.c dg_fake.c dg_fake_display.c dg_fake_nv.c dg_fake_pci.c dg_util.c 2> "$W/cc3.log" \
	&& "$W/fake-unit" > "$W/fake-unit.out" 2>&1 \
	&& ok "the scripted layer answers as the DRM uAPI defines" \
	|| { bad "the scripted layer answers as the DRM uAPI defines"; cat "$W/cc3.log" "$W/fake-unit.out" 2> /dev/null | grep -v '^ok'; }

# (r) the recorded legacy set is -1 with the kernel's errno, and the other
# card, which is not NVIDIA, answers every NVIDIA probe ENOTTY.
python3 -I - "$W/fresh.jsonl" "$W/other.jsonl" <<'PY' && ok "legacy errnos are recorded as EOPNOTSUPP and NVIDIA probes only answer on the NVIDIA node" || bad "legacy errnos or the NVIDIA node scope"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1":
        for e in d["identity"]["legacy"]:
            assert e["rc"] == -1 and e["errno_name"] == "EOPNOTSUPP", e
for l in open(sys.argv[2]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card0":
        for row in d["identity"]["nvidia"]:
            if row["name"] in ("get_dev_info", "fence_supported"):
                for p in row["probes"]:
                    assert p["rc"] == -1 and p["errno_name"] == "ENOTTY", (row["name"], p)
PY

# (s) the root child runs as root: with a non-root --user the recorded uids
# are the user's for the ungranted and granted identities and 0 for root.
if [ "$(id -u)" -ne 0 ]; then
	python3 -I - "$W/fresh.jsonl" "$(id -u)" <<'PY' && ok "the root identity is uid 0, the others the user's" || bad "identity uids"
import json, sys
want = {"ungranted": int(sys.argv[2]), "granted": int(sys.argv[2]), "root": 0}
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record":
        i = d["identity"]
        assert i["uid"] == want[i["name"]], (d["node"]["name"], i["name"], i["uid"])
PY
fi

# (t) nodes are found once by the recording process: a node the ungranted
# identity cannot open is still recorded, with its errno, and the other
# identities record it normally.
printf 'open-fail-ungranted /dev/dri/card1\n' > "$W/script.noopen"
record_one "$W/noopen.jsonl" "$W/script.noopen"
python3 -I - "$W/noopen.jsonl" <<'PY' && ok "a node an identity cannot open is recorded as open-failed" || bad "node discovered once"
import json, sys
seen = {}
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1":
        seen[d["identity"]["name"]] = d["identity"]
assert sorted(seen) == ["granted", "root", "ungranted"], sorted(seen)
u = seen["ungranted"]
assert u["unavailable"]["reason"] == "open-failed" and u["open"]["errno"] == 13, u["unavailable"]
assert seen["root"]["unavailable"] is None and seen["granted"]["unavailable"] is None
PY

# (u) a failed identity run fails the recording: no fixture, a message, status 2.
printf 'exit-child granted\n' > "$W/script.dies"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.dies" \
	"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
	--user "$(id -un)" --seat-tool "$W/seat-tool.sh" --jsonl > "$W/dies.out" 2> "$W/dies.err" || rc=$?
if [ "$rc" -eq 2 ] && [ ! -s "$W/dies.out" ] && grep -q 'identity run failed: granted' "$W/dies.err"; then
	ok "a failed identity run fails the recording"
else
	bad "a failed identity run fails the recording (rc=$rc)"
fi

# (v) a failed revoke fails the recording.
cat > "$W/seat-tool-norevoke.sh" <<'SEAT'
#!/bin/sh
if [ "$1" = grant ]; then printf granted > "$DRM_GOLDEN_FAKE_SEAT"; exit 0; fi
exit 1
SEAT
chmod +x "$W/seat-tool-norevoke.sh"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" "$W/drm-golden-fake" record --fake \
	--pci-busid 0000:01:00.0 --modeset 1 --user "$(id -un)" \
	--seat-tool "$W/seat-tool-norevoke.sh" --jsonl > "$W/norevoke.out" 2> "$W/norevoke.err" || rc=$?
if [ "$rc" -eq 2 ] && [ ! -s "$W/norevoke.out" ] && grep -q 'seat revoke failed' "$W/norevoke.err"; then
	ok "a failed seat revoke fails the recording"
else
	bad "a failed seat revoke fails the recording (rc=$rc)"
fi

# (w) the hidden --identity and --uid are refused when the caller is not the
# identity they name: a non-root user cannot forge a root or other-uid run.
if [ "$(id -u)" -ne 0 ]; then
	rc=0
	"$W/drm-golden" record --pci-busid 0000:01:00.0 --identity root --uid 0 > "$W/forge1.out" 2> "$W/forge1.err" || rc=$?
	rc2=0
	"$W/drm-golden" record --pci-busid 0000:01:00.0 --identity ungranted --uid 0 > "$W/forge2.out" 2> "$W/forge2.err" || rc2=$?
	if [ "$rc" -eq 2 ] && [ "$rc2" -eq 2 ] && [ ! -s "$W/forge1.out" ] \
	    && [ ! -s "$W/forge2.out" ] && grep -q 'refused' "$W/forge1.err"; then
		ok "a forged --identity run is refused"
	else
		bad "a forged --identity run is refused (rc=$rc/$rc2)"
	fi
fi

# (x) a failed identity run of any identity fails the recording and still
# revokes the grant: only the identity named is dead, never the recorder.
for dead in ungranted root granted; do
	printf 'exit-child %s\n' "$dead" > "$W/script.dead"
	printf granted > "$W/seat.state"
	rc=0
	env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.dead" \
		"$W/drm-golden-fake" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
		--user "$(id -un)" --seat-tool "$W/seat-tool.sh" --jsonl > "$W/dead.out" 2> "$W/dead.err" || rc=$?
	if [ "$rc" -eq 2 ] && [ ! -s "$W/dead.out" ] \
	    && grep -q "identity run failed: $dead" "$W/dead.err"; then
		ok "a failed $dead run fails the recording"
	else
		bad "a failed $dead run fails the recording (rc=$rc)"
	fi
done
[ "$(cat "$W/seat.state")" = revoked ] \
	&& ok "the grant is revoked after a failed granted run" \
	|| bad "the grant is revoked after a failed granted run"

# (y) a seat tool that half applies a grant and fails is revoked, and the
# granted identity is honestly unavailable.
cat > "$W/seat-tool-halfgrant.sh" <<'SEAT'
#!/bin/sh
if [ "$1" = grant ]; then printf granted > "$DRM_GOLDEN_FAKE_SEAT"; exit 1; fi
printf revoked > "$DRM_GOLDEN_FAKE_SEAT"
SEAT
chmod +x "$W/seat-tool-halfgrant.sh"
printf revoked > "$W/seat.state"
rc=0
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" "$W/drm-golden-fake" record --fake \
	--pci-busid 0000:01:00.0 --modeset 1 --user "$(id -un)" \
	--seat-tool "$W/seat-tool-halfgrant.sh" --jsonl > "$W/half.out" 2> "$W/half.err" || rc=$?
if [ "$rc" -eq 0 ] && [ "$(cat "$W/seat.state")" = revoked ] \
    && grep -q '"reason":"seat-grant-failed"' "$W/half.out"; then
	ok "a failed seat grant is revoked and recorded as unavailable"
else
	bad "a failed seat grant is revoked and recorded as unavailable (rc=$rc)"
fi

# (z) the hidden child options: the permission check lets the user's own
# identity through to the node check, which refuses a path that is not a
# /dev/dri card or render node; too many nodes and a missing --node are usage
# errors.
if [ "$(id -u)" -ne 0 ]; then
	ok_all=1
	for node in /etc/passwd /dev/dri/../null /dev/dri/card1/x; do
		rc=0
		"$W/drm-golden" record --pci-busid 0000:01:00.0 --identity ungranted \
			--uid "$(id -u)" --node "$node" > "$W/node.out" 2> "$W/node.err" || rc=$?
		{ [ "$rc" -eq 2 ] && [ ! -s "$W/node.out" ] \
		    && grep -q 'is not a DRM node' "$W/node.err" \
		    && ! grep -q 'refused' "$W/node.err"; } || ok_all=0
	done
	[ "$ok_all" -eq 1 ] && ok "a --node that is not a DRM node is refused after the permission check" \
		|| bad "a --node that is not a DRM node is refused"
	rc=0
	"$W/drm-golden" record --pci-busid 0000:01:00.0 --identity ungranted \
		--uid "$(id -u)" > /dev/null 2> "$W/nonode.err" || rc=$?
	{ [ "$rc" -eq 2 ] && grep -q -- '--identity needs --node' "$W/nonode.err"; } \
		&& ok "an --identity run without --node is a usage error" \
		|| bad "an --identity run without --node is a usage error"
fi
set -- --node /dev/dri/card0 --node /dev/dri/card1 --node /dev/dri/card2 --node /dev/dri/card3 \
	--node /dev/dri/card4 --node /dev/dri/card5 --node /dev/dri/card6 --node /dev/dri/card7 \
	--node /dev/dri/card8 --node /dev/dri/card9 --node /dev/dri/card10 --node /dev/dri/card11 \
	--node /dev/dri/card12 --node /dev/dri/card13 --node /dev/dri/card14 --node /dev/dri/card15 \
	--node /dev/dri/card16
rc=0
"$W/drm-golden" record --pci-busid 0000:01:00.0 "$@" > /dev/null 2> "$W/many.err" || rc=$?
{ [ "$rc" -eq 2 ] && grep -q 'too many --node' "$W/many.err"; } \
	&& ok "more --node options than a recording holds is a usage error" \
	|| bad "more --node options than a recording holds is a usage error"

# (aa) --modeset changes the calls, not only the recorded number: with the knob
# off every modeset-dependent NVIDIA ioctl is probed once, as a "modeset"
# probe that answers EOPNOTSUPP, and its pad and handle probes are not made;
# with it on the same rows keep their good, pad and handle probes.
env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" "$W/drm-golden-fake" record --fake \
	--pci-busid 0000:01:00.0 --modeset 0 --user "$(id -un)" \
	--seat-tool "$W/seat-tool.sh" --jsonl > "$W/nomodeset.jsonl" 2> /dev/null
python3 -I - "$W/nomodeset.jsonl" "$W/fresh.jsonl" <<'PY' && ok "--modeset 0 changes the NVIDIA calls to one modeset probe each" || bad "--modeset changes the calls"
import json, sys
def rows(path):
    for l in open(path):
        d = json.loads(l)
        if d.get("kind") == "record" and d["node"]["name"] == "card1" \
                and d["identity"]["name"] == "root":
            return {r["name"]: r for r in d["identity"]["nvidia"]}
off, on = rows(sys.argv[1]), rows(sys.argv[2])
for name, row in off.items():
    if name in ("grant_permissions", "revoke_permissions"):
        assert [p["probe"] for p in row["probes"]] == ["skipped"], (name, row["probes"])
    elif row["needs_modeset"]:
        kinds = [p["probe"] for p in row["probes"]]
        assert kinds == ["modeset"], (name, kinds)
        assert row["probes"][0]["errno_name"] == "EOPNOTSUPP", row["probes"]
    elif not row["needs_modeset"]:
        assert row["probes"] == on[name]["probes"], name
assert len(on["gem_map_offset"]["probes"]) == 3 and len(off["gem_map_offset"]["probes"]) == 1
PY

# (bb) the permission probes use the real display id; a call that must not
# run on a live seat, or that has no argument to give, is recorded as skipped
# with its reason and not as a fabricated answer.
python3 -I - "$W/fresh.jsonl" <<'PY' && ok "the display id is real and skipped probes say why" || bad "dpy id and skipped probes"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1" \
            and d["identity"]["name"] == "root":
        rows = {r["name"]: r for r in d["identity"]["nvidia"]}
        c = rows["get_connector_id_for_dpy_id"]["probes"][0]
        assert c["rc"] == 0 and c["connector_id"] == 1, c
        for name, why in (("grant_permissions", "never made: it would change the modeset permission of a real client"),
                ("revoke_permissions", "never made: it would change the modeset permission of a real client"),
                ("gem_prime_fence_attach", "needs a GEM handle or fence context that only NVIDIA userspace can create")):
            p = rows[name]["probes"][0]
            assert p["probe"] == "skipped" and p["rc"] == -2 and p["reason"] == why, (name, p)
        g = rows["grant_permissions"]["probes"][1]
        assert g["probe"] == "bad_handle" and g["rc"] == -1, g
PY

# (cc) a list is never cut to a fixed size: a connector with 100 more
# properties than the first 64 is recorded whole.
printf 'extra-props 100\n' > "$W/script.extra"
record_one "$W/extra.jsonl" "$W/script.extra"
python3 -I - "$W/extra.jsonl" <<'PY' && ok "a connector with 103 properties is recorded whole" || bad "counts sized from the first pass"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1" \
            and d["identity"]["name"] == "root":
        r = d["identity"]["resources"]
        assert len(r["connectors"][0]["props"]) == 103, len(r["connectors"][0]["props"])
        assert len(r["properties"]) == 105, len(r["properties"])
PY

# (dd) a count no real device has, and a list that grows between the two
# passes, are refused clearly: no fixture, a message naming the cause, status
# 2.  Both run under the address sanitizer when there is one, so an index past
# an array that was never had is caught as well as the status.
FAKE=$W/drm-golden-fake
if ( cd "$DG" && cc -std=c99 -Wall -Wextra -Werror -fsanitize=address -I "$DG/include" -I "$DG" \
    -o "$W/drm-golden-fake-asan" dg_main.c dg_count.c dg_json.c dg_json_parse.c dg_json_diff.c \
    dg_util.c dg_record.c dg_props.c dg_graph.c dg_dumb.c dg_nvidia.c dg_legacy.c dg_event.c \
    dg_node.c dg_identity.c dg_fake.c dg_fake_display.c dg_fake_nv.c dg_fake_pci.c ) > /dev/null 2>&1; then
	FAKE=$W/drm-golden-fake-asan
fi
for case in "absurd-counts:refusing CRTCs" "grow-counts:changed while it was read"; do
	printf '%s\n' "${case%%:*}" > "$W/script.refuse"
	rc=0
	env DRM_GOLDEN_FAKE_SEAT="$W/seat.state" DRM_GOLDEN_FAKE_SCRIPT="$W/script.refuse" \
		"$FAKE" record --fake --pci-busid 0000:01:00.0 --modeset 1 \
		--user "$(id -un)" --seat-tool "$W/seat-tool.sh" --jsonl > "$W/refuse.out" 2> "$W/refuse.err" || rc=$?
	if [ "$rc" -eq 2 ] && [ ! -s "$W/refuse.out" ] && grep -q "${case#*:}" "$W/refuse.err" \
	    && ! grep -q 'AddressSanitizer' "$W/refuse.err"; then
		ok "a recording that meets ${case%%:*} fails cleanly"
	else
		bad "a recording that meets ${case%%:*} fails cleanly (rc=$rc)"
		head -5 "$W/refuse.err"
	fi
done

# (ee) enum entries are decoded by the property's type: DPMS names its four
# values, a legacy blob property lists blob ids (and the blob is recorded).
python3 -I - "$W/fresh.jsonl" <<'PY' && ok "enum and blob properties are decoded by their type" || bad "property type decoding"
import json, sys
for l in open(sys.argv[1]):
    d = json.loads(l)
    if d.get("kind") == "record" and d["node"]["name"] == "card1" \
            and d["identity"]["name"] == "root":
        r = d["identity"]["resources"]
        props = {p["name"]: p for p in r["properties"] if "name" in p}
        dpms = props["DPMS"]
        assert [e["name"] for e in dpms["enum_blobs"]] == ["On", "Standby", "Suspend", "Off"], dpms
        assert dpms["blob_ids"] == []
        legacy = props["legacy_blob"]
        assert legacy["enum_blobs"] == [] and legacy["blob_ids"] == [100], legacy
        assert 100 in [b["id"] for b in r["blobs"]]
PY

# (ff) fixture input is bounded: a file over the limit is a usage error.
head -c 70000000 /dev/zero | tr '\0' ' ' > "$W/huge.jsonl"
rc=0
"$W/drm-golden" compare "$W/huge.jsonl" "$W/fresh.jsonl" > /dev/null 2> "$W/huge.err" || rc=$?
{ [ "$rc" -eq 2 ] && grep -q 'too large' "$W/huge.err"; } \
	&& ok "a fixture over the input limit is refused" \
	|| bad "a fixture over the input limit is refused (rc=$rc)"
rm -f "$W/huge.jsonl"

# (gg) the program path may be longer than any fixed buffer: the tool built
# with the address sanitizer runs from a path of over 300 bytes.
if ( cd "$DG" && cc -std=c99 -Wall -Wextra -Werror -fsanitize=address -I "$DG/include" -I "$DG" \
    -o "$W/drm-golden-asan" dg_main.c dg_count.c dg_json.c dg_json_parse.c dg_json_diff.c dg_util.c \
    dg_record.c dg_props.c dg_graph.c dg_dumb.c dg_nvidia.c dg_legacy.c dg_event.c dg_node.c \
    dg_identity.c dg_syscalls.c ) > /dev/null 2>&1; then
	deep=$W
	while [ "${#deep}" -lt 300 ]; do deep=$deep/long-directory-component-for-the-path; done
	mkdir -p "$deep" && cp "$W/drm-golden-asan" "$deep/drm-golden"
	rc=0
	"$deep/drm-golden" compare "$W/fresh.jsonl" "$W/fresh.jsonl" > /dev/null 2> "$W/asan.err" || rc=$?
	[ "$rc" -eq 0 ] && ok "a program path over 300 bytes runs clean under the address sanitizer" \
		|| { bad "a program path over 300 bytes runs under the address sanitizer (rc=$rc)"; head -5 "$W/asan.err"; }
else
	ok "a program path over 300 bytes (the address sanitizer is not available, skipped)"
fi

# (o) the man page lints clean.
if command -v mandoc > /dev/null 2>&1; then
	mandoc -T lint -W warning "$REPO/man/drm-golden.8" > "$W/lint.out" 2>&1 \
		&& [ ! -s "$W/lint.out" ] \
		&& ok "drm-golden(8) lints clean" || { bad "drm-golden(8) lints clean"; cat "$W/lint.out"; }
else
	ok "drm-golden(8) lints clean (mandoc absent, skipped)"
fi

echo "drm_golden_test.sh: $FAILS failure(s)"
[ "$FAILS" -eq 0 ] || exit 1
exit 0
