# Building llama.cpp against the cuda-native SDK

asks for llama.cpp's CUDA backend to run on the Ampere Altra host's RTX 5060 Ti
through our own CUDA: the native `nvidia.ko` with our `libcuda` and
`libcudart`, never the Linuxulator and never a Linux library. It has three
steps:

1. try the build against our SDK tree and record what stops it (this document);
2. a one-shot test-boot kit that runs a small model on that GPU, with a Vulkan
   run of the same model beside it, and returns to the normal boot environment;
3. the PTX and NAK operations such a run needs and `nvptx-compile` refuses,
   implemented red first against a reference result.

What follows is step 1. Everything here was measured on the Ampere Altra host (FreeBSD
16.0-CURRENT arm64, 128 cores) against llama.cpp b12627 (commit `225a534`) with
the base clang (`/usr/bin/clang`, FreeBSD clang 21.1.8) and cmake 3.31.12.

## Reproduce it

```sh
sh scripts/build-native-llama.sh /path/to/llama.cpp /path/to/outdir
```

The driver writes `OUTDIR/record.md` and exits 0 only when `llama-bench` was
built, 1 when the attempt was recorded and nothing was built, 2 for a usage
error or a refusal. The two red-first tests need no llama.cpp, no SDK build and
no real compiler:

```sh
sh tests/build_native_llama_test.sh    # the driver on synthetic trees
sh tests/llama_native_survey_test.sh   # the survey against a stub preprocessor
```

The survey on its own (`scripts/llama-native-survey.sh SRC SDK WORK
[EXTRA_CPP_FLAGS...]`) needs a clang that can read our SDK, which the base
clang cannot; see section 3 for the one measured to do so:

```sh
SURVEY_CLANG=/usr/local/llvm23/bin/clang++ \
  sh scripts/llama-native-survey.sh /path/to/llama.cpp $SDK $WORK
```

It exits 0 when it converged, 1 when it did not (and then `WORK/incomplete`
says why), 2 for a usage error or a refusal. The driver hands it the same
architecture and flash-attention type pairs it builds with, so the survey
describes the build that was attempted.

## 1. The attempt the brief asks for: the base clang

The base clang cannot compile any `.cu` against our SDK, with no ggml-cuda
source involved at all:

```
/usr/lib/clang/21/include/__clang_cuda_math.h:284:13: error: use of undeclared identifier 'INT_MAX'
/usr/lib/clang/21/include/__clang_cuda_math.h:286:13: error: use of undeclared identifier 'INT_MIN'
/usr/lib/clang/21/include/__clang_cuda_math.h:291:13: error: use of undeclared identifier 'INT_MAX'
/usr/lib/clang/21/include/__clang_cuda_math.h:293:13: error: use of undeclared identifier 'INT_MIN'
/usr/lib/clang/21/include/__clang_cuda_runtime_wrapper.h:388:10: fatal error: 'texture_fetch_functions.h' file not found
5 errors generated when compiling for sm_120.
```

Two separate causes, both in clang's own CUDA wrapper rather than in our SDK:

- `__clang_cuda_math.h` uses `INT_MAX` and `INT_MIN` without including
  anything that declares them. LLVM 23's `__clang_cuda_runtime_wrapper.h`
  includes `<climits>` (line 41) before it; base clang 21's does not, and no
  header of our SDK includes `<climits>` or `<limits.h>`.
- Base clang 21 includes `texture_fetch_functions.h` unconditionally (line
  388). LLVM 23 guards it with `#if CUDA_VERSION < 13000` (line 404), because
  CUDA 13 no longer ships the file. Our SDK's `CUDA_VERSION` is 13000 and it
  carries `surface_indirect_functions.h` and `texture_indirect_functions.h`
  but, correctly, no `texture_fetch_functions.h`.

So the first thing that fails is not a ggml-cuda header, not a kernel and not
a link: it is the compiler's CUDA wrapper being older than the SDK it is
asked to read. `/usr/local/llvm23/bin/clang++` (23.1.5) reads the SDK.

`sm_120` is the compute capability of GB206, the chip of the RTX 5060 Ti in
the Ampere Altra host; it is what the probe and both surveys are given.

## 2. cmake stops before it ever runs a compiler

```sh
cmake -S $SRC -B $OUT/build -G Ninja -DCMAKE_C_COMPILER=/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCMAKE_CUDA_COMPILER=/usr/bin/clang++ \
  -DCUDAToolkit_ROOT=$SDK -DGGML_CUDA=ON
```

```
CMake Error at /usr/local/share/cmake/Modules/Internal/CMakeCUDAFindToolkit.cmake:37 (message):
  Could not find nvcc executable in path specified by
  CUDAToolkit_ROOT=$SDK
```

from `ggml/src/ggml-cuda/CMakeLists.txt:73 (enable_language)`. Our SDK has no
`nvcc`, because nothing in our toolchain needs one: `bin/ptxas` is a
fail-obvious stub and the real compilation happens at run time, when libcuda
starts `nvptx-compile`.

The driver records what happens behind that gate as a labelled diagnostic: a
scratch copy of the SDK carrying a stand-in `nvcc` that answers only CMake's
two probes (`-v __cmake_determine_cuda` and `--version`) and refuses
everything else. The stand-in reads the SDK it sits in from its own path, so
no path from the caller is written into it. With it, both the base clang and
the llvm23 clang reach the same next wall:

```
CMake Error: Error required internal CMake variable not set, cmake may not be
built correctly.
Missing variable is:
_CMAKE_CUDA_WHOLE_FLAG
CMake Error at /usr/local/share/cmake/Modules/CMakeDetermineCompilerABI.cmake:74 (try_compile):
  Failed to generate test project build system.
```

The stand-in never compiles anything and is never part of the SDK the attempt
uses.

## 3. The ladder behind the gate (measured by hand, not by the driver)

Each rung was measured with `/usr/local/llvm23/bin/clang++` and a scratch copy
of the SDK (`$PROBE`, made the way the driver's diagnostic makes it). The
commands are here so the next round does not have to rediscover them; they are
not part of the driver because they need a `ptxas` shim that would change what
the attempt uses.

1. **CMake's compiler-ID probe passes `-v` to `ptxas`.** Our stub refuses it
   (`nvptxas: unsupported option -v; not supported by the cuda-native stub`),
   so the compiler identification fails:

   ```sh
   cmake -S $SRC -B $OUT/build-gate -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
     -DCMAKE_CUDA_COMPILER=/usr/local/llvm23/bin/clang++ \
     -DCUDAToolkit_ROOT=$PROBE -DGGML_CUDA=ON \
     -DGGML_CUDA_FA_QUANTS='q4_0-q4_0;q8_0-q8_0;f16-f16;bf16-bf16;f8_e4m3-f8_e4m3'
   ```

   With a shim at `$PROBE/bin/ptxas` that drops `-v` and runs the SDK's own
   `ptxas` with the rest, the same command reports
   `The CUDA compiler identification is Clang 23.1.5`. The shim, with the real
   stub's path substituted for `$REAL_PTXAS`:

   ```sh
   #!/bin/sh
   # Drop the -v CMake's compiler-ID probe passes, then run the real stub.
   n=$#
   i=0
   while [ "$i" -lt "$n" ]; do
       arg=$1
       shift
       if [ "$arg" != -v ]; then
           set -- "$@" "$arg"
       fi
       i=$((i + 1))
   done
   exec "$REAL_PTXAS" "$@"
   ```

2. **`CUDA_ARCHITECTURES` defaults to `native`.** ggml-cuda sets `native` at
   its `CMakeLists.txt:42`, and with no NVIDIA GPU visible to the configure
   step the next wall is
   `CUDA_ARCHITECTURES is set to "native", but no NVIDIA GPU was detected.`
   `-DCMAKE_CUDA_ARCHITECTURES=120` gets past it:

   ```sh
   cmake -S $SRC -B $OUT/build-gate -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
     -DCMAKE_CUDA_COMPILER=/usr/local/llvm23/bin/clang++ \
     -DCUDAToolkit_ROOT=$PROBE -DGGML_CUDA=ON \
     -DGGML_CUDA_FA_QUANTS='q4_0-q4_0;q8_0-q8_0;f16-f16;bf16-bf16;f8_e4m3-f8_e4m3' \
     -DCMAKE_CUDA_ARCHITECTURES=120
   ```

3. **The ABI test cannot link.** With the command of rung 2:

   ```
   ld.lld: error: unable to find library -lcudadevrt
   ld.lld: error: unable to find library -lcudart_static
   ```

   Our SDK's `lib64` holds only `libcudart.so` and `libcudart.so.13`.

Not measured past that link, because the next walls are already known from the
build files and the two surveys below:

4. ggml-cuda links `CUDA::cudart CUDA::cublas CUDA::cublasLt` plus
   `CUDA::cuda_driver` (unless `GGML_CUDA_NO_VMM` is set). We have no cublas,
   no cublasLt and no driver library to offer it.
5. The compile itself cannot finish: seven headers ggml-cuda includes do not
   exist in our SDK (ten when the SDK's CUDA version is visible), and 41 of the
   80 CUDA names it uses are not in our libraries or headers at all.

## 4. The headers ggml-cuda needs and the SDK does not have

Measured with `scripts/llama-native-survey.sh`: one union translation unit of
every ggml-cuda `.cu`, `.cuh` and `.h` (except `vendors/hip.h` and
`vendors/musa.h`, which `#error` on a CUDA build), preprocessed host and device
with the llvm23 clang, adding an empty stub for each reported missing header
until a round reports none and both passes succeed. The second column is the
file whose own `#include` failed; the third says what the survey did.

With the SDK as it is (7, reached in 8 rounds):

| header | included from |
| --- | --- |
| `cublas_v2.h` | `ggml/src/ggml-cuda/vendors/cuda.h:5` |
| `cublasLt.h` | `ggml/src/ggml-cuda/vendors/cuda.h:6` |
| `cuda_bf16.h` | `ggml/src/ggml-cuda/vendors/cuda.h:7` |
| `cuda_fp16.h` | `ggml/src/ggml-cuda/vendors/cuda.h:8` |
| `nvml.h` | `ggml/src/ggml-cuda/ggml-cuda.cu:102` |
| `cooperative_groups.h` | `ggml/src/ggml-cuda/softmax.cu:8` |
| `cooperative_groups/reduce.h` | `ggml/src/ggml-cuda/softmax.cu:9` |

With `-DCUDART_VERSION=13000`, our SDK's `CUDA_VERSION` (10, reached in 11
rounds): adds `cuda_fp8.h` (`vendors/cuda.h:18`), `cuda_fp4.h`
(`vendors/cuda.h:23`) and `cub/cub.cuh` (`argsort.cu:4`). The extra three are
not an SDK defect: no header of our SDK defines `CUDART_VERSION`, so every
`#if CUDART_VERSION >= ...` in ggml-cuda is false without it, and the survey
with it shows what ggml-cuda compiles once the version is visible
(`common.cuh:117` turns on `GGML_CUDA_USE_CUB`; `common.cuh:124` turns on the
PDL host path).

## 5. The CUDA names ggml-cuda uses and we do not export

The survey takes two shapes of name out of ggml-cuda's own files in the two
preprocessed passes: a call (a CUDA-prefixed name followed by `(`) and a type
(a CUDA-prefixed name ending in `_t`). Both need a character in front of them
that is not part of a word, so `mycudaFoo(` is not read as `cudaFoo`. Each name
is then classified:

| status | meaning |
| --- | --- |
| `exported` | our `libcuda` or `libcudart` exports it (a call only) |
| `declared` | an SDK header declares it, and no library exports it |
| `own` | ggml-cuda declares it itself, so it is not a gap |
| `absent` | none of those |

| | SDK as it is | with `CUDART_VERSION=13000` |
| --- | --- | --- |
| distinct names | 80 (host 80, device 80) | 109 (host 107, device 109) |
| exported | 26 | 28 |
| declared in the SDK | 3 | 3 |
| declared by ggml-cuda itself | 1 | 1 |
| absent | 50 | 77 |
| of the absent: calls | 41 | 61 |
| of the absent: types | 9 | 16 |
| absent calls that are device-only | 0 | 2 |

The three `declared` names are the same in both runs: `cudaError_t`,
`cudaEvent_t`, `cudaStream_t`. The one `own` name is `cuda_t`, a local alias in
ggml-cuda's own dispatch template (`using cuda_t = typename traits::cuda_type;`),
which is why a type ggml-cuda declares itself must not be counted as a gap.

For a call there is still no middle case: every call name is either exported by
libcuda or libcudart, or is not in our headers at all.

Absent by prefix, SDK as it is:

- `cu` 8 — the whole virtual-memory-management set: `cuMemAddressReserve`,
  `cuMemAddressFree`, `cuMemCreate`, `cuMemRelease`, `cuMemMap`, `cuMemUnmap`,
  `cuMemSetAccess`, `cuMemGetAllocationGranularity`. ggml-cuda builds without
  them under `GGML_CUDA_NO_VMM`, at the cost of the VMM allocator.
- `cublas` 11 — `cublasCreate`, `cublasDestroy`, `cublasSetStream`,
  `cublasSetMathMode`, `cublasSgemm`, `cublasSgemmBatched`,
  `cublasSgemmStridedBatched`, `cublasStrsmBatched`, `cublasGemmEx`,
  `cublasGemmBatchedEx`, `cublasGemmStridedBatchedEx`.
- `cuda` 22 — the graph set (`cudaStreamBeginCapture`,
  `cudaStreamEndCapture`, `cudaStreamWaitEvent`, `cudaGraphInstantiate`,
  `cudaGraphLaunch`, `cudaGraphDestroy`, `cudaGraphExecDestroy`,
  `cudaGraphExecUpdate`), the host-memory set (`cudaHostAlloc`,
  `cudaHostRegister`, `cudaHostUnregister`, `cudaHostGetDevicePointer`), peer
  access (`cudaDeviceCanAccessPeer`, `cudaDeviceEnablePeerAccess`,
  `cudaMemcpyPeerAsync`, `cudaDeviceGetPCIBusId`), `cudaDeviceGetAttribute`,
  `cudaSetDeviceFlags`, `cudaMemGetInfo`, `cudaMemcpy2DAsync`,
  `cudaMallocManaged`, `cudaLaunchCooperativeKernel`.
- 9 types — `cublasHandle_t`, `cublasOperation_t`, `cublasStatus_t`,
  `cudaDataType_t`, `cudaGraph_t`, `cudaGraphExec_t`, `cudaGraphNode_t`,
  `nvmlDevice_t`, `nvmlBrandType_t`.

With `CUDART_VERSION=13000` the absent set also carries `cublasGetStatusString`,
the twelve `cublasLt*` names of `fp8.cu` (matmul descriptor, layout,
preference, heuristic, matmul), `cudaLaunchKernelEx`, `cudaStreamIsCapturing`,
three graph-node queries (`cudaGraphGetNodes`, `cudaGraphNodeGetType`,
`cudaGraphKernelNodeGetAttribute`), seven more types
(`cublasComputeType_t`, `cublasLtHandle_t`, `cublasLtMatmulDesc_t`,
`cublasLtMatmulHeuristicResult_t`, `cublasLtMatmulPreference_t`,
`cublasLtMatrixLayout_t`, `cudaLaunchConfig_t`), and two device-only calls:
`cudaGridDependencySynchronize` and
`cudaTriggerProgrammaticLaunchCompletion`. Those two are the device half of
programmatic dependent launch and lower to the PTX `griddepcontrol`
instruction, so they belong to the step 3 op list.

## 6. What the survey does not tell you

- It is a call-site survey, not a link map. A name that only a macro of a real
  header defines is not counted: `cublasSetWorkspace` is called at
  `common.cuh:1466` inside `#if ... CUBLAS_VER_MAJOR > 11 || (CUBLAS_VER_MAJOR
  == 11 && CUBLAS_VER_MINOR >= 2)` (`common.cuh:1456`), and with an empty
  `cublas_v2.h` stub that condition is false, so the call never reaches the
  preprocessed text.
- Names taken by address rather than called are not counted either. ggml-cuda
  loads NVML through `get_symbol(&nvmlInit_v2)` and friends, so no `nvml*` name
  appears in the counts while `nvml.h` is still a header gap; NVML is a run-time
  `dlopen` of `libnvidia-ml`, not a link-time library.
- It preprocesses rather than compiles, so the text of every flash-attention
  type pair is in the passes even when the build compiles only the pairs it was
  given: a superset, never a subset.
- Stubs are searched with `-idirafter`, so a real SDK header always wins over a
  stub, and every `#include` in the union is absolute so quoted includes resolve
  against the including file's directory.
- A header name that is not a plain relative path is refused and ends the
  survey: a stub for it could be written outside `WORK`.
- The errors of every round and pass are kept as
  `WORK/round-<round>-<pass>.err`; `WORK/survey.md`, `WORK/symbols.txt` and
  `WORK/missing.tsv` are the three results.

## 7. A defect in our own toolchain, found on the way

`lib/cuda-native/tools/nvptxas.sh:109` passes `--` to `sed`. FreeBSD's base
`sed` rejects it and prints `sed: --: No such file or directory` on every
invocation. The stub ignores sed's status and still writes the right cubin, so
nothing is broken today, but the wrapper prints an error on every run. It is
recorded here, not fixed in this step.
