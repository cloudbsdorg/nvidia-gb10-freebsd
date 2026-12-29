# Provenance: GPU access confinement and the wired memory of the GPU

Applies to `driver/core/gpu-access/`, `patches/freebsd/access/01-gpu-access-check.diff`,
`patches/freebsd/memory/07-wired-accounting.diff`, `driver/platform/nvidia/gb10/devd/nvidia_gb10.rules`
and `tests/gpu_access_test.sh`.

## Sources

| Source | Licence checked | Used for |
|---|---|---|
| NVIDIA's FreeBSD driver 580.178.04 (`src/nvidia`): `nvidia_subr.c`, `nvidia_dev.c`, `nvidia_ctl.c`, `nvidia_sysctl.c`, `nv-freebsd.h`, `nv.h` | NVIDIA's FreeBSD package | the attach ioctl (`NV_ESC_ATTACH_GPUS_TO_FD`), the RM's own gate (`nv_is_gpu_accessible()`), the RM's allocation path (`nv_alloc_pages()`, `nv_free_pages()`, `nv_alloc_system_pages()`), the device nodes (`make_dev()`), the sysctl node (`oid_nvidia`), the credential and the device class types |
| NVIDIA's modeset module, same tarball (`.../src/nvidia-modeset/nvidia-modeset-freebsd.c`) | NVIDIA's FreeBSD package | the third RM node, `/dev/nvidia-modeset`, which `nvidia-modeset.ko` makes and which was 0666 as well |
| open-gpu-kernel-modules 580.178.04: `src/nvidia/arch/nvalloc/unix/src/os.c` (the `osAllocPagesInternal()`, `osAllocPagesNode()` and `osIsGpuAccessible()` calls), `src/nvidia/arch/nvalloc/unix/src/osmemdesc.c` | MIT | who calls the OS layer's allocation entry point, and who asks the OS layer whether a GPU is accessible |
| FreeBSD `sys/` (`/usr/src/sys`): `sys/racct.h`, `kern/kern_racct.c`, `kern/kern_rctl.c`, `kern/kern_sysctl.c`, `vm/vm_unix.c`, `vm/vm_mmap.c`, `sys/ucred.h`, `kern/kern_prot.c`, `sys/jail.h`, `sys/bus.h`, `sys/sysctl.h`, `sys/conf.h`, `fs/devfs/devfs_vnops.c`, `fs/devfs/devfs_rule.c` | BSD-2-Clause | the racct containers and their rules (`racct_add_cred()`, `racct_sub_cred()`, `racct_get_limit()`, `RACCT_MEMLOCK`), the credential reference counting (`crhold()`, `crfree()`), the jail id, the device class (`devclass_get_softc()`, `devclass_get_maxunit()`, `device_get_unit()`), the sysctl handler shape and the write path (`sysctl_new_kernel()`, `sysctl_handle_int()`, `sysctl_handle_long()`), the `video` group (`GID_VIDEO`), and the devfs rules that decide which nodes a jail sees |
| this repository (`driver/`, `patches/`, `tests/`, `docs/`) and the kernel headers of the tree the module is built against | BSD-3-Clause | everything else, and the patterns the work follows (the client ownership table of `driver/core/client-owner/`, the fake-kernel harness of `tests/client_owner_glue_test.sh`) |

## Licence of the files

Everything under `driver/core/gpu-access/` is ours and carries the repository
header (`Copyright (c) 2026 REVYTECH, Inc.`, `SPDX-License-Identifier:
BSD-3-Clause`); so do `tests/gpu_access_test.sh`,
`tests/data/gpu_access_harness.c`, `tests/data/nvga_fakes.h` and
`driver/platform/nvidia/gb10/devd/nvidia_gb10.rules`.  The patches to NVIDIA's files are diffs and keep
NVIDIA's notices in the files they patch.

# Provenance: nvidia-drm render uAPI

Date: 2026-11-20. Applies to `driver/core/render-uapi/`,
`docs/RENDER-UAPI.md`, `man/nvidia_drm_render.4`, `tests/render_uapi_*`.

## Sources

| Source | Licence checked | Used for |
|---|---|---|
| Mesa `include/drm-uapi/nouveau_drm.h`, revision `mesa-26.3-branchpoint-1934-g6d4d60f15c9` | MIT/X11 notice in the file header (Copyright 2005 Stephane Marchesin and others) | the shape of GETPARAM, CHANNEL_ALLOC, GEM_NEW/GEM_INFO, `drm_nouveau_sync`, VM_INIT, VM_BIND and its operations, EXEC and its pushes, the GEM domain bit values and the `NO_SHARE` idea. Our structures follow that model; numbers, member sets and every semantic are ours. |
| `docs/NATIVE-NVIDIA-RENDERING.md` (our design study, outside this tree) sections 2.1, 3.1, 3.3, 3.5, 10, 11 | ours | what NVK needs, the placement, the section 3.5 points |
| open-gpu-kernel-modules 580.178.04, `kernel-open/nvidia-drm/nvidia-drm-ioctl.h` | MIT text in the file header (NVIDIA) | the existing `DRM_NVIDIA_*` command numbers 0x00-0x18 (the collision table) |
| open-gpu-kernel-modules 580.178.04, `kernel-open/nvidia-drm/nvidia-drm-drv.c` (the `DRM_IOCTL_DEF_DRV` table and driver features only) | MIT | all NVIDIA ioctls are `DRM_RENDER_ALLOW` and `DRM_UNLOCKED`; the driver has `DRIVER_RENDER` and `DRIVER_SYNCOBJ` |
| open-gpu-kernel-modules 580.178.04, `kernel-open/nvidia-uvm/hwref/*/dev_mmu.h` (grep of `NV_MMU_PTE_KIND_*` only) | SPDX MIT | PTE kind 0x00 (PITCH) and 0x06 (GENERIC_MEMORY) valid on TU10x and GH100; 0xfe (GENERIC_16BX2) on older GPUs |
| this repository's `driver/core/memattr/nv_memattr.h` and README | ours (BSD-3-Clause) | the attribute rule of section 5 of the document |
| open-gpu-kernel-modules 580.178.04, `src/common/sdk/nvidia/inc/ctrl/ctrl2080/ctrl2080mc.h` (the `NV2080_CTRL_MC_ARCH_INFO_*` values only) | SPDX MIT | architecture and implementation values: GB206 `0x1b6`, GB20B `0x1bb` (the GB10 SoC), datacenter GB10x `0x1a0`-`0x1af` |
| open-gpu-kernel-modules 580.178.04, `src/common/sdk/nvidia/inc/class/clc36f.h` (the `GP_ENTRY1_LENGTH` and `SYNC` fields only) | SPDX MIT | the 21-bit dword length of a GPFIFO entry (8 MiB push maximum) and the SYNC_WAIT bit behind NO_PREFETCH |
| FreeBSD `sys/sys/ioccom.h` (cloudbsd-src revision `90dcf68`) | BSD | ioctl encoding, kernel compile of the layout probe |

The comparison table in section 7 of the document rests on the Mesa header above (member
lists, the `VM_INIT` -ENOSYS comment, the `NO_SHARE` comment, the sparse flag) and on the
design study's table of what NVK calls (the empty-push liveness probe). The runtime behaviour
of the Linux nouveau driver is not stated anywhere in the document.

## Licence of the result

`nvidia-drm-render.h` is MIT (SPDX line in the file): its layouts follow Mesa's MIT header and it is
meant to be included by NVIDIA's MIT nvidia-drm sources and by Mesa. The document, man page and
tests are BSD-3-Clause like the repository.
# Provenance: cross-GPU buffer import (PRIME)

## Sources

| Source | Licence | Used for |
|---|---|---|
| open-gpu-kernel-modules 580.178.04: `src/nvidia/arch/nvalloc/unix/src/osmemdesc.c`, `escape.c`, `src/nvidia/src/kernel/mem_mgr/os_desc_mem.c`, `src/nvidia-modeset/kapi/src/nvkms-kapi.c`, `src/nvidia-modeset/kapi/interface/nvkms-kapi.h` | MIT | how the RM builds a memory descriptor from a page array, who owns the array on success and on failure, the kernel-client restriction, the KAPI table and the SGT helper |
| NVIDIA's FreeBSD driver 580.178.04 (`src`): `nvidia/nvidia_subr.c`, `nvidia/nvidia_os.c`, `nvidia/nv.h`, `nvidia-drm/*`, `common/inc/nvkms-kapi.h` | NVIDIA's FreeBSD package | the OS layer entry points the RM calls, the FreeBSD wiring in `os_lock_user_pages`/`os_unlock_user_pages`, the nvidia-drm import and export paths |
| FreeBSD source (cloudbsd-src revision `90dcf68`) | BSD | `vm_page_wire()`/`vm_page_unwire()` semantics (`vm/vm_page.c`), linuxkpi `scatterlist.h` and `page.h` (a `struct page` is a `vm_page`) |
| this repository (`driver/`, `patches/`, `tests/`, `docs/`) | BSD-3-Clause | everything else |

## Notes on derived files

Patches to NVIDIA's files keep NVIDIA's notices (the patch is a diff; the file keeps its header).
New files of ours carry the repository header (`Copyright (c) 2026 REVYTECH, Inc.`,
`SPDX-License-Identifier: BSD-3-Clause`).

## Licence of the files

The new FreeBSD-side code of the import (`nv_import_pages()` and its siblings, the busy/wire/unwire
ops and the guarded dirty step) is BSD-3-Clause in our own file `driver/core/pageimport/nv_pageimport_os.c`.
NVIDIA's `nvidia_subr.c` and `nvidia_os.c` carry NVIDIA's proprietary notice, not MIT. For this feature
the patches to them add an include and one-line calls into our file (`nvidia_os.c` also carries our earlier
arm64 memory-attribute patches, which predate this work and use nv_memattr.h under its earlier gb10 name). `tests/prime_import_test.sh` fails when
logic of ours appears in the lines the patch adds to `nvidia_subr.c`.
The files of the open-gpu-kernel-modules and nvidia-drm that the patches touch are MIT (SPDX or MIT text
checked). Sources read for this round: FreeBSD's `sys/compat/linuxkpi/common/src/linux_page.c` and
`sys/vm` (BSD) for the fault path. No Linux kernel source was read, and no GPL header text: the
`get_dma_buf()` and `dma_buf_put()` calls are the public API names.

# Provenance: cuda-native SDK tree

## Sources

- The CUDA headers of clang 23 in `/usr/local/llvm23/lib/clang/23/include/` (`__clang_cuda_runtime_wrapper.h`,
  `__clang_cuda_intrinsics.h`, `__clang_cuda_device_functions.h`, `__clang_cuda_texture_intrinsics.h`,
  `__clang_cuda_math.h`; Apache-2.0 with LLVM exception), for the header names the wrapper includes and
  the types and helper functions it expects from them.
- The behaviour of the clang 23 driver, by experiment: which files make a `--cuda-path` tree an
  installation, and where it takes the SDK version from.
- The public CUDA documentation, for API names, signatures and documented values:
  - the Runtime API reference: the `cudaError_t` values, `cudaLaunchKernel`, the texture read modes
    and the surface boundary modes;
  - the Driver API reference: `cuuint32_t` and `cuuint64_t`;
  - the Math API reference: the host math functions, the half and bfloat16 intrinsic names,
    signatures, rounding, saturation and NaN behaviour, the C++ operators and the
    `__CUDA_NO_*_OPERATORS__` opt-out macros;
  - the PTX ISA: the half and bfloat16 arithmetic, comparison, conversion and min/max instructions
    and their target-architecture requirements: `add`/`sub`/`mul`/`fma` for half from sm_53,
    `fma` for bfloat16 from sm_80, `add`/`sub`/`mul` and `set` for bfloat16 from sm_90,
    `min`/`max` for both formats from sm_80, `cvt.bf16.{s64,u64,f64}` from sm_90; also the
    absence of a half division instruction and of `.sat` forms for bfloat16;
  - the CUDA C++ Programming Guide: the execution and memory space keywords, the vector types and
    their alignment, the `make_<type>` constructors, and the `__cvta_generic_to_*` conversions.

## Licence of the files

Everything under `lib/cuda-native/` is ours, and so are `tests/cuda-native/` and
`tests/cuda_native_toolchain_test.sh`. All of it is BSD-2-Clause, like `lib/libnvrm`, and every
file carries the licence header. The `version.json` of a built tree carries none, because JSON has
no comments; `mksdk.sh` generates it from `cuda.h`.

The test checks this. It fails if any file under `lib/cuda-native` or `tests/cuda-native` lacks
the header, names NVIDIA Corporation, or carries another copyright line in any spelling. Two
planted mutants prove that the check works.

# Provenance: the static runtime, the driver seam and libcudadevrt

Applies to `lib/libcudart/cudart_driver.h`, `cudart_driver_seam.c`, `cudart_trace.c` and the
Makefile of `lib/libcudart/`, `lib/cuda-native/fatbin/cnfatbin_sha256.c`, `lib/cuda-native/libcudadevrt/`,
`lib/cuda-native/mklibs.sh`, `lib/cuda-native/man/libcudadevrt.3`, the library steps of
`lib/cuda-native/mksdk.sh`, `tests/libcudart/static_main.c`, `tests/libcudart/devrt_test.c` and the
tests that changed with them. The link-only runtime stub (`lib/cuda-native/libcudart-stub/`,
`libcudart-stub(3)`) is removed.

## Sources

- `man dlopen`, `dlsym`, `dlerror` and `issetugid` of the base system (BSD): the loader calls of the
  seam and the set-id rule.
- FIPS 180-4 (Secure Hash Standard), the SHA-256 section: the message schedule, the round function,
  the initial hash values, the round constants and the padding of `cnfatbin_sha256.c`. The test
  compares the digest with the base `sha256(1)` for lengths around the block and padding boundaries.
- The public CUDA Runtime API reference and the CUDA C++ Programming Guide, for the names the link line
  of a CUDA program carries (`-lcudart_static`, `-lcudadevrt`, `-lcudart`, `-lrt`, `-lpthread`,
  `-ldl`) and for what the device runtime is for (cooperative launch and its grid barrier,
  programmatic dependent launch). No function body of any runtime was read.
- The CMake modules of the installed CMake (BSD-3-Clause), through the behaviour of the ladder test
  (`tests/cuda_native_nvcc_test.sh`): which libraries the identification link and a mixed C++ and CUDA
  link name.
- This repository's `lib/libcuda`, `lib/libcudart` and `lib/cuda-native` (BSD-2-Clause).

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file.

# Provenance: nvidia.ko architecture floor

Applies to `driver/core/archfloor/`, `patches/freebsd/arch/01-arch-floor.diff`, the preflight support
verdict in `scripts/make.sh`, `driver/platform/nvidia/gb10/devd/nvidia_gb10.conf`, `tests/arch_floor*`,
`tests/devd_rule_test.sh` and `tests/preflight_support_test.sh`.

## Sources

| Source | Licence checked | Used for |
|---|---|---|
| open-gpu-kernel-modules 580.178.04, `src/common/inc/swref/published/nv_ref.h` (`NV_PMC_BOOT_0`, `NV_PMC_BOOT_42` and its `ARCHITECTURE` and `IMPLEMENTATION` fields, the architecture values only) | SPDX MIT | `PMC_BOOT_0` at 0x0, `PMC_BOOT_42` at 0xA00, architecture in bits 29:24 and implementation in bits 23:20; the values GM100 0x11, GM200 0x12, GP100 0x13, GV100 0x14, GV110 0x15, TU100 0x16, GA100 0x17, GH100 0x18, AD100 0x19, GB100 0x1A, GB200 0x1B, AMODEL 0x1F. They are not chronological, but every GA10x (RTX 30) or later value is at least 0x17 and every older one is below it, so the floor is the integer 0x17 |
| open-gpu-kernel-modules 580.178.04, `src/common/inc/swref/published/nv_arch.h` (the implementation values only) | SPDX MIT | implementations GA100 0x0, GA102 0x2, AD102 0x2, GB206 0x6, GB20B 0xB (the DGX GB10 SoC; the render uAPI provenance above records 0x1bb for it), TU104 0x4, GP104 0x4: the test cases |
| open-gpu-kernel-modules 580.178.04, `kernel-open/common/inc/nv-firmware.h` and `src/nvidia/arch/nvalloc/common/inc/nv-firmware-chip-family-select.h` | SPDX MIT | GA100 uses the `gsp_tu10x` GSP image; GA102, GA104, AD10x, GH100, GB10x and GB20x use `gsp_ga10x` |
| NVIDIA FreeBSD driver 580.178.04, `src/nvidia/nvidia_pci.c` (`nvidia_pci_probe`, `nvidia_pci_identify`) | NVIDIA's licence in the tarball, the file the patch edits | the probe flow: `rm_is_supported_pci_device()`, `rm_get_device_name()`, `device_set_desc_copy()`; where the check goes |
| NVIDIA FreeBSD driver 580.178.04, `src/nvidia/nvidia_subr.c` (`nvidia_alloc_hardware`), `src/nvidia/nvidia_sysctl.c`, `src/nvidia/Makefile` | same | BAR0 is allocated with flags 0 (not `RF_ACTIVE`); where the `hw.nvidia` node is created; the `SRCS` list |
| open-gpu-kernel-modules 580.178.04, `src/nvidia/arch/nvalloc/unix/src/osapi.c` (`rm_is_supported_device`) | SPDX MIT | the attach path maps one page of BAR0 uncached, reads BOOT_0, BOOT_1 and BOOT_42, unmaps, and treats BOOT_0 equal to BOOT_42 equal to 0xffffffff as a device that fell off the bus; our probe does the same sequence earlier |
| FreeBSD `sys/dev/pci/vga_pci.c`, `sys/dev/pci/pcivar.h`, `sys/sys/bus.h`, `sys/sys/mutex.h`, `sys/sys/sysctl.h`, `sys/arm64/include/pmap.h` (a FreeBSD 16.0-CURRENT source tree (/usr/src/sys)) | BSD | vgapci caches BAR resources and releases them when the last child reference goes, so a probe that allocates and releases BAR0 leaves nothing for attach; `pci_enable_io`, `pci_disable_io`, `pmap_mapdev`, `pmap_unmapdev`, the resource calls and the sysctl macros; `MTX_SYSINIT` registers the matching destroy |
| FreeBSD `devd.conf(5)` (installed manual page) | BSD | variable expansion: `$name` becomes `$'value'`, which is wrong inside single quotes, so `$device-name` sits outside them in the rule |
| this repository: `patches/freebsd/lifecycle/01-firmware-depend.diff`, `driver/core/version/nv_version_sysctl.c`, `tests/version_sysctl_test.sh`, `docs/DEVICE-DECISION.md` | ours | `gsp_tu10x` is depended on for amd64 only; the code and test style; where the floor goes when the registry lands (the named constant moves to a generated value) |

## Licence of the result

`driver/core/archfloor/` is ours, BSD-2-Clause (SPDX line in each file); the tests are BSD-3-Clause
like the repository. The patches apply to NVIDIA's FreeBSD OS layer files and keep NVIDIA's
licence for those files; they add two small calls and one `SRCS` line. The register offsets and
field positions are facts of the MIT `nv_ref.h`; no NVIDIA header is included or copied.

# Provenance: the native CUDA runtime, libcudart

## Sources

- The CUDA headers of clang 23 in `/usr/local/llvm23/lib/clang/23/include/`
  (`__clang_cuda_runtime_wrapper.h`; Apache-2.0 with LLVM exception), for the header names the
  wrapper includes by name and the order in which it includes them.
- The behaviour of the clang 23 CUDA mode, by experiment: the LLVM IR of a CUDA module
  (`-S -emit-llvm` of a `.cu` compiled against our SDK), which shows the shape of the registration
  contract — the wrapper the generated code hands to `__cudaRegisterFatBinary`, the host stub and
  the device name it hands to `__cudaRegisterFunction`, and the pointer a launch names.
- The public CUDA documentation, for the API names, the signatures, the documented values and the
  documented behaviour: the Runtime API reference (the `cudaError_t` values, the copy kinds, the
  stream and event flags, the device properties, the function attributes, the registration
  functions) and the CUDA C++ Programming Guide (a function declared without an execution space is
  a host function).
- This repository's `lib/libcuda` (BSD-2-Clause): the Driver API the runtime answers from.

## Licence of the files

Everything under `lib/libcudart/` is ours, and so are `tests/libcudart/` and the CUDA program
`tests/cuda-native/launch_libcudart.cu`. All of it is BSD-2-Clause, like `lib/libcuda` and
`lib/cuda-native`, and every file carries the licence header.

# Provenance: display ownership by the seat daemon

## Sources

| Source | Licence checked | Used for |
|---|---|---|
| open-gpu-kernel-modules 580.178.04 (`src/nvidia-modeset/src/nvkms.c`, `src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h`, `src/nvidia-modeset/include/nvkms.h`) | MIT | where the grab path is (`GrabModesetOwnership()`), what the modeset core may ask of the OS layer, and the console-owner hooks used by the grab path |
| NVIDIA's FreeBSD driver 580.178.04 (`src/nvidia-modeset/nvidia-modeset-freebsd.c`, `nvidia-modeset-os-interface.h`, `nvkms-ioctl.h`) | NVIDIA's FreeBSD package | the device node, the ioctl entry point, and the credential of the caller |
| this repository (`docs/CONSOLE-SHARING.md`, `patches/ogkm/modeset/01-nvkms-kapi.diff`, the tests) | ours (BSD-3-Clause) | the console owner that yields and reclaims the display, and the shape of the patch and test harness |
| FreeBSD source (`sys/kern/kern_sysctl.c`, `sys/sys/ucred.h`, `sys/sys/sysctl.h`) | BSD | which sysctl context frees a node and its leaves, and where the credential of a thread is |

## Licence of the result

`driver/core/seat/nv_seat_policy.h` and `driver/core/seat/nv_seat_glue.h` are ours and carry the
repository header (`Copyright (c) 2026 REVYTECH, Inc.`, `SPDX-License-Identifier:
BSD-2-Clause`). The patches to NVIDIA's files keep NVIDIA's notices: a patch is a diff, and the
file it patches keeps its header. `tests/data/nvidia_seat_harness.c` and the fakes under
`tests/seat_policy/` are ours.

# Provenance: the SDK built by and for clang 21

Applies to `lib/cuda-native/tools/cuda-native-clang.sh`, `lib/cuda-native/fatbin/cn_clang.[ch]`,
`lib/cuda-native/fatbin/cuda-native-clang.c`, `lib/cuda-native/libdevice/libdevice.cu`, the
changes to `lib/cuda-native/mksdk.sh` and the former `tools/nvptxas.sh`, the headers `cuda_runtime.h`,
`cuda_runtime_api.h`, `texture_fetch_functions.h` and `texture_indirect_functions.h`, the schemas
`cuda-native-version-2` and `cuda-native-clang-1`, and `tests/cuda-native/probe_*.cu`.

## Sources

- The public CUDA Programming Guide, "Texture Object API": the names and signatures of
  `tex1Dfetch`, `tex1D`, `tex2D` and `tex3D` on a `cudaTextureObject_t`.
- The public CUDA Runtime API reference: `CUDART_VERSION`, and what `cuda_runtime.h` makes
  available to device code (the standard limits).
- The clang and LLVM resource headers of the installed compilers (Apache-2.0 with the LLVM
  exception): `__clang_cuda_runtime_wrapper.h` and `__clang_cuda_texture_intrinsics.h`, for which
  headers the wrapper includes by name and for the contract of `__nv_tex_surf_handler` (the
  operation names `__tex1Dfetch_v2`, `__tex1D_v2`, `__tex2D_v2`, `__tex3D_v2`).

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file. `version.json` of a
built tree carries none, because JSON has no comments.

# Provenance: nvcc, the compiler driver of the SDK

Applies to `lib/cuda-native/nvcc/` (the C sources and the Makefile), `lib/cuda-native/man/nvcc.1`,
`lib/cuda-native/schema/nvcc-version-2.schema.json`, `lib/cuda-native/sdk/include/cuda_native/runtime/templates.h`
and the include of it in `cuda_runtime.h`, the nvcc steps of `lib/cuda-native/mksdk.sh`, `tests/cuda_native_nvcc_test.sh`,
`tests/cuda-native/cmake-project/` and `tests/cuda-native/probe_runtime_templates.cu`.

## Sources

- The public NVCC manual (the command line reference): the names, the arity and the meaning of
  the options, the phases, and the form of `--version`.
- The public CUDA Runtime API reference ("C++ API Routines"): the names and the argument lists of
  the typed forms (`cudaMalloc<T>`, `cudaLaunchKernel<T>`, `cudaOccupancyMaxPotentialBlockSize<T>`,
  the symbol calls). The bodies are ours: each converts its argument and calls the C entry point.
- The CMake modules of the installed CMake (BSD-3-Clause): `CMakeDetermineCUDACompiler.cmake`,
  `Internal/CMakeNVCCParseImplicitInfo.cmake`, `Internal/CMakeCUDAFindToolkit.cmake`,
  `Compiler/NVIDIA-DetermineCompiler.cmake`. They say which lines of `nvcc -v` and `nvcc --version`
  are read and by which patterns; the test re-implements the patterns.
- clang's own `--help` and driver documentation (Apache-2.0 with the LLVM exception) for the CUDA options
  `--cuda-path`, `--cuda-gpu-arch`, `--cuda-include-ptx`, `--cuda-device-only`, `-Xarch_host`, `-Xcuda-ptxas`,
  `-Xcuda-fatbinary`.
- Our own `cn_clang.c` and `cuda-native-clang`, linked into nvcc.

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file. The JSON schema carries none, because JSON has no comments.

# Provenance: ptxas, the cuda-native cubin and the loader that prefers compiled code

Applies to `lib/cuda-native/ptxas/` (the C sources and the Makefile), `lib/cuda-native/fatbin/cncubin.[ch]`,
`lib/cuda-native/fatbin/cuda-objdump-cubin.[ch]`, the cubin 2 constants in `lib/cuda-native/fatbin/cnfatbin_wire.h`,
the changes to `nvfatbin.c`, `cuda-objdump.c`, `mksdk.sh` and `sources.sh`, `lib/cuda-native/man/nvptxas.1`,
`lib/cuda-native/man/nvptxas.5`, the schemas `nvptxas-version-1`, `nvptxas-trace-2`, `cuda-objdump-1`,
`cuda-native-tool-1`, `lib/libcuda/cuda_module_cubin.c` and the changes to `lib/libcuda/cuda_module*.c`,
`lib/libcudart/cudart_container.c`, `cudart_kernel.c`, `cudart_register.c`, `tests/cuda_native_ptxas_test.sh`,
`tests/cuda-native/cncubin_test.c`, `tests/libcuda/cubin_test.c`, the new cases of `tests/libcudart/offload_test.c`
and `tests/data/ptxas/vector_add.sm120.nvptximg`. This replaces the shell stand-in `tools/nvptxas.sh` and its
tool library, which are removed.

## Sources

- The public NVCC manual ("Options for Steering GPU Code Generation", "Options for Passing Specific Phase
  Options") and the public description of the ptxas command line (the names and the arity of
  `--gpu-name`, `--output-file`, `-maxrregcount`, `-v`, `--warn-on-spills`, `--allow-expensive-optimizations`,
  `-O`, `-g`, `-lineinfo`, `--version`): the options ptxas accepts.
- The public PTX ISA reference: the `.version` and `.target` directives.
- The helper contract of `lib/libcuda/cuda_compiler.c` (ours): the `--sm` argument, the `NVPTXIMG 1` answer.
- The golden answer `vector_add.sm120.nvptximg` of the compiler of our Mesa fork (ours), kept under
  `tests/data/ptxas/` as the answer of the fixture helper.
- `tmp/2433-llama/CONSULT-SDK.md`, sections 2.3 and 2.4 (ours).
- Our own `cnfatbin_*`, `cntool.c` and `nvfatbin_args.c`, linked into ptxas.

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file. The JSON schemas carry none,
because JSON has no comments, and the golden answer is the output of our own compiler.

# libdevice, the device math library of the cuda-native SDK

## What it is

`lib/cuda-native/libdevice/` (`prim.h`, `cuda_native_host_math.h`, the parts `int/`, `convert/`, `fp64/`,
`fp32/`), the host ULP suite `tests/cuda-native/libdevice_ulp_test.cu` with `libdevice/` (harness, rows and
cases), the device program `tests/cuda-native/libdevice_ulp_device.cu`, `tests/libdevice_test.sh`,
`tests/libdevice_ulp_row.sh`, `tests/data/libdevice/mkconsts.py`, the man pages `cuda-native-libdevice(7)` and
`libdevice-ulp(1)`, and the device-scope `atomicAdd` of `lib/cuda-native/sdk/include/device_atomic_functions.hpp`.

## Sources

- The public CUDA Math API reference and the CUDA C++ Programming Guide (Mathematical Functions appendix): the
  function list, the rounding of each function, the special values, and the documented maximum errors (the
  bounds of the tests).
- The public PTX ISA reference: the floating point instructions (add, mul, div, rcp, sqrt, fma with their
  rounding modifiers; cvt; ex2.approx, lg2.approx, sin.approx, cos.approx, rcp.approx, div.approx) and their stated
  errors; the integer instructions (mul.hi, mul24, popc, clz, brev, prmt, sad).
- clang's own `__clang_cuda_libdevice_declares.h` (Apache-2.0 with LLVM exception): the names and types.
- Public mathematics, written out from the definitions: double-double arithmetic (Dekker, Knuth, Joldes-Muller-
  Popescu), Cody-Waite style and Payne-Hanek argument reduction, the Taylor and atanh series, Stirling's series,
  the Euler-Maclaurin sum for zeta, Kummer's form of the error function series and the Laplace continued
  fraction for erfc, Winitzki's start for the inverse error function, Newton's method, the power series and
  Hankel's asymptotic expansion of the Bessel functions, Miller's backward recurrence (Abramowitz and Stegun).
- Euler's constant to 50 digits (public), typed in `mkconsts.py`.
- The C library of the build host (`long double` functions) as the quad precision reference of the tests, and
  our own series and recurrences in quad precision for the Bessel references.
- `tmp/2433-llama/CONSULT-SDK.md`, section 2.4 (ours).

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file.

# Provenance: the probes of the clang fixes

Applies to `lib/cuda-native/tools/cuda-native-fixes.sh`, `lib/cuda-native/probe/*.cu`,
`lib/cuda-native/sdk/include/cuda_native_config.h`, the changes to `cuda_runtime.h`, `mksdk.sh` and
`nvcc/nvcc_clang.c`, the schema `cuda-native-version-3` and `tests/cuda_native_fixes_test.sh`.

## Sources

- LLVM's own CUDA wrapper headers (`__clang_cuda_runtime_wrapper.h`, `__clang_cuda_math.h`; Apache-2.0
  with LLVM exceptions) of the clangs installed on the build host, to learn what each includes and which
  identifier it uses, and clang's own diagnostics (`-Wunknown-cuda-version`).

## Licence of the result

All of it is ours and BSD-2-Clause, with the repository header on every file.
