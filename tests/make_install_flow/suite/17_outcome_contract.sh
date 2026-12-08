#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 17 of 18: outcome contract
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- the outcome contract: what each outcome names -------------------------
#
# The summary says what happened.  An installed install names its next steps;
# a blocked one names its blocker and that blocker's fix; an interrupted one
# names how to resume it.  An install that did not happen never names the
# next steps of an install that did.
# The functions come from make.sh by name, into a file of their own: the
# summary is what the driver emits, not what a patched copy of it emits.
fn_extract "$repo/scripts/make/install.sh" install_summary install_next_list install_next_steps \
    install_next_note install_next_root_note install_next_staged_note install_next_notes \
    install_root_method install_nvrm_command install_schema_fields root_cmd su_quote \
    install_next_add install_next_render install_next_parse install_resume_command \
    > "$S/summary-fns.sh"
summary_outcome() {
	(
		. "$S/hook-fns.sh"
		. "$S/summary-fns.sh"
		_so_outcome=$1
		_rmstub=$2
		root_method() { printf '%s\n' "$_rmstub"; }
		DESTDIR=${4:-}
		PREFIX=${5:-/usr/local}
		# the version the driver emits, read from the driver itself
		install_schema_version=$(sed -n 's/^install_schema_version=//p' "$repo/scripts/make/install.sh")
		install_records='/boot/modules/nvidia.ko|555
'
		install_blockers='licence|the NVIDIA driver licence is not accepted|make install ACCEPT_NVIDIA_LICENSE=1
'
		MK_JSON=$3
		install_summary "$_so_outcome"
	)
}
# An installed install: the next steps and the note, and no resume.
_out_installed=$(summary_outcome installed none 0)
_out_installed_json=$(summary_outcome installed none 1)
if printf '%s\n' "$_out_installed" | grep -q '^next: kenv hw.nvidia.registry.EnableGpuFirmware=1$' \
    && printf '%s\n' "$_out_installed" | grep -q '^install: installed$' \
    && ! printf '%s\n' "$_out_installed" | grep -q '^resume: ' \
    && printf '%s\n' "$_out_installed_json" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["kind"] == "summary" and d["outcome"] == "installed", d
assert any(x.endswith("kenv hw.nvidia.registry.EnableGpuFirmware=1") for x in d["next"]), d["next"]
assert "note" in d, d
assert "resume" not in d, d.get("resume")
'; then
	ok "an installed install names its next steps and no resume"
else
	bad "the installed summary: $(printf '%s\n' "$_out_installed" | tr '\n' ' ')"
fi
# A blocked install: the blocker and its fix, and nothing else.
_out_blocked=$(summary_outcome blocked none 0)
_out_blocked_json=$(summary_outcome blocked none 1)
if printf '%s\n' "$_out_blocked" | grep -q '^blocked licence: the NVIDIA driver licence is not accepted$' \
    && printf '%s\n' "$_out_blocked" | grep -q '^fix: make install ACCEPT_NVIDIA_LICENSE=1$' \
    && printf '%s\n' "$_out_blocked" | grep -q '^install: blocked$' \
    && ! printf '%s\n' "$_out_blocked" | grep -q '^next: ' \
    && ! printf '%s\n' "$_out_blocked" | grep -q '^resume: ' \
    && printf '%s\n' "$_out_blocked_json" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["kind"] == "summary" and d["outcome"] == "blocked", d
assert d["next"] == [], d["next"]
assert "note" not in d, d.get("note")
assert "resume" not in d, d.get("resume")
b = d["blockers"][0]
assert b["name"] == "licence" and b["fix"] == "make install ACCEPT_NVIDIA_LICENSE=1", d["blockers"]
'; then
	ok "a blocked install names its blocker and its fix only"
else
	bad "the blocked summary: $(printf '%s\n' "$_out_blocked" | tr '\n' ' ')"
fi
# An interrupted install: how to resume it, and no next steps.
_out_interrupted=$(summary_outcome interrupted none 0 /stage)
_out_interrupted_json=$(summary_outcome interrupted none 1 /stage)
if printf '%s\n' "$_out_interrupted" | grep -q "^resume: make install DESTDIR='/stage'$" \
    && printf '%s\n' "$_out_interrupted" | grep -q '^install: interrupted$' \
    && ! printf '%s\n' "$_out_interrupted" | grep -q '^next: ' \
    && printf '%s\n' "$_out_interrupted_json" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["kind"] == "summary" and d["outcome"] == "interrupted", d
assert d["next"] == [], d["next"]
assert "note" not in d, d.get("note")
assert d["resume"] == "make install DESTDIR='"'"'/stage'"'"'", d.get("resume")
'; then
	ok "an interrupted install names how to resume it and no next steps"
else
	bad "the interrupted summary: $(printf '%s\n' "$_out_interrupted" | tr '\n' ' ')"
fi

# Every row of the machine output is described by the schema of the contract
# it names: the progress rows and the summary row both validate.
if python3 -I - "$repo" "$S/installed.jsonl" "$S/blocked.json" <<'PEOF'
import json, os, re, sys
repo = sys.argv[1]
schema = json.load(open(os.path.join(repo, "schema/make-install-2.schema.json")))


def validate(node, doc, root):
    if "$ref" in node:
        ref = node["$ref"]
        assert ref.startswith("#/"), ref
        target = root
        for part in ref[2:].split("/"):
            target = target[part]
        return validate(target, doc, root)
    if "oneOf" in node:
        errors = []
        for sub in node["oneOf"]:
            try:
                return validate(sub, doc, root)
            except AssertionError as exc:
                errors.append(str(exc))
        raise AssertionError("no branch of the union matched: " + "; ".join(errors))
    if "const" in node:
        assert doc == node["const"], (doc, node["const"])
    if "enum" in node:
        assert doc in node["enum"], (doc, node["enum"])
    kind = node.get("type")
    if kind == "object":
        assert isinstance(doc, dict), doc
        props = node.get("properties", {})
        for name in node.get("required", []):
            assert name in doc, "missing " + name
        if node.get("additionalProperties") is False:
            for name in doc:
                assert name in props, "unexpected property " + name
        for name, value in doc.items():
            if name in props:
                validate(props[name], value, root)
    elif kind == "array":
        assert isinstance(doc, list), doc
        for item in doc:
            validate(node["items"], item, root)
    elif kind == "string":
        assert isinstance(doc, str), doc
        if "minLength" in node:
            assert len(doc) >= node["minLength"], doc
        if "pattern" in node:
            assert re.search(node["pattern"], doc), doc
    elif kind == "integer":
        assert isinstance(doc, int) and not isinstance(doc, bool), doc
        if "minimum" in node:
            assert doc >= node["minimum"], doc


rows = [json.loads(line) for line in open(sys.argv[2]) if line.strip()]
assert len(rows) > 1, rows
for row in rows:
    validate(schema, row, schema)
for path in (sys.argv[3],):
    doc = json.load(open(path))
    validate(schema, doc, schema)
fixture = json.load(open(os.path.join(repo, "tests/fixtures/make-install.json")))
validate(schema, fixture, schema)
# The registered progress sample: every row of it is one of the two shapes
# the contract has, and its progress rows carry the same keys as the rows a
# real run emits.
progress_sample = os.path.join(repo, "tests/fixtures/make-install-progress.jsonl")
sample_rows = [json.loads(line) for line in open(progress_sample) if line.strip()]
assert sample_rows, "the progress sample is empty"
for row in sample_rows:
    validate(schema, row, schema)
real_progress = [r for r in rows if r.get("kind") == "progress"]
sample_progress = [r for r in sample_rows if r.get("kind") == "progress"]
assert sample_progress, sample_rows
assert set(sample_progress[0]) == set(real_progress[0]), (sample_progress[0], real_progress[0])
# Every registered sample names a fixture that is there.
samples = json.load(open(os.path.join(repo, "schema/samples.json")))["samples"]
for sample in samples:
    assert os.path.isfile(os.path.join(repo, sample["fixture"])), sample
PEOF
then ok "every row of the machine output validates against the schema it names"
else bad "the machine output does not validate against its own schema"; fi
