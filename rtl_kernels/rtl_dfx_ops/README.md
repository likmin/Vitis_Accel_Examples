# rtl_dfx_ops — Combined Xclbin Vector Ops on SmartSSD U2

Three swappable RTL vector kernels (add, subtract, multiply) compiled into a
single combined xclbin. One FPGA load enables all three operations with
sub-millisecond switching.

## Environment

| Component | Version / Path |
|-----------|---------------|
| Vitis / Vivado | 2021.2 |
| XRT | 2.12.427 |
| Platform | xilinx_u2_gen3x4_xdma_gc_2_202110_1 |
| Target device | Alveo U2 (SmartSSD) |
| OS | Ubuntu 20.04 |
| Shell | bash |

Tools are configured via `~/settings.sh`:

```bash
source /home/likai/settings.sh
```

This sets `XILINX_XRT`, `XILINX_VIVADO`, `PATH`, `LD_LIBRARY_PATH`, and
`PYTHONPATH`. All subsequent steps depend on it.

## Architecture

```
┌─────────────────────────────────────────────────────┐
│  Combined Xclbin (18 MB)                            │
│                                                     │
│  ┌─────────┐  ┌─────────┐  ┌─────────┐             │
│  │ vadd RT  │  │ vsub RT  │  │ vmult RT │            │
│  │ a+b → c  │  │ a-b → c  │  │ a*b → c  │            │
│  └────┬─────┘  └────┬─────┘  └────┬─────┘            │
│       │              │              │                │
│  ┌────┴──────────────┴──────────────┴────┐           │
│  │         Shared Static Shell            │           │
│  │   (XDMA, DDR, AXI interconnect)        │           │
│  └────────────────────────────────────────┘           │
└─────────────────────────────────────────────────────┘
```

Each kernel pipeline: AXI Read Master (2-channel) → FWFT FIFOs → Compute →
FWFT FIFO → AXI Write Master. All three share one static shell — no
reconfiguration between operations.

## File Layout

```
rtl_dfx_ops/
├── Makefile              # Single v++ -l links all 3 XOs
├── config.mk             # XO generation rules (Vivado)
├── utils.mk              # Platform checks, device mapping
├── pr_dfx.cfg            # Connectivity: kernel instantiation
├── src/
│   └── host.cpp          # XRT Native host: load once, run all 3
├── src/krnl_vadd/        # Vector Add RTL kernel (7 HDL + cmodel + TCL)
├── src/krnl_vsub/        # Vector Sub RTL kernel (7 HDL + cmodel + TCL)
└── src/krnl_vmult/       # Vector Mult RTL kernel (7 HDL + cmodel + TCL)
```

## Build Targets

Three build targets are supported:

| TARGET | Description | Build time |
|--------|-------------|------------|
| `sw_emu` | Software emulation (C model) | ~1 min |
| `hw_emu` | Hardware emulation (RTL sim) | ~5 min |
| `hw` | Hardware (Vivado synth + P&R) | ~1 hour |

All commands use `PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1`.

### Software Emulation

Software emulation runs the C-model against the host code. Fastest way to
check host-kernel integration logic.

```bash
source /home/likai/settings.sh
make TARGET=sw_emu PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

### Hardware Emulation

Hardware emulation runs RTL simulation with Vivado. Tests the actual hardware
design before synthesis.

```bash
source /home/likai/settings.sh
make TARGET=hw_emu PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

### Hardware Build

Full Vivado synthesis + place-and-route. Produces the final xclbin for the
SmartSSD U2 FPGA.

```bash
source /home/likai/settings.sh
make TARGET=hw PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

The output xclbin lands at:
```
build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/binary_container_1.xclbin
```

### Build Individual Steps

```bash
make host   TARGET=hw PLATFORM=...   # Compile host executable only
make build  TARGET=hw PLATFORM=...   # Build xclbin only (no host, no emconfig)
make xclbin TARGET=hw PLATFORM=...   # Alias for build
```

## Running

### Hardware Emulation

```bash
source /home/likai/settings.sh
make run TARGET=hw_emu PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

This copies `emconfig.json` to the working directory, sets
`XCL_EMULATION_MODE=hw_emu`, and launches the simulator. Expect ~20 seconds
for simulation, mostly in xclbin load.

### Software Emulation

```bash
source /home/likai/settings.sh
make run TARGET=sw_emu PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

### Hardware (SmartSSD U2)

The FPGA device requires root permissions. Use `sudo` with the environment
preserved:

```bash
source /home/likai/settings.sh
sudo -E LD_LIBRARY_PATH=$LD_LIBRARY_PATH ./rtl_dfx_ops \
  build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/binary_container_1.xclbin
```

Or use the Makefile target (only works if `sudo` preserves XRT libraries —
you may need to configure `secure_path` or run `make` under `sudo -E`):

```bash
sudo -E LD_LIBRARY_PATH=$LD_LIBRARY_PATH make run \
  TARGET=hw PLATFORM=xilinx_u2_gen3x4_xdma_gc_2_202110_1
```

## Expected Output

```
[Stage 1] Data generation + golden: 0.065 ms
[Stage 2] Device open: 182.351 ms

--- Loading combined xclbin ---
  ./build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/binary_container_1.xclbin
  Xclbin load: 6171.69 ms

--- Vector Add (krnl_vadd_rtl) ---
  kernel setup: 1.611 ms
  kernel exec:  2.101 ms
  Result: PASSED

--- Vector Sub (krnl_vsub_rtl) ---
  kernel setup: 0.576 ms
  kernel exec:  0.534 ms
  Result: PASSED

--- Vector Mult (krnl_vmult_rtl) ---
  kernel setup: 0.565 ms
  kernel exec:  0.690 ms
  Result: PASSED

========== Timing Summary ==========
  Single xclbin load: 6171.6889 ms
  Vector Add:
    kernel setup: 1.6113 ms
    kernel exec:  2.1012 ms
  Vector Sub:
    kernel setup: 0.5756 ms
    kernel exec:  0.5345 ms
  Vector Mult:
    kernel setup: 0.5652 ms
    kernel exec:  0.6896 ms
  Overall elapsed: 6520.4917 ms

TEST PASSED
```

## Performance (SmartSSD U2, 256 int32 elements)

| Metric | Value |
|--------|-------|
| Xclbin load (one-time) | 6172 ms |
| Kernel switch (setup) | <2 ms |
| Vector Add exec | 2.1 ms |
| Vector Sub exec | 0.5 ms |
| Vector Mult exec | 0.7 ms |
| Total (load + 3 ops) | ~6.5 s |

### vs. Previous Approach

Previous approach loaded 3 separate xclbins, each with its own static shell
copy (~18 MB each, ~6 s each), totaling ~18 s just for loading. The combined
xclbin shares one static shell across all 3 kernels, cutting total load time
to ~6 s — a 3× improvement.

## Cleaning

```bash
make clean    TARGET=hw     PLATFORM=...   # Remove host + emulation artifacts
make cleanall TARGET=hw     PLATFORM=...   # Remove build directories too
```
