#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 4 of 13: json modes against the schema
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- JSON modes against the schema --------------------------------------
export NVRM_BACKEND=fake
for p in discrete unified unknown sparse discrete,unified discrete,unified,unknown,sparse; do
	NVRM_FAKE_PROFILE=$p $INFO --json >"$W/out.json"
	rc=$?
	expect_rc "--json rc, profile $p" $rc 0
	$VAL "$W/out.json"
	rc=$?
	expect_rc "--json validates, profile $p" $rc 0
	NVRM_FAKE_PROFILE=$p $INFO --jsonl >"$W/out.jsonl"
	rc=$?
	expect_rc "--jsonl rc, profile $p" $rc 0
	$VAL "$W/out.jsonl"
	rc=$?
	expect_rc "--jsonl validates (header, devices, end), profile $p" $rc 0
done
# the gpu group is one JSON object per device (no duplicate key) holding the
# rows appended after 1.0, and each field is listed once per GPU in the text
NVRM_FAKE_PROFILE=discrete,unified $INFO --json >"$W/grp.json"
NVRM_FAKE_PROFILE=discrete,unified $INFO >"$W/grp.txt"
python3 -I - "$W/grp.json" "$W/grp.txt" <<'PY'
import json, sys
def no_dups(pairs):
    keys = [k for k, _ in pairs]
    assert len(keys) == len(set(keys)), keys
    return dict(pairs)
raw = open(sys.argv[1]).read()
doc = json.loads(raw, object_pairs_hook=no_dups)
assert raw.count('"gpu":{') == len(doc["devices"]) == 2, raw.count('"gpu":{')
for d in doc["devices"]:
    assert "rm_sm_version" in d["gpu"] and "compute_capability_major" in d["gpu"]
txt = open(sys.argv[2]).read().split("\n")
heads = [l for l in txt if l.startswith("GPU ")]
assert len(heads) == 2, heads
for name in ("rm_sm_version", "uuid"):
    assert sum(1 for l in txt if l.split()[:1] == [name]) == 2, name
PY
rc=$?
expect_rc "JSON: one gpu key per device with the appended rows; text: each field once per GPU" $rc 0
# --json is one line, one document
NVRM_FAKE_PROFILE=discrete,unified $INFO --json | wc -l | grep -qx ' *1'
rc=$?
expect_rc "--json is exactly one document on one line" $rc 0
NVRM_FAKE_PROFILE=discrete,unified $INFO --jsonl | wc -l | grep -qx ' *4'
rc=$?
expect_rc "--jsonl has header + 2 devices + end" $rc 0
# the schema output is valid JSON and is the committed file
$INFO --schema | cmp -s - "$SCHEMA"
rc=$?
expect_rc "--schema equals the committed schema" $rc 0
python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' "$SCHEMA"
rc=$?
expect_rc "the schema parses as JSON" $rc 0
# unavailable values are shaped, with a reason, never a fake number
NVRM_FAKE_PROFILE=sparse $INFO --json >"$W/sparse.json"
python3 -I - "$W/sparse.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))["devices"][0]
n_un = 0
for g in ("identity", "gpu", "memory"):
    for k, v in d[g].items():
        if v["available"] is False:
            n_un += 1
            assert v["reason_id"] and v["reason"], (g, k)
        else:
            assert "value" in v and "reason" not in v, (g, k)
assert n_un >= 20, n_un
caps = d["capabilities"]
# the first seven are reported by the backend, which knows nothing of the sparse GPU;
# the two the library derives from the backend are there with the source derived
assert all(not c["available"] and c["reason_id"] for c in caps[:7])
assert all(c["available"] and c["source"] == "derived" for c in caps[7:])
PY
rc=$?
expect_rc "sparse GPU: every missing value says available:false with a reason" $rc 0
NVRM_FAKE_PROFILE=unified $INFO --json | python3 -I -c "
import json,sys
d=json.load(sys.stdin)['devices'][0]
assert d['memory']['vram_size']=={'available':True,'value':0,'source':'rm'}, d['memory']['vram_size']
assert d['gpu']['chip_id']['value']==0x1bb
assert d['gpu']['sm_version_minor']['value']==1
assert [c['index'] for c in d['capabilities']]==list(range(len(d['capabilities']))) and len(d['capabilities'])>=7
"
rc=$?
expect_rc "unified GPU: VRAM is available and 0, chip 0x1bb, SM 12.1, caps indexed 0..6" $rc 0

# validator mutants: each broken document must be refused
NVRM_FAKE_PROFILE=discrete $INFO --json >"$W/good.json"
python3 -I - "$W/good.json" "$W" <<'PY'
import json, sys, copy
good = json.load(open(sys.argv[1]))
w = sys.argv[2]
def dump(name, d):
    open("%s/mut-%s.json" % (w, name), "w").write(json.dumps(d) + "\n")
m = copy.deepcopy(good); del m["devices"][0]["identity"]["uuid"]; dump("missing", m)
m = copy.deepcopy(good); m["devices"][0]["gpu"]["extra"] = 1; dump("extra", m)
m = copy.deepcopy(good); m["devices"][0]["gpu"]["sm_count"]["value"] = "36"; dump("type", m)
m = copy.deepcopy(good); m["devices"][0]["memory"]["numa_node"]["reason_id"] = "made_up"; dump("reason", m)
m = copy.deepcopy(good); m["schema"] = "nvrm-info/1"; dump("schema", m)
m = copy.deepcopy(good); m["devices"][0]["gpu"]["sm_count"]["value"] = -1; dump("negative", m)
m = copy.deepcopy(good); m["versions"]["driver"]["major"] = 4294967295; dump("max-boundary", m)
m = copy.deepcopy(good); m["versions"]["driver"]["major"] = 4294967296; dump("maximum", m)
m = copy.deepcopy(good); m["devices"][0]["capabilities"].pop(); dump("caps", m)
m = copy.deepcopy(good); m["devices"][0]["gpu"]["classes"]["value"] = ["x"]; dump("list", m)
m = copy.deepcopy(good); m["devices"][0]["memory"]["numa_node"] = {"available": True, "reason": "x"}; dump("both", m)
m = copy.deepcopy(good); m["kind"] = "bogus"; dump("kind", m)
ncap = len(good["devices"][0]["capabilities"])
for i in range(ncap):
    m = copy.deepcopy(good); m["devices"][0]["capabilities"][i]["name"] = "renamed"; dump("capname%d" % i, m)
    m = copy.deepcopy(good); m["devices"][0]["capabilities"][i]["index"] = (i + 1) % ncap; dump("capindex%d" % i, m)
m = copy.deepcopy(good); c = m["devices"][0]["capabilities"]; c[1], c[2] = c[2], c[1]; dump("capswap", m)
m = copy.deepcopy(good); m["devices"][0]["capabilities"].append(copy.deepcopy(m["devices"][0]["capabilities"][0])); dump("capmore", m)
PY
CAPMUT=
NCAP=$(python3 -I -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["devices"][0]["capabilities"]))' "$W/good.json")
i=0; while [ "$i" -lt "$NCAP" ]; do CAPMUT="$CAPMUT capname$i capindex$i"; i=$((i + 1)); done
[ "$NCAP" -ge 7 ]; rc=$?
expect_rc "validator mutants: one rename and one reindex for each of the $NCAP capability flags" $rc 0
for m in missing extra type reason schema negative maximum caps list both kind $CAPMUT capswap capmore; do
	$VAL "$W/mut-$m.json" >/dev/null
	rc=$?
	if [ $rc -eq 1 ]; then ok "validator mutant refused: $m"; else bad "validator accepted mutant $m (rc=$rc)"; fi
done
$VAL "$W/mut-max-boundary.json" >/dev/null
rc=$?
expect_rc "validator accepts the exact uint32 maximum" $rc 0

