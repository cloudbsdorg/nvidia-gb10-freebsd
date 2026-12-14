# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# validate.py - check every line of a JSON Lines file against a JSON Schema.
# Usage: python3 -I validate.py SCHEMA FILE
# jsonschema is not installed on the hosts, so this checks the keywords the
# schemas of this repository use: $ref, type, const, enum, pattern, minimum,
# maximum, required, properties, additionalProperties, items and oneOf.
# Exit 0 when every line is valid (prints the line count), 1 on the first
# invalid line (prints up to 8 errors), 2 on a usage error or an unreadable
# file.
# The recorder test (tests/drm_golden_test.sh) and summarize.sh share it.
import json, re, sys

TYPES = {
    "object": lambda v: isinstance(v, dict),
    "array": lambda v: isinstance(v, list),
    "string": lambda v: isinstance(v, str),
    "integer": lambda v: isinstance(v, int) and not isinstance(v, bool),
    "boolean": lambda v: isinstance(v, bool),
    "null": lambda v: v is None,
}


def resolve(root, ref):
    node = root
    for part in ref[2:].split("/"):
        node = node[part]
    return node


def check_type(inst, sch, path):
    t = sch.get("type")
    if t is None:
        return []
    if any(TYPES[ty](inst) for ty in (t if isinstance(t, list) else [t])):
        return []
    return ["%s: type %s, got %s" % (path, t, type(inst).__name__)]


def check_scalar(inst, sch, path):
    errs = []
    if "const" in sch and inst != sch["const"]:
        errs.append("%s: const" % path)
    if "enum" in sch and inst not in sch["enum"]:
        errs.append("%s: enum %s" % (path, sch["enum"]))
    if "pattern" in sch and isinstance(inst, str) and not re.search(sch["pattern"], inst):
        errs.append("%s: pattern" % path)
    if isinstance(inst, (int, float)):
        if "minimum" in sch and inst < sch["minimum"]:
            errs.append("%s: minimum" % path)
        if "maximum" in sch and inst > sch["maximum"]:
            errs.append("%s: maximum" % path)
    return errs


def check_object(root, inst, sch, path):
    errs = ["%s: missing %s" % (path, req) for req in sch.get("required", []) if req not in inst]
    props = sch.get("properties", {})
    closed = sch.get("additionalProperties", True) is False
    for k, v in inst.items():
        if k in props:
            errs += check(root, v, props[k], "%s.%s" % (path, k))
        elif closed:
            errs.append("%s: extra %s" % (path, k))
    return errs


def check(root, inst, sch, path):
    if "$ref" in sch:
        return check(root, inst, resolve(root, sch["$ref"]), path)
    errs = check_type(inst, sch, path)
    if errs:
        return errs
    errs = check_scalar(inst, sch, path)
    if isinstance(inst, dict):
        errs += check_object(root, inst, sch, path)
    if isinstance(inst, list) and "items" in sch:
        for i, v in enumerate(inst):
            errs += check(root, v, sch["items"], "%s[%d]" % (path, i))
    if "oneOf" in sch:
        n = sum(1 for sub in sch["oneOf"] if not check(root, inst, sub, path))
        if n != 1:
            errs.append("%s: oneOf matched %d" % (path, n))
    return errs


def main():
    if len(sys.argv) != 3:
        print("usage: validate.py SCHEMA FILE", file=sys.stderr)
        return 2
    try:
        schema = json.load(open(sys.argv[1]))
        lines = open(sys.argv[2]).read().splitlines()
    except (OSError, ValueError) as e:
        print("validate.py: %s" % e, file=sys.stderr)
        return 2
    n = 0
    for line in lines:
        line = line.strip()
        if not line:
            continue
        n += 1
        try:
            doc = json.loads(line)
        except ValueError as e:
            print("line %d: not JSON: %s" % (n, e))
            return 1
        errs = check(schema, doc, schema, "$")
        if errs:
            print("line %d:" % n)
            print("\n".join(errs[:8]))
            return 1
    print("%d lines" % n)
    return 0


sys.exit(main())
