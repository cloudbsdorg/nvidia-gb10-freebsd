# SPDX-License-Identifier: BSD-2-Clause
from contextlib import redirect_stdout
import io
import json
import os
import platform
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import bench

root = Path(sys.argv.pop()).resolve()
env = dict(os.environ, NVRM_BACKEND="fake", NVRM_FAKE_PROFILE="discrete",
           LD_LIBRARY_PATH=str(root))


FIRST = "0000:0d:00.0"
SECOND = "0000:0d:01.0"


def run(side, fault="", *options):
    return subprocess.run([sys.executable, "bench.py", side, root / side,
                           "fixture", "test-driver", "1", "--fixture", *options],
                          env=dict(env, FAULT=fault), capture_output=True,
                          text=True, timeout=60)


class Proof(unittest.TestCase):
    def test_pair(self):
        from bench import compare
        pair = []
        for side in ("native", "cuda"):
            result = run(side)
            self.assertEqual(result.returncode, 0, result.stderr)
            pair.append(json.loads(result.stdout))
            self.assertEqual(pair[-1]["kernel"], platform.machine())
        a, b = pair
        self.assertIn("missing", compare(a, b))
        for key in ("machine", "gpu", "pci", "version", "system", "driver"):
            with self.assertRaises(ValueError):
                compare(a, dict(b, **{key: ""}))
        for change in ({"machine": "other"}, {"gpu": "other"}, {"pci": "10de:ffff"},
                       {"version": 2}, {"image": {}}, {"driver": " "}, {"fixture": False}):
            with self.assertRaises(ValueError):
                compare(a, dict(b, **change))
        for change in ({"checked": False}, {"samples": []}):
            with self.assertRaises(ValueError):
                compare(a, dict(b, rows=[dict(b["rows"][0], **change)] + b["rows"][1:]))


    def test_slots(self):
        pair = []
        for side, address in (("native", FIRST), ("cuda", SECOND)):
            result = run(side, "", "--pci-address", address)
            self.assertEqual(result.returncode, 0, result.stderr)
            pair.append(json.loads(result.stdout))
        a, b = pair
        self.assertEqual((a["gpu"], a["pci"]), (b["gpu"], b["pci"]))
        with self.assertRaisesRegex(ValueError, "different pci_address"):
            bench.compare(a, b)
        self.assertEqual((a["pci_address"], b["pci_address"]), (FIRST, SECOND))
        public = bench.publish(a)
        self.assertNotIn("pci_address", public)
        with self.assertRaisesRegex(ValueError, "raw"):
            bench.compare(public, b)
        wrong = run("native", "", "--pci-address", SECOND)
        self.assertNotEqual(wrong.returncode, 0)
        self.assertFalse(wrong.stdout)

    def test_schema(self):
        result = run("native")
        self.assertEqual(result.returncode, 0, result.stderr)
        valid = json.loads(result.stdout)
        bad = [
            dict(valid, driver=""), dict(valid, firmware=" \t\N{NO-BREAK SPACE}"),
            dict(valid, pci="garbage"), dict(valid, pci="10de:١٢٣٤"),
            dict(valid, image=dict(valid["image"], sha256="a")),
            dict(valid, image=dict(valid["image"], sha256="a" * 64 + "\n")),
            dict(valid, copy="DtoD"),
            dict(valid, pci_address="0000:0d:ff.9"),
            dict(valid, rows=[dict(valid["rows"][0], name="copy")]),
        ]
        for index, doc in enumerate(bad):
            with self.subTest(index=index):
                self.assertTrue(bench.check_schema(bench.SCHEMA, doc, bench.SCHEMA, "$"))
                with self.assertRaises(ValueError):
                    bench.validate_metadata(doc)

    def test_ptx_snapshot(self):
        with TemporaryDirectory(dir=root) as tmp:
            folder = Path(tmp)
            source = folder / "source.ptx"
            original = bench.PTX.read_bytes()
            source.write_bytes(original)
            worker = folder / "worker"
            worker.write_text(f"""#!{sys.executable}
from pathlib import Path
assert Path("affine.ptx").read_bytes() == {original!r}
Path({str(source)!r}).write_bytes(b"replacement")
print("10de:2d04 NVIDIA Test Graphics Adapter\\n{FIRST}\\nunknown\\nunknown")
for name, arg in {list(bench.schedule(dict(side="native", fixture=True)))!r}:
    print(name, arg, "1 2 3")
Path("image").write_bytes(b"image")
""")
            worker.chmod(0o700)
            args = SimpleNamespace(side="native", worker=worker, fixture=True,
                                   loops=bench.DEFAULT_LOOPS, machine="fixture",
                                   driver="driver", version="1", firmware=None,
                                   clocks=None, pci_address=None)
            output = io.StringIO()
            with patch.object(bench, "PTX", source), redirect_stdout(output):
                bench.run(args)
            self.assertEqual(source.read_bytes(), b"replacement")
            self.assertEqual(json.loads(output.getvalue())["ptx"], bench.digest(original))

    def test_native_compiler(self):
        ptx = bench.PTX.read_bytes()
        code = b"\x00\x01\n\xff"
        valid = b"NVPTXIMG 1\nentry affine 4 8 0 0\n" + code + b"\nend\n"
        bad = (valid.replace(b"NVPTXIMG 1", b"NVPTXIMG 2"),
               valid.replace(b"affine 4", b"affine 5"),
               valid.replace(b"affine 4 8", b"affine 4 invalid"),
               valid.replace(b"affine 4 8 0", b"affine 4 8 1"))
        with TemporaryDirectory(dir=root) as tmp:
            folder = Path(tmp)
            compiler = folder / "nvptx-compile"
            compiler.write_text(f"""#!{sys.executable}
from pathlib import Path
import sys
assert sys.argv[1:] == ["--sm", "120"]
assert sys.stdin.buffer.read() == {ptx!r}
sys.stdout.buffer.write(Path(__file__).with_name("answer").read_bytes())
""")
            compiler.chmod(0o700)
            with patch.dict(os.environ, PATH=str(folder) + os.pathsep + os.environ["PATH"]):
                (folder / "answer").write_bytes(valid)
                bench.compile_native(folder, ptx)
                self.assertEqual((folder / "sass").read_bytes(), b"4 8\n" + code)
                for answer in bad:
                    with self.subTest(answer=answer):
                        (folder / "sass").unlink(missing_ok=True)
                        (folder / "answer").write_bytes(answer)
                        with self.assertRaises(ValueError):
                            bench.compile_native(folder, ptx)
                        self.assertFalse((folder / "sass").exists())

    def test_ptx_constants(self):
        ptx = bench.PTX.read_text()
        fma = re.findall(r"^\s*fma\.rn\.f32 %x, %x, 0f(\w{8}), 0f(\w{8});$",
                         ptx, re.ASCII | re.MULTILINE)
        increment = re.findall(r"^\s*add\.rn\.f32 %x, %x, 0f(\w{8});$",
                               ptx, re.ASCII | re.MULTILINE)
        self.assertEqual((len(fma), len(increment)), (1, 1))
        constants = [struct.unpack(">f", bytes.fromhex(bits))[0]
                     for bits in (*fma[0], increment[0])]
        verifier = (bench.HERE / "common.h").read_text()
        names = ("affine_scale", "affine_bias", "affine_step")
        expected = []
        for name in names:
            value = re.search(rf"\b{name} = (\d+)", verifier, re.ASCII)
            self.assertIsNotNone(value, name)
            expected.append(int(value[1]))
        self.assertEqual(constants, expected)


def plant(side, fault):
    def check(self):
        result = run(side, fault)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(fault, result.stderr)
        self.assertFalse(result.stdout)
    return check


for backend in ("native", "cuda"):
    for defect in ("byte", "stale", "missing", "empty"):
        setattr(Proof, f"test_{backend}_{defect}", plant(backend, defect))

Proof.test_cuda_element = plant("cuda", "element")
unittest.main()
