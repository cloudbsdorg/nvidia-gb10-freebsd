#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# schema_validate.py - validate JSON against the subset of JSON Schema that
# the libnvkms schema uses (draft-07 keywords: $ref into #/definitions, type
# as a word or a list of words, required, properties, additionalProperties:
# false, items, minimum, string const, oneOf).  An unknown keyword is an error, so the schema
# cannot start using something this validator silently ignores.
#
# usage: schema_validate.py SCHEMA [FILE]   (FILE or stdin: one JSON value
#        per non-empty line; exit 0 when all validate, 1 otherwise, 2 on
#        usage)
import json
import sys

KNOWN = {"$schema", "$id", "title", "description", "$ref", "definitions",
         "type", "required", "properties", "additionalProperties", "items",
         "minimum", "const", "oneOf"}


def is_type(v, t):
    if t == "object":
        return isinstance(v, dict)
    if t == "array":
        return isinstance(v, list)
    if t == "string":
        return isinstance(v, str)
    if t == "boolean":
        return isinstance(v, bool)
    if t == "integer":
        return isinstance(v, int) and not isinstance(v, bool)
    if t == "number":
        return isinstance(v, (int, float)) and not isinstance(v, bool)
    if t == "null":
        return v is None
    raise ValueError("unsupported type " + t)


def type_ok(v, t):
    types = t if isinstance(t, list) else [t]
    return any(is_type(v, one) for one in types)


def resolve(ref, root):
    if not ref.startswith("#/definitions/"):
        raise ValueError("unsupported $ref " + ref)
    name = ref[len("#/definitions/"):]
    defs = root.get("definitions")
    if not isinstance(defs, dict) or name not in defs:
        raise ValueError("unknown definition " + name)
    return defs[name]


def check_object(schema, v, root, path):
    errors = []
    props = schema.get("properties", {})
    for name in schema.get("required", []):
        if name not in v:
            errors.append(path + ": missing " + name)
    if schema.get("additionalProperties") is False:
        for name in v:
            if name not in props:
                errors.append(path + ": unexpected " + name)
    for name, sub in props.items():
        if name in v:
            errors += check(sub, v[name], root, path + "." + name)
    return errors


def check_one_of(choices, v, root, path):
    results = [check(sub, v, root, path) for sub in choices]
    matches = results.count([])
    if matches == 1:
        return []
    if matches > 1:
        return [path + ": more than one document shape matches"]
    errors = [path + ": no document shape matches"]
    for index, result in enumerate(results, 1):
        errors.extend(f"alternative {index}: {error}" for error in result)
    return errors


def check(schema, v, root, path):
    if not isinstance(schema, dict):
        raise ValueError("a schema is not an object")
    for key in schema:
        if key not in KNOWN:
            raise ValueError("unknown keyword " + key)
    if "$ref" in schema:
        return check(resolve(schema["$ref"], root), v, root, path)
    if "type" in schema and not type_ok(v, schema["type"]):
        return [path + ": expected " + json.dumps(schema["type"])]
    errors = []
    if "oneOf" in schema:
        errors.extend(check_one_of(schema["oneOf"], v, root, path))
    if "const" in schema:
        if not isinstance(schema["const"], str):
            raise ValueError("only string const is supported")
        if v != schema["const"]:
            errors.append(path + ": expected " + json.dumps(schema["const"]))
    if "minimum" in schema and isinstance(v, (int, float)) and \
            not isinstance(v, bool) and v < schema["minimum"]:
        errors.append(path + ": below the minimum")
    if isinstance(v, dict):
        errors.extend(check_object(schema, v, root, path))
    if isinstance(v, list) and "items" in schema:
        for i, item in enumerate(v):
            errors += check(schema["items"], item, root,
                path + "[" + str(i) + "]")
    return errors


INPUT_ERROR = 2


def main(argv):
    if len(argv) < 2:
        print("usage: schema_validate.py SCHEMA [FILE]", file=sys.stderr)
        return INPUT_ERROR
    try:
        with open(argv[1]) as fp:
            schema = json.load(fp)
    except (OSError, ValueError) as exc:
        print("schema_validate: cannot read the schema: " + str(exc),
              file=sys.stderr)
        return INPUT_ERROR
    text = ""
    if len(argv) > 2:
        try:
            with open(argv[2]) as fp:
                text = fp.read()
        except OSError as exc:
            print("schema_validate: cannot read the document: " + str(exc),
                  file=sys.stderr)
            return INPUT_ERROR
    else:
        text = sys.stdin.read()
    failed = 0
    # One JSON document (which may be spread over many lines) or a stream of
    # them, one per line.
    try:
        values = [("document", json.loads(text))]
    except ValueError:
        values = []
        for lineno, line in enumerate(text.splitlines(), 1):
            if not line.strip():
                continue
            try:
                values.append(("line " + str(lineno), json.loads(line)))
            except ValueError as exc:
                print("schema_validate: line %d is not JSON: %s" %
                    (lineno, exc), file=sys.stderr)
                failed += 1
    if not values and not failed:
        print("schema_validate: no JSON documents", file=sys.stderr)
        return 1
    for where, value in values:
        try:
            errors = check(schema, value, schema, where)
        except ValueError as exc:
            print("schema_validate: the schema is not supported: " + str(exc),
                  file=sys.stderr)
            return INPUT_ERROR
        for error in errors:
            print("schema_validate: " + error, file=sys.stderr)
            failed += 1
    if failed:
        print("schema_validate: %d document(s) do not match the schema" % failed,
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
