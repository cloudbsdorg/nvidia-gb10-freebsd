# Native driver and Linux compatibility

The FreeBSD driver and its GSP firmware, open RM core, modesetting, GPU
enumeration and monitoring run natively. The DRM module uses FreeBSD's
LinuxKPI kernel interfaces. Linux binaries use the Linuxulator. Workloads that
issue NVIDIA ioctls also need the corresponding Linux ioctl bridges.

Use native FreeBSD binaries and their matching drivers for Radeon Vulkan
and CPU workloads. For NVIDIA, see the [native CUDA toolchain](../README.md#native-cuda-toolchain-cuda-native)
and the [LLM guide](llm.md) for available native and Linux compatibility paths.
Linux CUDA and Vulkan launchers use Linux libraries and Linux executables.

The [native path registry](native-paths.json) describes which benchmark
backends have a native path. `native-path-check(1)` validates each benchmark
record against the registry. Where a native path exists, pair any superseded
Linuxulator measurement with a native record. Label a Linuxulator run
**Linux-only, last resort** when its backend has no native path in the
registry.
