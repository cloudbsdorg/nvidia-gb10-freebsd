# The parity matrix: `gpu-smi` and `nvidia-smi`

`gpu-smi` is the native FreeBSD monitor of this repository: it reads the GPU
through the RM control interface of the driver (see
[`docs/RENDER-UAPI.md`](RENDER-UAPI.md) for the other native interface) and
prints what the GPU is doing now. `nvidia-smi` is NVIDIA's own tool; on
arm64 it exists only as the Linux binary under the Linuxulator, and NVIDIA's
FreeBSD build of it is amd64-only.

This matrix says which fields of `nvidia-smi` (and of the NVML library it
uses) `gpu-smi` has, and which it does not have, with the reason. The fields
and their names are the published ones of NVML and of the `nvidia-smi`
manual; the numbers behind them come from the RM controls named in the last
section, all of them from the MIT sources of open-gpu-kernel-modules
580.178.04.

Every value `gpu-smi` prints is either available or carries the reason it is
not. Nothing is invented to fill a gap.

## The device

| `nvidia-smi` field | `gpu-smi` | Source | Notes |
|---|---|---|---|
| `Name` | no | — | The product name is marketing, not a measurement: the RM does not report it. The PCI identity (`uuid`, vendor, device, subsystem) is in the device information of `nvrm-info(8)`. |
| `UUID` | yes | RM | `NV2080_CTRL_CMD_GPU_GET_GID_INFO` (the GPU identity information). |
| `PCI Bus Id` | yes | OS | The PCI location of the device, from the card list of the driver. |
| `Driver Version` | yes | OS | The version of the kernel module. |
| `CUDA Version` | no | — | The CUDA driver version belongs to the CUDA runtime (`libcuda`), not to the RM. The compute capability of the GPU is in the device information of `nvrm-info(8)`. |
| `Temperature` | no | — | Unavailable, reason `no_control`: the open driver sources hold no control that reports the temperature of the GPU. |
| `Fan Speed` | no | — | Unavailable, reason `no_control`: same. A card with no fan reports nothing anyway. |
| `Performance State` | yes | RM | `NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE`. |
| `Persistence Mode` | no | — | A setting of the driver, not a measurement of the GPU. |

## The utilization and the memory

| `nvidia-smi` field | `gpu-smi` | Source | Notes |
|---|---|---|---|
| `Utilization.GPU` | yes | RM | The graphics and compute engines, from the perfmon samples. The RM does not tell the graphics work from the compute work, so the two are one number here, as they are in the NVML field. |
| `Utilization.Memory` | yes | RM | The memory (frame buffer) engine, from the same samples. |
| `Utilization.Encoder` | yes | RM | The video encoder engine, from the same samples. |
| `Utilization.Decoder` | yes | RM | The video decoder engine, from the same samples. |
| `Memory-Usage` (used / total) | yes | RM | `NV2080_CTRL_CMD_FB_GET_INFO_V2`: the total size of the video memory, the free heap and what is used (the total less the free). |
| `FB Memory Usage` (per process) | no | — | The RM does not report the memory of a single process. The processes themselves are listed, with the engine each was busy on. |
| `Volatile Uncorr ECC Errors` | partly | RM | `NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS` and `NV2080_CTRL_CMD_ECC_GET_VOLATILE_COUNTS`. A card without ECC refuses the controls, and the value is then unavailable, reason `rm_not_supported`. |
| `Aggregate Uncorr ECC Errors` | partly | RM | The same controls, the counters the client sees. |
| `Retired Pages` | no | — | The offline pages of the frame buffer: no control of the open sources reports them to a user space client. |

## The clocks, the power and the temperature

| `nvidia-smi` field | `gpu-smi` | Source | Notes |
|---|---|---|---|
| `Clocks` (graphics, memory, video) | no | — | Unavailable, reason `no_control`: the open driver sources hold no control that reports a clock frequency of the GPU. |
| `Power Readings` (draw, limit) | no | — | Unavailable, reason `no_control`: same. The power of a card is measured by the board, not by the RM. |
| `Temperature GPU` | no | — | Unavailable, reason `no_control`: same. |

## The errors and the processes

| `nvidia-smi` field | `gpu-smi` | Source | Notes |
|---|---|---|---|
| `Xid Errors` | no | — | Unavailable, reason `os_not_reported`: the driver reports an Xid error in the system log; the OS layer keeps no counter of them that a program can read. |
| `Processes` (the table) | partly | RM | The processes the perfmon samples saw: the process id, the name the OS knows it by, the engine it was active on and how busy that engine was. The memory of a process is not reported (see above). |
| `Compute Processes` | partly | RM | The same: the processes on the graphics and compute engines. |

## What the machine output promises

The JSON output of `gpu-smi` has the schema `gpu-smi.v1`; the schema is
generated from the same field table as the output, so the two cannot drift
apart. The registered sample is `tests/fixtures/gpu-smi.json` and the
schema is `lib/libnvrm/schema/gpu-smi-v1.schema.json`.

Every value is an object:

```json
{"available": true, "value": 37, "source": "rm"}
{"available": false, "reason_id": "no_control",
 "reason": "the provider has no control that reports this value",
 "source": "rm"}
```

The reasons a consumer may see for a value of the monitor:

| `reason_id` | What it means |
|---|---|
| `no_sample` | The provider answered, but it has no sample of the value yet (the GPU has not sampled). |
| `no_control` | The provider has no control that reports the value. |
| `rm_not_supported` | The RM says the control is not supported on this GPU. |
| `rm_control_failed` | The RM refused the call. |
| `os_not_reported` | The OS layer does not report the value. |
| `os_call_failed` | The system call to the driver failed. |
| `backend_does_not_provide` | The provider has no monitor at all. |

## The RM controls the monitor sends

Every value of the NVIDIA provider comes from one of these controls, on the
subdevice of the GPU, through `NV_ESC_RM_CONTROL`:

| Control | What it answers |
|---|---|
| `NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2` (0x20802096) | The utilization of every engine, in hundredths of a percent, and the process that was active on it. |
| `NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE` (0x20802068) | The performance state of the GPU. |
| `NV2080_CTRL_CMD_FB_GET_INFO_V2` (0x20801303) | The video memory: the total size, the usable size and the free heap, in KiB. |
| `NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS` (0x20803400) | The ECC error counters the client sees. |
| `NV2080_CTRL_CMD_ECC_GET_VOLATILE_COUNTS` (0x20803401) | The ECC errors the GPU has not retired yet. |

The identity of the GPU (the UUID) comes from
`NV2080_CTRL_CMD_GPU_GET_GID_INFO`, which the device information of
`nvrm-info(8)` already asks for.

## What a test boot has to check

The proof on the card is the test boot of the native tools
(`tests/native-tools-testboot/`). It must show that:

1. `gpu-smi --json` prints one document that validates against
   `gpu-smi-v1.schema.json`, with one GPU and its UUID;
2. the utilization is a number between 0 and 100 when the GPU is busy, and
   the reason `no_sample` when it has not sampled yet;
3. the video memory is the size of the card (the total from
   `FB_GET_INFO_V2` is the total size of the frame buffer of that card, and
   the used memory grows when a workload allocates);
4. the performance state is the state the card is in;
5. the ECC values are available on a card with ECC and unavailable with the
   reason `rm_not_supported` on a card without;
6. the clocks, the power, the temperature and the Xid errors are unavailable
   with the reason `no_control` or `os_not_reported`, and never a number;
7. the processes are the processes of the card when a workload runs, and
   empty when it does not.
