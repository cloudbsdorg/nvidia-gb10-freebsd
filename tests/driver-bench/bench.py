# SPDX-License-Identifier: BSD-2-Clause
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
PTX = HERE / "affine.ptx"
VERSION = 1
ROUNDS = 101
TRIALS = 3
DEFAULT_LOOPS = 20000
LABEL = "Different image formats, compute including the compiler"
SCHEMA = json.loads((HERE / "run.schema.json").read_text())
check_schema = runpy.run_path(str(HERE.parent / "libnvrm/schema_validate.py"))["check"]


def digest(blob):
    return {"bytes": len(blob), "sha256": hashlib.sha256(blob).hexdigest()}


def compile_native(folder, ptx):
    blob = subprocess.check_output(["nvptx-compile", "--sm", "120"],
                                   input=ptx, timeout=60)
    header, entry, body = blob.split(b"\n", 2)
    kind, name, size, regs, shared, local = entry.split()
    if (header, kind, name, shared, local) != (b"NVPTXIMG 1", b"entry", b"affine", b"0", b"0"):
        raise ValueError("unsupported kernel")
    if not (size.isdigit() and regs.isdigit()):
        raise ValueError("invalid compiler metadata")
    code_bytes = int(size)
    if not code_bytes or body[code_bytes:] != b"\nend\n":
        raise ValueError("invalid code length")
    (folder / "sass").write_bytes(size + b" " + regs + b"\n" + body[:code_bytes])


def row(name, arg, samples):
    if not samples:
        raise ValueError("empty sample list")
    ordered = sorted(samples)
    return dict(name=name, arg=arg, samples=samples, checked=True,
                median=ordered[len(samples)//2],
                p99=ordered[math.ceil(len(samples)*.99)-1])


def schedule(doc):
    yield from (("submit", n) for n in (1, 16, 256))
    if doc["side"] == "native" and doc["fixture"]:
        yield "store", 1
        return
    yield "affine", 1
    yield "loop", doc["loops"]
    if doc["side"] == "cuda":
        yield from (("copy", 1 << n) for n in range(12, 29))


def validate_metadata(doc):
    errors = check_schema(SCHEMA, doc, SCHEMA, "$")
    if errors:
        raise ValueError(errors[0])


def validate(doc, ptx):
    validate_metadata(doc)
    if doc["ptx"] != digest(ptx):
        raise ValueError("program mismatch")
    expected = TRIALS if doc["fixture"] else ROUNDS
    if [(r["name"], r["arg"]) for r in doc["rows"]] != list(schedule(doc)):
        raise ValueError("incomplete schedule")
    for r in doc["rows"]:
        samples = r["samples"]
        if len(samples) != expected:
            raise ValueError("invalid samples")
        if r["checked"] is not True or r != row(r["name"], r["arg"], samples):
            raise ValueError("failed check or inconsistent statistics")


def compare(a, b):
    ptx = PTX.read_bytes()
    for doc in (a, b):
        validate(doc, ptx)
        if "pci_address" not in doc:
            raise ValueError("compare requires private raw files")
    keys = ("machine", "gpu", "pci", "pci_address", "version", "fixture", "loops", "ptx")
    for key in keys:
        if a[key] != b[key]:
            raise ValueError("different " + key)
    def columns(doc):
        return {(r["name"], r["arg"]): f'{r["median"]}/{r["p99"]}' for r in doc["rows"]}
    left, right = columns(a), columns(b)
    lines = [LABEL, f'median/p99 ns\t{a["driver"]}\t{b["driver"]}']
    if a["fixture"]:
        lines.insert(1, "fixtures only")
    for key in dict.fromkeys([*left, *right]):
        lines.append(f'{key[0]} {key[1]}\t{left.get(key,"missing")}\t{right.get(key,"missing")}')
    return "\n".join(lines)


def publish(doc):
    validate(doc, PTX.read_bytes())
    return {key: value for key, value in doc.items() if key != "pci_address"}


def pci_address(value):
    address = value.lower()
    domain, colon, rest = address.partition(":")
    if len(domain) > 4:
        address = domain.lstrip("0").zfill(4) + colon + rest
    pattern = SCHEMA["properties"]["pci_address"]["pattern"]
    if not re.search(pattern, address, re.ASCII):
        raise ValueError("invalid PCI address")
    return address


def telemetry(args, bus, lines):
    if args.side == "native":
        return lines.pop(0), lines.pop(0)
    if args.fixture:
        return "unknown", "unknown"
    try:
        output = subprocess.check_output(
            ["nvidia-smi", "-i", bus, "--query-gpu=clocks.sm,clocks.mem",
             "--format=csv,noheader"], timeout=5, text=True, stderr=subprocess.DEVNULL)
        return "unknown", output.strip() or "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unknown", "unknown"


def run(args):
    exe = args.worker.resolve()
    if not 2 <= args.loops <= 1000000:
        raise ValueError("loop count")
    ptx = PTX.read_bytes()
    with tempfile.TemporaryDirectory(dir=os.getenv("TMPDIR", Path.cwd())) as work:
        folder = Path(work)
        (folder / "affine.ptx").write_bytes(ptx)
        if args.side == "native" and not args.fixture:
            compile_native(folder, ptx)
        command = [exe, str(int(args.fixture)), str(args.loops), args.pci_address or ""]
        proc = subprocess.run(command, cwd=folder,
                              stdout=subprocess.PIPE, text=True, timeout=300, check=True)
        binary = digest((folder / "image").read_bytes())
    identity, address, *lines = proc.stdout.splitlines()
    pci, gpu = identity.split(" ", 1)
    if args.pci_address and address != args.pci_address:
        raise ValueError("worker selected a different PCI address")
    firmware, clocks = telemetry(args, address, lines)
    rows = []
    for line in lines:
        name, arg, *samples = line.split()
        rows.append(row(name, int(arg), list(map(int, samples))))
    doc = dict(notice=LABEL, schema="driver-bench/1", version=VERSION, machine=args.machine,
               system=platform.system(), release=platform.release(), kernel=platform.machine(),
               driver=args.driver, driver_version=args.version, firmware=args.firmware or firmware,
               clocks=args.clocks or clocks, gpu=gpu, pci=pci, pci_address=address,
               side=args.side, fixture=args.fixture,
               loops=args.loops, worker=digest(exe.read_bytes()), image=binary,
               ptx=digest(ptx), rows=rows,
               copy="missing" if args.side == "native" else "DtoD")
    validate(doc, ptx)
    print(json.dumps(doc))


def parse_args():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="side", required=True)
    pair = sub.add_parser("compare")
    pair.add_argument("files", type=Path, nargs=2)
    public = sub.add_parser("publish")
    public.add_argument("file", type=Path)
    for side in ("native", "cuda"):
        cmd = sub.add_parser(side)
        cmd.add_argument("worker", type=Path)
        cmd.add_argument("machine")
        cmd.add_argument("driver")
        cmd.add_argument("version")
        cmd.add_argument("--pci-address", type=pci_address)
        cmd.add_argument("--firmware")
        cmd.add_argument("--clocks")
        cmd.add_argument("--fixture", action="store_true")
        cmd.add_argument("--loops", type=int, default=DEFAULT_LOOPS)
    return parser.parse_args()


def main():
    args = parse_args()
    if args.side == "compare":
        print(compare(*(json.loads(p.read_text()) for p in args.files)))
    elif args.side == "publish":
        print(json.dumps(publish(json.loads(args.file.read_text()))))
    else:
        run(args)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
