# NVK on libnvrm

The Mesa NVK backend submits to NVIDIA's Open RM through `libnvrm`. Native
CUDA uses the same library. The Vulkan backend does not need a DRM render
node. It creates a device and runs compute against the simulated RM. The
`nvk-nvrm-vulkan` row exercises the backend on a GPU; this document records only
the runs against the simulated RM.

On Ampere Altra, CPU mappings of GPU BAR memory are Device-nGnRE. Use
aligned accesses of 1, 2, 4 or 8 bytes. See `nvrm_mem(3)` for the mapping rules.

## 1. Pins and provenance

| Input | Version | Evidence |
|---|---|---|
| Mesa | **26.3.1** (2026-11-18), the newest release on archive.mesa3d.org when checked live on 2026-11-22 | SHA256 `4e4e438eac7b840a9383988cbb7c08dad8041da544b9319fc26d319fa7348961`, the same as in the release notes |
| libnvrm device discovery | origin/main `7e28d7b` | `lib/libnvrm/include/nvrm/nvrm.h` |
| libnvrm memory and VA | revision `4a745c7` | `lib/libnvrm/include/nvrm/nvrm.h` at `4a745c7` has SHA256 `85cb8807ecda8a815fd3593f324baa05646f6e1cf264fefe815eeaa6c0a1152f`. The memory and VA calls in section 3 were checked against it: the client calls are `nvrm_client_open` and `nvrm_client_close`. The remaining interface requirements (PTE kind, fixed or second CPU mapping, `nvrm_mem_info.handle`, unmap by VA range) are still gaps |
| RM headers | open-gpu-kernel-modules `580.178.04` (MIT) | the `ogkm_tag` line of the repository root `SOURCES` |
| Class and method headers for push buffers | Mesa `src/nouveau/headers/nvidia/classes/` (MIT, from open-gpu-doc) | see section 5 for the trimmed `clc96f.h` |

Sources read: Mesa `src/nouveau/vulkan/nvkmd/nvkmd.{h,c}`, the NVK callers
(`nvk_instance.c`, `nvk_physical_device.c`, `nvk_device.c`, `nvk_queue.c`,
`nvk_mem_stream.c`, `nvk_wsi.c`), `src/vulkan/runtime/vk_instance.h` and
`vk_sync.h`, `src/nouveau/headers/nv_device_info.h`, and the MIT RM headers. No
nouveau kernel source and no Linux or GPL source were read. The nouveau nvkmd
backend was used only for its op names. Its ioctl structures, its layout and
its op grouping are not used here.

## 2. What NVK needs: nvkmd and the DRM assumptions around it

nvkmd (`nvkmd.h`) has five objects, each with an ops table: `pdev`, `dev`,
`mem`, `va` and `ctx`. The nvkmd core (`nvkmd.c`) keeps the list that maps a
device's memory by VA, map refcounting and the helpers.

NVK assumes DRM in four places outside nvkmd, and in the nvkmd core's
dispatch. Line numbers in this document are for Mesa 26.3.1.

| Where | Assumption | nvrm backend |
|---|---|---|
| `nvk_instance.c`: `physical_devices.try_create_for_drm = nvk_create_drm_physical_device` | GPUs are found only by walking DRM devices | set `physical_devices.enumerate` (the runtime hook in `vk_instance.h:158`) to an nvrm enumerator that calls `nvrm_enumerate()` and creates one pdev per GPU. A host with no `/dev/dri` still lists the GPU. If both backends are ever built, DRM stays the fallback |
| `nvk_device.c:264`: `copy_sync_payloads = vk_drm_syncobj_copy_payloads` | DRM syncobj | take it from the pdev (`nvkmd_pdev` gets a `copy_sync_payloads` member). Section 5 defines it |
| `nvk_device.c:260`, `nvk_wsi.c:24`: DRM fds for WSI and `VK_EXT_physical_device_drm` | a DRM fd exists | return -1, and do not advertise `VK_EXT_physical_device_drm`. Direct-to-display goes through NVKMS later |
| `nvk_physical_device.c`: the DRM render/primary `dev_t` in `pdev->drm` | DRM device numbers | zero. The device UUID comes from the RM UUID (`nvrm_device_info.uuid`) |
| nvkmd core, `nvkmd.c`: `nvkmd_try_create_pdev_for_drm` calls only nouveau | one backend | add `nvkmd_try_create_pdev_for_nvrm(nvrm_device *, ...)` and build `nvkmd/nouveau/` off for this target (meson option, section 7) |

## 3. Op map

### 3.1 Locking

`cl` is the backend's `nvrm_client` (one per `nvkmd_dev`). A client is not safe
for concurrent use (`nvrm.h`), and NVK calls nvkmd from several threads (the
queue submit thread, the application and the upload queue). The locking rule
is: **no call that can block waiting on another thread is made under the client
lock.**

- The client mutex covers only RM object create, free, map, unmap and control
  calls, which return without waiting on the GPU or on another thread.
- Each channel has its own submit lock for GPFIFO writes and the doorbell.
  When the ring is full, the lock is dropped while waiting for space.
- CPU waits (section 5) take no client lock. They use per-thread event
  descriptors, described next.


**Event descriptors** (one model, used by sections 4 and 5):

- Each pair (waiting thread, `nvkmd_dev`) has its own event descriptor. It is
  its own open of the nvidia device with its own `NV01_EVENT_OS_EVENT`.
- The event is bound **at device level**, on the subdevice, with
  `NV2080_CTRL_CMD_EVENT_SET_NOTIFICATION`, to two notifications:
  - the semaphore-release notification that every channel raises together
    with its releases (the non-stall interrupt);
  - `NV2080_NOTIFIERS_RC_ERROR`.

  The exact notifier indices need verification for semaphore notifications. Because these bindings are
  not per channel, a channel created after the descriptor was opened is
  covered without rebinding.
- **The one per-object exception:** a sync shared with another process
  (exported or imported) is an `NV_SEMAPHORE_SURFACE` (section 5). A waiter on
  it also binds a value waiter of that surface to its descriptor for the
  length of the wait. A peer signals through the surface, not through our
  subdevice, so without this binding a cross-process signal would only be
  seen at the next slice.
- A CPU signal of a shared sync goes through the RM control of its
  `NV_SEMAPHORE_SURFACE` that sets the value, so that the value waiters in
  other processes fire; a plain store would wake no one there.
- A CPU signal of a pool sync within the process wakes waiters with
  `NV2080_CTRL_CMD_EVENT_SET_TRIGGER` on the device notification.
- **Ownership:** a descriptor is opened, used and closed only by its own
  thread. It is cached in a thread-specific key (`pthread_key_create`). Each
  `nvkmd_dev` has a generation number, and `dev.destroy` only bumps it; it
  never closes another thread's descriptor. The owning thread closes a stale
  descriptor (generation changed) on its next wait, or in the key destructor
  at thread exit. So no thread can close a descriptor number that has since
  been reused for something else, and no descriptor is closed under a thread
  blocked in `poll` on it.
- A wake is never consumed by another waiter, and draining an event touches
  only that thread's descriptor.
- **The wait loop is fixed:** read the values; if they are not reached, drain
  the descriptor, then read the values again, then sleep only if they are
  still not reached. Draining after a read but before the sleep, without that
  second read, could swallow a signal and sleep a whole slice.
- On every wake, including the slice timeout, the waiter also reads the mapped
  error notifier of every live channel of the device directly (section 4). No
  flag that another thread must set is involved.

**Test knobs:** the sleep slice is `nvrm_open_opts.wait_slice_ms` (new in
default 100 ms), and in the fake backend also
`NVRM_FAKE_SLICE_MS`. One bound, **T_wake = 20 ms**, is used by every wake
test below. It must be far below the slice used in the test (10 s), so that
passing shows a wake by event and not by slice timeout. On a loaded CI runner
the bound is relaxed through `NVRM_FAKE_T_WAKE_MS`, never the slice.

Fake-backend CI tests (slice 10 s):

- Thread A waits on a timeline value and thread B signals it from the CPU. A
  returns within T_wake of B's signal.
- Negative variant: a fake-backend knob suppresses the wake. The same test
  must then time out, which shows that the test can fail.
- Two waiters on two syncs: signal one, and only that waiter returns within
  T_wake. Then the same for the other.
- Lost-wake window: a knob injects the signal between the first read and the
  drain. The waiter still returns within T_wake.
- Device re-creation: create a device, wait, destroy it, create another, then
  wait again from the same thread. It returns within T_wake of a CPU signal.
- Descriptor reuse: thread T waits on device D1, and the test records the
  descriptor number N that T cached. The main thread destroys D1, then opens
  `/dev/null` up to N + 8 times. Getting N while T is alive is a **failure**,
  because it means destroy closed T's descriptor. Then T exits and closes its
  own stale descriptor, and every `/dev/null` descriptor opened must still be
  valid (`fcntl(F_GETFD)`).
- Two processes: a peer CPU-signals a shared sync, and the waiter returns
  within T_wake.
- Thread churn: 10,000 threads each do one CPU wait and exit. The number of
  open nvidia descriptors in the process must not grow.

### 3.2 Table

The last column is the **planned** stub behaviour. None of it is written yet.
Longer reasoning is in section 3.3.

| nvkmd op | libnvrm call (stage) | RM class or control | Planned stub behaviour |
|---|---|---|---|
| `try_create_pdev_for_nvrm` | `nvrm_device_get`, `nvrm_device_info_get` | `NV0000_CTRL_CMD_GPU_*`, `GPU_GET_INFO_V2`, `GR_GET_INFO`, class list | to work: fills `nv_device_info` (section 6) |
| `pdev.destroy` | `nvrm_close` | free the root client | to work |
| `pdev.get_vram_used` | none yet: `has_get_vram_used = false` | `FB_GET_INFO_V2` | returns 0 |
| `pdev.get_drm_primary_fd` | none | none | NULL op (returns -1) |
| `pdev.create_dev` | `nvrm_client_open(NVRM_OPEN_ALLOW_MAP)`, `nvrm_vaspace_info_get` | `NV01_DEVICE_0`, `NV20_SUBDEVICE_0`, `FERMI_VASPACE_A` | every `vkCreateDevice` returns `VK_ERROR_FEATURE_NOT_PRESENT` and logs the stub line (3.3) |
| `dev.get_gpu_timestamp` | `nvrm_gpu_timestamp` | `NVC361_TIME_0/1` in USERMODE (3.3) | returns 0 |
| `dev.alloc_mem` | `nvrm_mem_alloc`: `LOCAL`/`VRAM` to `NVRM_MEM_VRAM`, `GART` to `NVRM_MEM_SYSMEM` (GB10: always system memory) | `NV01_MEMORY_LOCAL_USER` / `NV01_MEMORY_SYSTEM` via `NVOS32` | not reached |
| `dev.alloc_tiled_mem` | **gap**: no PTE kind or compression in `nvrm_mem_params` | `NVOS32_ATTR_*` | `has_alloc_tiled = false` |
| `dev.import_dma_buf` | `nvrm_mem_import_fd` for RM export fds; dma-buf import requires a separate interface | `NV_ESC_RM_IMPORT_OBJECT_FROM_FD` | `has_dma_buf = false` |
| `dev.alloc_va` | `nvrm_va_reserve`: `SPARSE`, `ALLOC_FIXED`; `REPLAY` from a range the backend reserves at the top | `NV50_MEMORY_VIRTUAL` | not reached |
| `dev.create_ctx` | `nvrm_chan_create` | section 4 | not reached |
| `mem.free` | `nvrm_mem_free` | free | n/a |
| `mem.map` | `nvrm_mem_map_cpu`, more than one per object; **gap**: fixed address | `NV_ESC_RM_MAP_MEMORY` + mmap | n/a |
| `mem.overmap` | **gap**: replace-first order (3.3) | none (CPU side) | `has_overmap = false` |
| `mem.sync_to_gpu`, `sync_from_gpu` | cached sysmem: cache clean/invalidate by range (`util/cache_ops.h`); WC or Device: no-op | none | n/a |
| `mem.export_dma_buf` | `nvrm_mem_export_fd`: an RM export fd (OPAQUE_FD), not a dma-buf | `NV_ESC_RM_EXPORT_OBJECT_TO_FD` | n/a |
| `mem.log_handle` | RM handle (`nvrm_mem_info.handle`) | none | n/a |
| `va.free` | `nvrm_va_release` | free | n/a |
| `va.bind_mem` | `nvrm_mem_map_gpu` at `va->addr + va_offset_B` | `NV_ESC_RM_MAP_MEMORY_DMA`, `DMA_OFFSET_FIXED` | n/a |
| `va.unbind` | `nvrm_mem_unmap_gpu`; **gap**: unmap by VA range | `NVOS47` | n/a |
| `ctx.exec` | `nvrm_chan_submit` | GPFIFO, `GP_PUT`, doorbell | not reached |
| `ctx.bind` | `bind_mem`/`unbind` on a worker thread (3.3) | as above | not reached |
| `ctx.wait` | GPU: semaphore acquire, except on an imported sync, which goes to the CPU-side worker (3.3); bind ctx: the worker | section 5 | not reached |
| `ctx.signal` | GPU: semaphore release, then flush; bind ctx: the worker | section 5 | not reached |
| `ctx.flush` | `GP_PUT` and doorbell (section 4) | `BLACKWELL_USERMODE_A` 0xc761 | not reached |
| `ctx.sync` | flush, then a CPU wait on the channel's progress semaphore | section 5 | not reached |

### 3.3 Notes on the table

- **The stub's result and log line.** The stub implements enumeration and
  nothing else. Every later operation needs a device, so `vkCreateDevice`
  returns `VK_ERROR_FEATURE_NOT_PRESENT`: the device supports no feature that
  a queue needs. Because that code alone reads like "a requested feature is
  missing", the stub also logs one line, defined once as a macro in the patch
  (`NVK_NVRM_STUB_MSG`) that the probe's check is generated from:
  `nvk-nvrm: this build can list NVIDIA GPUs but cannot create a Vulkan device yet (queues are not implemented); to use another driver, set VK_LOADER_DRIVERS_SELECT or VK_ICD_FILENAMES`.
  The test-boot row in section 8 greps for this literal string, and so does
  the CI row on the fake backend, so a generic NVK failure with the same
  `VkResult` does not pass, and a reworded message fails CI.
- **GPU timestamp:** `TIME_0` and `TIME_1` are two 32-bit registers on a
  Device-nGnRE mapping, read as aligned 4-byte loads. The read is hi, lo, hi
  again, retried until both hi values match, so a wrap of `TIME_0` between the
  loads cannot make the value jump by 2^32 ns. Fake test: a register pair that
  wraps between reads must still give a monotonic value.
- **`mem.map`:** NVK needs an internal mapping and a client mapping of the same
  object at the same time, and `NVKMD_MEM_MAP_FIXED` for the client mapping.
  libnvrm allows more than one CPU mapping per object, but no fixed address. Unless BAR mappings
  are known to be Normal memory, `mem.map` of an `NVRM_MEM_VRAM`
  object is refused with `VK_ERROR_MEMORY_MAP_FAILED` (note 6.2).
- **`mem.overmap`:**
  1. Replace the client mapping with anonymous memory **first**:
     `mmap(MAP_FIXED|MAP_ANON)` directly over the still-mapped range, which
     is atomic. Unmapping first would leave the range free for another
     thread's `mmap`, which the `MAP_FIXED` would then silently replace.
  2. Then libnvrm still issues the RM-side unmap (`NV_ESC_RM_UNMAP_MEMORY`)
     for the original linear address, so the kernel's mapping record is not
     leaked. This goes through **its own libnvrm entry point**, which issues
     only the ioctl and never calls `munmap` on the client range; the plain
     `nvrm_mem_unmap_cpu` must not be used here, because its `munmap` would
     free the range again and reopen the race. Use the published
     unmap path in open-gpu-kernel-modules first, to confirm what RM checks
     when the VMA has already been replaced. If RM refuses, the fallback is an
     RM-side "forget mapping" call.

  Tests: while a second thread loops `mmap(NULL, len)`, overmap in a loop;
  assert that no address the second thread gets falls inside the overmapped
  range, and that the whole range stays mapped (`mincore()` succeeds on every
  page) and reads back as zero-filled memory. A 10^5-iteration overmap loop
  on one object must leave the client's
  RM mapping count where it started.
- **`va.unbind`:** the libnvrm call takes the mem object, and nvkmd `unbind` gives
  only a VA range. Either libnvrm unmaps by range, or the backend keeps a VA
  to (mem, offset) interval map per va.
- **The CPU-side worker.** Each queue has one worker thread, which does the
  work that must not be put on the GPU or must not block the caller:
  - **`ctx.bind`:** RM maps are synchronous, so a bind context is a CPU queue
    served by the worker. The worker waits on the context's waits, applies
    the binds in order, then signals. A bind that waits on a value the same
    application thread signals later (`vkQueueBindSparse` and then
    `vkQueueSubmit`) cannot then deadlock. Test: that single-thread sequence
    must complete.
  - **Waits on imported syncs** (section 4, "Another process"): the worker
    holds the waiting batch until the value is reached.
  - **`copy_sync_payloads` from an imported source** (section 5): the same.

## 4. Submission channels

One `nvkmd_ctx` with any of `COPY`, `2D`, `3D`, `M2MF` or `COMPUTE` becomes:

- a **TSG** (`KEPLER_CHANNEL_GROUP_A`, 0xa06c) on the client's VA space, with
  engine type graphics (which covers 3D, compute, 2D and I2M) or copy;
- one **GPFIFO channel** in it (`BLACKWELL_CHANNEL_GPFIFO_B` 0xca6f on GB20x, `_A`
  0xc96f on GB10x; libnvrm picks it from `cls_gpfifo` in its chip family table).
  The channel has:
  - `NV_CHANNEL_ALLOC_PARAMS` with `hVASpace`;
  - `hUserdMemory` in system memory, CPU-mapped (uvm-bsd already uses sysmem USERD);
  - a ring of 2^n 8-byte GPFIFO entries in sysmem, mapped to the GPU and CPU;
  - `hObjectError` (an error notifier) and `hObjectEccError`;
- the **engine objects** bound to fixed subchannels, the way NVK's push code
  expects: 3D `BLACKWELL_B` 0xce97, compute `BLACKWELL_COMPUTE_B` 0xcec0, I2M
  `BLACKWELL_INLINE_TO_MEMORY_A` 0xcd40 and 2D (class from the class list),
  each `_A` on GB10x. NVK already emits the `SET_OBJECT` methods in its init
  push, so libnvrm only allocates the RM objects;
- **copy** (`BLACKWELL_DMA_COPY_B` 0xcab5, `_A` on GB10x): a context that asks
  for `COPY` only gets a TSG and channel on a copy engine. Whether a channel
  on the graphics runlist can also host the copy class, which NVK's graphics
  queue uses in the same push stream, is **not known**. The channel submission probe answers
  it. If it cannot, the backend must not offer `COPY` on a graphics
  context. NVK's copies on that queue then need another path, and that is a
  driver capability to verify. Fake
  test: create a `3D|COPY` context and check which channel the copy
  subchannel lands on;
- the **work-submit token** (`NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN`,
  0xc36f0108) and the per-device CPU mapping of `BLACKWELL_USERMODE_A`, whose
  `NOTIFY_CHANNEL_PENDING` register (0x90) is the doorbell.


`exec` takes an array of `n` `nvkmd_ctx_exec` elements and writes one GPFIFO
entry per element: address, length in dwords, and `no_prefetch` to the entry's
fetch and sync bits. This matches `nvrm_chan_submit(ch, entries, n)`.

**Capacity.** A ring of `E` entries holds at most `E - 1` pending entries,
because `GP_PUT == GP_GET` means empty. Every batch the backend submits ends
with one entry of its own: the release of the channel's progress semaphore
(ring space, below), a small push segment the backend owns. So one batch
carries at most `E - 2` NVK elements, and `nvrm_chan_gp_space` reports space
for NVK elements with that entry already subtracted.

**Splitting.** nvkmd does not bound `n`, and a command buffer can have more
push chunks than the ring has entries. So a call with a large `n` is split
into batches of at most `E - 2` elements, all under one ticket (below), in
order.

- An element with `incomplete` set and the element after it always go in the
  same batch.
- A run of `k` `incomplete` elements needs `k + 1` slots, with its
  terminating element. So a run longer than `E - 3` cannot be placed and is
  refused with an error.
- A last element with `incomplete` set breaks the nvkmd contract and is
  refused.

Fake tests, on an 8-entry ring:

- with space for one NVK element, an incomplete pair completes once the fake
  `GP_GET` advances;
- `n = 6` on an empty ring goes in one batch, with the release in the seventh
  slot;
- `n = 24` completes in order as the fake `GP_GET` advances, and the decoded
  order matches the input;
- a run of 6 `incomplete` elements and its terminator is refused at once;
- a run of 5 `incomplete` elements and its terminator goes in one batch, with
  the release in the seventh slot.


**Memory types:** the GPFIFO ring and USERD are system memory, mapped cached on
a coherent platform and WC (arm64 Normal non-cacheable) otherwise. Neither is
ever a Device-nGnRE mapping. The doorbell is the only device-memory write on
the submit path.

**Flush ordering:**

1. Write the GPFIFO entries.
2. Store barrier for normal memory (`dmb oshst` on arm64, `sfence` on amd64),
   so the GPU cannot see the new `GP_PUT` with a stale entry. On WC memory both
   stores could otherwise reach the GPU out of order.
3. Store `GP_PUT` in USERD.
4. A store barrier that also orders normal memory against device memory
   (`dsb st` on arm64, `sfence` on amd64). A store-release on `GP_PUT` alone
   does not order it against the later Device-nGnRE doorbell write, so the GPU
   could see the doorbell and read a stale `GP_PUT`: a lost kick.
5. Write the token to the doorbell.

The same sequence goes into the shared encoder path used by uvm-bsd. A unit
test checks the barrier sequence in the encoder output, because a hardware
stress row may never hit the window. No syscall is needed per submit. The channel submission probe
test boot has a stress row: 10^6 single-entry submits, each followed by a
wait, with no timeout allowed.

**Ring space:**

- libnvrm tracks `GP_GET` from USERD.
- Submitters are served in arrival order. A per-channel ticket is taken under
  the submit lock, and a waiter re-checks space under the lock when its turn
  comes. So a later small `exec` cannot slip in ahead of an earlier one that
  is waiting, and the in-order channel keeps the order of the calls.
- When the ring is full, the waiter drops the lock and waits.
- The wake source is the channel's **progress semaphore**. The backend
  appends a release of it to every submitted batch (the same semaphore
  `ctx.sync` uses), and the release raises the device notification that the
  per-thread event descriptors listen to (section 3.1). So a ring full of
  batches without releases of their own still wakes the waiter.
- Each slice timeout also re-reads `GP_GET` and the error notifiers.

Fake test: fill the ring with NOP-only batches, set the slice to 10 s, then
advance `GP_GET`. The waiter must proceed within T_wake (section 3.1).

**Device loss:**

- The error notifier of a channel is mapped into the CPU and read on every
  flush.
- `NV2080_NOTIFIERS_RC_ERROR` is bound at device level to every per-thread
  event descriptor (section 3.1). There is no per-channel event.
- Every CPU sleep is capped at a slice (100 ms to start, configurable for
  tests). On every wake, including the slice timeout, the waiter reads the
  mapped error notifier of **every live channel** of the `nvkmd_dev` directly.
  If any of them reports an error, the device is lost.
- A timeline sync is not bound to one channel, and the signalling submit may
  not exist yet when the wait starts. So the waiter checks all channels of the
  device rather than "its" channel. This covers channels created after the
  wait began.
- So a `UINT64_MAX` wait whose signaller faulted returns
  `VK_ERROR_DEVICE_LOST` instead of hanging. Fake tests:
  - open the thread's descriptor with one wait; create a new channel; submit
    and flush once; fault the channel with no further flushes. A `UINT64_MAX`
    wait must return `DEVICE_LOST` within two slices;
  - the same with the slice set to 10 s must return within T_wake, through
    the RC-error notification.
- **Another process.** An imported sync whose signaller is in another
  process is the exception. This process cannot see that device loss.
  - A **CPU wait** on such a sync logs once per sync, after 5 s without
    progress:
    `nvk-nvrm: no progress for 5 s on a semaphore shared by another process; this process cannot see that process's GPU loss, so the wait ends only at its timeout (never, if the timeout is infinite); check that the other process is still running`.
    The wait then ends at its timeout. The limitation is written in the
    known-limitations section of the planned `mesa/nvk-nvrm/README.md`. Fake
    test: a finite timeout with a peer that never signals returns
    `VK_TIMEOUT`, and the line is logged once.
  - A **GPU wait** on an imported sync is never put on a channel as an
    acquire, because a channel blocked on it would stay blocked with no
    limit. The queue's **CPU-side worker** (section 3.3) holds the waiting
    batch, and every later batch of that queue, until the capped CPU wait
    sees the value. Only then does it submit them. The queue still waits, as
    it would on any driver: a `vkWaitForFences` or `vkWaitSemaphores` with a
    finite timeout on its work returns `VK_TIMEOUT`. What this gains is that
    no channel is ever wedged, so other queues, other contexts and the device
    stay healthy. `ctx.destroy` and `dev.destroy` cancel the worker's wait and
    drop the held batches, so `vkDestroyDevice` returns. (Destroying a device
    with pending work is outside the Vulkan rules, but it must not hang the
    process.) Fake test: import a sync, submit a GPU wait on it, never signal
    from the peer. Then work on a second queue completes, a fence wait on the
    first queue's work with a finite timeout returns `VK_TIMEOUT`, and device
    destroy returns within T_wake with the worker thread joined.
- Once a context is dead, every later op on it returns `VK_ERROR_DEVICE_LOST`.


API shape:
`nvrm_chan_create(cl, &nvrm_chan_params{engines, gpfifo_entries}, &ch)`,
`nvrm_chan_submit(ch, const nvrm_gp_entry *, n)`, `nvrm_chan_kick(ch)`,
`nvrm_chan_gp_space(ch)`, `nvrm_chan_status(ch)` and `nvrm_chan_destroy(ch)`.
The method encoder is shared with uvm-bsd's `uvm_hal_methods.h`. NVK keeps
`nv_push.h`, and a test checks that both produce the same words.

The fake backend runs the GPFIFO: it decodes entries, runs NOP, semaphore
release and acquire, and copy methods, and records the rest. CI drives NVK's
own init push through it.

## 5. Fences: one RM semaphore model in place of DRM syncobj

NVK hands its sync types to the Vulkan runtime (`pdev->sync_types`;
`nvk_mem_stream.c` uses `sync_types[0]`). The nvrm backend provides **one
native timeline sync type**, `nvkmd_nvrm_sync`:

- **Storage:** a 64-bit value. Syncs that are never exported live in a
  per-device semaphore pool of system memory. The pool is mapped CPU-cached
  where the platform is coherent and WC otherwise. It is never a Device-nGnRE
  BAR mapping, because CPU waits read it constantly. The pool has one slot per
  sync, with a slot allocator in libnvrm (`nvrm_sem_pool_*`).
- **Exportable syncs** (created with `VkExportSemaphoreCreateInfo` or
  `VkExportFenceCreateInfo`) each get **their own object**, which holds only
  that value. An export never hands out the pool, so another process can never
  read or write this process's other fences. The object is an
  `NV_SEMAPHORE_SURFACE` (0xda), not general memory, so that an import can
  check its class (below).
- **GPU signal:** host-class semaphore release in the channel (`SEM_ADDR_LO/HI`,
  `SEM_PAYLOAD_LO/HI`, `SEM_EXECUTE` with operation `RELEASE`, a 64-bit
  payload and `RELEASE_WFI` enabled), **followed by the host-class non-stall
  interrupt method**, which raises the semaphore-release notification that
  CPU waiters and ring-space waiters sleep on (section 3.1). Without it, every
  GPU-signalled CPU wait would wake only at the slice timeout. The method's
  name and encoding are verified in the channel submission probe (section 9). A fake decode
  test asserts that the backend's release segment contains it, and a hardware
  row checks that a GPU release wakes a CPU waiter within T_wake with the
  slice at 10 s. Mesa's copy of `clc96f.h` and the RM copy
  are both trimmed: they carry no `ACQ_CIRC_GEQ` and no 64-bit payload value.
  Both are in `clc86f.h`, and the GB10x and GB20x values are **to be verified** in the
  channel submission probe (a fake-backend decode test plus one hardware release).
- **GPU wait:** semaphore acquire on the 64-bit value. The acquire in
  `clc86f.h` is `ACQ_CIRC_GEQ`, a wraparound compare: it passes when
  `(int64_t)(current - wanted) >= 0`, which is not a plain `>=`. The design
  keeps that compare and makes every side agree with it:
  - the CPU wait uses the same signed difference;
  - `maxTimelineSemaphoreValueDifference` is reported as at most `2^63 - 1`.

  If the channel submission probe finds a strict (non-circular) 64-bit GEQ acquire on
  GB10x and GB20x, it may replace this, with the CPU side changed to match. Fake
  decode tests, with the GPU acquire and the CPU wait checked separately:
  - `current = 0`, `wanted = 2^63 - 1` (inside the advertised difference):
    both must **not** pass (the in-range check);
  - `current = 0`, `wanted = 2^63 + 1` (outside it): both **pass** under the
    circular compare, while an unsigned compare would not pass. This is the
    case that catches an unsigned compare on either side;
  - `current = 2^63`, `wanted = 1`: the difference is `2^63 - 1`, so both
    pass (the in-range positive side);
  - `current = 2^63 + 1`, `wanted = 1`: the difference is `2^63`, which reads
    as negative, so both must **not** pass (the boundary).

  The acquire works across channels in one client. A sync imported from
  another process is never acquired on the GPU (section 4, device loss); its
  waits go through the CPU-side worker.
- **CPU wait:** spin on the mapped value for a short bounded time, then sleep
  on the waiting thread's event descriptor (section 3.1). The wake comes from
  `NV01_EVENT_OS_EVENT` on the device's semaphore-release notification (a
  channel non-stall interrupt raised together with each release), or, for a
  sync shared with another process, from the value waiter of its
  `NV_SEMAPHORE_SURFACE` (the exception in section 3.1). Every sleep is
  capped and reads the mapped error notifiers of every live channel
  (section 4). The FreeBSD way to wait is `kevent(2)` on the device fd, which
  needs `d_kqfilter` in `nvidia_dev.c` (which requires a kernel change and boot test). Until then, `poll(2)` works, because the cdev already has `d_poll`.
- **CPU signal:** a store-release of the value, then a wake with
  `NV2080_CTRL_CMD_EVENT_SET_TRIGGER` on the device notification (section 3.1).
- **vk_sync features for V1:** `TIMELINE | GPU_WAIT | GPU_MULTI_WAIT |
  CPU_WAIT | CPU_SIGNAL | WAIT_ANY | WAIT_BEFORE_SIGNAL`. The GPU acquire just
  waits, so GPU-side wait-before-signal comes for free, and the bind context's
  worker thread (section 3) covers the CPU side. `WAIT_PENDING` is **not**
  claimed: a bare value records only completed signals, not submitted ones, so
  it cannot tell "submitted" from "not yet submitted". Adding a submitted
  high-water mark per sync, shared across processes, is a later design.
  Binary semaphores and fences use the runtime's `vk_sync_binary` over this
  type. Before implementation, check against `vk_queue.c` that this feature
  set selects immediate submit and needs no `vk_sync_timeline` emulation.
- **copy_sync_payloads** (used by WSI and by semaphore export with a pending
  source): queued on a GPU context as an acquire on the source value followed
  by a release on the destination. It does not block, and the destination is
  not signalled before the source. Reading the source value on the CPU would
  copy a stale value while rendering is still running. If the source is an
  **imported** sync, the acquire is not put on the GPU (section 4); the
  queue's CPU-side worker (section 3.3) waits for the source and then
  signals the destination. Fake tests: with the source pending, the
  destination must not read as signalled until the source is released; with
  an imported source whose peer never signals, unrelated work on another
  queue still completes.
- **External semaphores:** `OPAQUE_FD` is the RM export fd of the sync's own
  `NV_SEMAPHORE_SURFACE` object. On import, libnvrm checks the **RM class** of
  the imported object, which RM reports and which a `vkAllocateMemory`
  allocation cannot have. A size check alone would accept any one-page buffer.
  Anything that is not a semaphore surface is refused with
  `VK_ERROR_INVALID_EXTERNAL_HANDLE`. Fake test: export a one-page
  `VkDeviceMemory` and import it as a semaphore; it must be refused. If the semaphore export probe finds that 0xda objects cannot be exported, the fallback is a weaker
  check, and the documentation then says plainly that a shared value is only
  as trustworthy as its exporter. `SYNC_FD` is not
  advertised: it needs the cross-vendor `gpusync(9)` bridge. The compositor's
  explicit sync on the native seat uses the same 64-bit semaphores.
- **Device loss:** a wait that finds an error in the mapped error notifier of
  any live channel of the device returns `VK_ERROR_DEVICE_LOST` (section 4).

The kernel has no scheduler and no syncobj: ordering is in-order channels plus
semaphore acquires. This is the model NVIDIA's own user space uses on RM. Its
goal is to reach the submit latency Linux has. That is not measured yet; the
channel submission probe measures it.

## 6. Device information: `nvrm_device_info` to `nv_device_info`

| `nv_device_info` | Source |
|---|---|
| `type` | `SOC` only on a positive signal, otherwise `DIS` (note 6.1) |
| `pci.{domain,bus,dev,func,revision_id}`, `device_id` | `pci_*` |
| `chipset` | `architecture` + `implementation` (e.g. 0x1b0 + 0x6 = GB206). Check against the NVK chipset table |
| `device_name`, `chipset_name` | **gap**: the RM marketing name (`NV2080_CTRL_CMD_GPU_GET_NAME_STRING`) and a family name from the chip family table |
| `sm` | `sm_version_major * 10 + minor` (120 / 121) |
| `gpc_count`, `tpc_count` | `gpc_count`, `tpc_count` |
| `mp_per_tpc`, `max_warps_per_mp`, `max_blocks_per_mp` | **gap**: `NV2080_CTRL_CMD_GR_GET_INFO` indices, or the chip family table |
| `cls_gpfifo`, `cls_compute`, `cls_eng3d`, `cls_copy` | as is |
| `cls_eng2d`, `cls_m2mf`, `cls_vdec` | **gap**: pick from `classes` (2D `FERMI_TWOD_A` 0x902d, I2M 0xcd40, NVDEC) in the chip family table |
| `has_transfer_queue` | `cls_copy != 0` |
| `has_video` | false in V0/V1 |
| `nc_atom_size_B` | **gap**: the host CPU cache line size, read at run time (note 6.3) |
| `vram_size_B` | `vram_size` |
| `bar_size_B` | `bar1_size` only where BAR mappings are known to be Normal memory; otherwise 0 (note 6.2) |
| `max_smem_per_wg_kB`, `sm_smem_sizes_kB[]` | **gap**: chip family table |
| `zcull_info` | **gap**: `NV2080_CTRL_CMD_GR_GET_ZCULL_INFO`; `has_zcull_info = false` until then |

Without these gaps closed, NVK either refuses the device or computes wrong
limits.

**Memory heaps** (memory attribute rule): CPU mappings of BAR memory on the
Altra are Device-nGnRE, so unaligned CPU access traps. NVK copies into
host-visible maps with ordinary `memcpy`. So the backend reports VRAM as
device-local and **not host-visible**: no ReBAR-style heap. Host-visible memory
is sysmem only. On GB10 there is one heap, device-local and host-visible
(coherent over C2C).

Notes:

- **6.1 `type`.** `SOC` needs a positive signal: the GB10 architecture and
  implementation in the chip family table, or an RM SoC/C2C flag. A discrete
  chip that reports 0 VRAM (for example because the FB query failed) is
  **refused**, rather than given the GB10 heap layout, since that layout would
  put host-visible maps on BAR memory. Fake test: the `discrete` profile with
  `vram_size = 0` must fail pdev creation.
- **6.2 `bar_size_B` and VRAM CPU maps fail closed.** The backend reports
  `bar1_size`, and allows `mem.map` of `NVRM_MEM_VRAM`, only when there is a
  positive signal that BAR mappings are Normal memory. Such a signal is a WC
  mapping on amd64, or a platform-table entry from the memory-attribute rule
  (`src/gb10-memattr/`) that says so. Without it, including when the
  attribute query fails or returns unknown, `bar_size_B` is 0 and VRAM
  `mem.map` returns `VK_ERROR_MEMORY_MAP_FAILED`. Fake tests: the `discrete`
  profile with `bar1_size == vram_size` gives no memory type with both
  `DEVICE_LOCAL` and `HOST_VISIBLE`, both with the Device-nGnRE attribute and
  with the attribute query made to fail.
- **6.3 `nc_atom_size_B`.** It is the flush granularity in `sync_to_gpu`: 64 on
  the Neoverse N1 cores of the Altra. On a coherent GB10 path it is not used
  for correctness.

## Implemented backend


- **Device, memory, VA, bind, context, exec, sync** are implemented with
  libnvrm's calls. Every memory object gets a VA of its own, bound over the
  whole object, because NVK reads `mem->va`. A VA keeps its own list of
  bindings: libnvrm unmaps a whole mapping that overlaps a range, so a
  partly unbound binding is split and the part that stays is mapped again.
  A binding holds a reference on its memory.
- **Waits, signals and binds run on the CPU, in the calling thread.** There
  is no worker thread (section 3.3). A wait blocks until the sync has its
  value; a signal waits for the GPU to finish what the context submitted
  (the channel's progress semaphore) and then signals the sync; a bind is
  done when the call returns. The sync types are a binary sync and the
  runtime's timeline sync made from it (`nvk_mem_stream_init` wants the
  timeline type first). This is correct and simple, and it serialises a
  queue with its GPU work. The single-thread sequence `vkQueueBindSparse`
  then `vkQueueSubmit` that waits on the bind's semaphore is the one the
  worker thread was for; with the runtime's threaded submit it is served by
  the queue thread, and it is not proven here.
- **Mappable LOCAL memory goes to system memory** when the GPU's BAR map is
  not known to be safe (`bar_size_B` is 0 on a discrete GPU). NVK maps its
  LOCAL memory (zero page, upload and descriptor heaps) with memcpy, and a
  device mapping faults on that. Memory that asks for VRAM by name keeps
  VRAM, and its CPU map is refused.
- **Off for now:** `has_alloc_tiled` (libnvrm names three page kinds, not
  the hardware's PTE kind numbers), `has_map_fixed` and `has_overmap`
  (libnvrm's fixed map refuses an occupied range, and NVK maps over a range
  the application reserved), `has_dma_buf`, `has_compression`, zcull, and the
  GPU timestamp (the host clock stands in).
- **Class of the 2D, memory-to-memory and video engines** comes from libnvrm;
  where libnvrm has no memory-to-memory class (GB20x), `cls_m2mf` is the
  newest Kepler class, because NVK reads 0 as "older than Fermi" and pushes
  to an engine its queues do not have.
- **The error log.** `vk_errorf()` asserts on a device-class code with a
  physical device object, which NVK passes for some allocations. The backend
  logs every failure itself and goes through the runtime only where that is
  safe.
- **Tests:** `cloudbsd/tests/nvkmd-nvrm-test.c` of the fork drives every
  operation and every error path against libnvrm's fake backend; the fake's
  channel classes now equal the GB20x classes of its own device (3D 0xce97,
  compute 0xcec0), because NVK binds the classes the device reports.
- **Test boot:** `make-be.sh -K` stages a build of the fork; the row
  `nvk-nvrm-vulkan` runs `vulkaninfo --summary`, the device probe and the
  compute dispatch (`nvk-nvrm-compute`) and the draw test (`nvk-nvrm-draw`), and a failure carries its full
  reason.
