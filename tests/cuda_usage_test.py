# SPDX-License-Identifier: BSD-2-Clause
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / 'tools/cuda-usage'


class Usage(unittest.TestCase):
    def test_inventory(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'tests').mkdir()
            (root / 'tests/test.c').write_text('cudaOnlyTest();')
            (root / 'file.cu').write_text(
                '#include <cuda.h>\n/* cudaGhost(); */ cudaMissing();\n'
                'lookup("cuLoad"); // cudaComment\n')
            result = json.loads(subprocess.check_output(
                [TOOL, root, '--json'], text=True))
            self.assertEqual(result['version'], 1)
            rows = result['usage']
            self.assertEqual(set(rows), {'cuda.h', 'cudaMissing', 'cuLoad'})
            self.assertEqual(rows['cuLoad']['lookup'], ['file.cu:3'])
            self.assertEqual(rows['cudaMissing']['status'], 'missing')
            self.assertEqual(result['devices']['file.cu']['stage'], 'unprobed')


    def test_library_and_objects(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tree = root / 'src'
            tree.mkdir()
            (root / 'tests').mkdir()
            (root / 'include').mkdir()
            (root / 'tests/test.c').write_text('void check(void) { cudaReal(); }')
            (root / 'include/cuda.h').write_text(
                'void cudaAbsent(void);\ntypedef int cudaError_t;')
            (tree / 'helpers.cpp').write_text(
                '#define CUDA_LOCAL(expr) expr\nCUDA_LOCAL(cudaError_t(0));\n'
                '#if __has_include(<vector>)\n#endif\n')
            (tree / 'main.c').write_text('cudaReal(); cudaAbsent(); cudaDenied();')
            (root / 'lib.c').write_text('void cudaReal(void) {} void cudaDenied(void) {}')
            (root / 'client.c').write_text(
                'void cuIndirect(void); void run(void) { cuIndirect(); }')
            (root / 'needed').write_text('cudaReal')
            (root / 'refuses').write_text('cudaDenied')
            subprocess.run(['cc', '-shared', '-o', 'lib.so', 'lib.c'], cwd=root, check=True)
            subprocess.run(['cc', '-c', 'client.c'], cwd=root, check=True)
            rows = json.loads(subprocess.check_output([
                TOOL, tree, '--json', '--ours', root, '--objects', root,
                '--sdk', root, '--library', root / 'lib.so',
                '--required', root / 'needed', '--refuses', root / 'refuses']))['usage']
            self.assertEqual(rows['cudaReal']['status'], 'tested')
            self.assertTrue(rows['cudaReal']['needed'])
            self.assertEqual(rows['cudaReal']['test'], 'tests/test.c:1')
            self.assertEqual(rows['cudaAbsent']['status'], 'missing')
            self.assertEqual(rows['cudaError_t']['status'], 'untested')
            self.assertNotIn('CUDA_LOCAL', rows)
            self.assertNotIn('__has_include', rows)
            self.assertEqual(rows['cudaDenied']['status'], 'refuses')
            self.assertEqual(rows['cuIndirect']['undefined'], ['client.o'])

    def test_pipeline(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ['accepted', 'broken', 'one', 'two']:
                (root / (name + '.cu')).touch()
            (root / 'include').mkdir()
            frontend = root / 'frontend'
            frontend.write_text("""#!/bin/sh
while [ "$#" -gt 3 ]; do shift; done
case "$1" in
*broken.cu) echo 'error: bad source' >&2; exit 1;;
*accepted.cu) echo '.entry good()' > "$3";;
*) echo '.entry bad()' > "$3";;
esac
""")
            compiler = root / 'compiler'
            compiler.write_text("""#!/bin/sh
if grep -q good; then exit 0; fi
echo 'compiler: 12:4: unsupported' >&2
exit 1
""")
            for tool in [frontend, compiler]:
                tool.chmod(0o755)
            result = json.loads(subprocess.check_output([
                TOOL, root, '--json', '--ours', root, '--sdk', root,
                '--clang', frontend, '--compiler', compiler, '--ptx', root / 'out']))
            self.assertEqual(result['results'][0], ['compiler unsupported', 2])
            self.assertEqual(result['devices']['broken.cu']['stage'], 'clang')
            self.assertEqual(result['devices']['accepted.cu']['entries'], ['good'])
            self.assertEqual(result['devices']['accepted.cu']['stage'], 'accepted')


if __name__ == '__main__':
    unittest.main()
