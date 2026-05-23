# RTL DFX Vector Ops Design

## Overview

RTL-based Dynamic Function eXchange (DFX) demo on SmartSSD U2 FPGA. Three vector operation kernels (Add, Sub, Mult) are compiled into separate xclbins. The host dynamically swaps xclbins at runtime, reprogramming the reconfigurable partition without rebooting the system.

**Data size**: 256 int32 elements per vector (1 KB per buffer).
**Platform**: xilinx_u2_gen3x4_xdma_gc_2_202110_1 (SmartSSD U2).

## Architecture

```
Static Region (U2 Shell): PCIe, DDR, AXI Interconnect, Clocking
Reconfigurable Partition:  AXI Read Master → Read FIFO → OP → Write FIFO → Write Master
```

Only the operation element changes between xclbins. All infrastructure (AXI masters, FIFOs, control) is identical across kernels.

## Kernels

| Kernel | Operation | Input | Output |
|--------|-----------|-------|--------|
| krnl_vadd_rtl | C[i] = A[i] + B[i] | A[256], B[256] | C[256] |
| krnl_vsub_rtl | C[i] = A[i] - B[i] | A[256], B[256] | C[256] |
| krnl_vmult_rtl | C[i] = A[i] * B[i] | A[256], B[256] | C[256] |

Each kernel has the same interface:
- s_axi_control: AXI4-Lite (a, b, c, length_r registers)
- m_axi_gmem: AXI4-MM for DDR access
- ap_clk, ap_rst_n

## File Layout

```
rtl_kernels/rtl_dfx_ops/
├── src/
│   ├── host.cpp
│   ├── krnl_vadd/
│   │   ├── gen_xo.tcl, package_kernel.tcl
│   │   └── hdl/ (7 RTL files)
│   ├── krnl_vsub/    (same structure)
│   └── krnl_vmult/   (same structure)
├── Makefile
├── config.mk
└── utils.mk
```

## RTL Module Design

Each kernel reuses the same infrastructure from rtl_sum8:
- krnl_vadd_rtl_axi_read_master.sv — 1-channel AXI read
- krnl_vadd_rtl_axi_write_master.sv — AXI write
- krnl_vadd_rtl_counter.sv — transaction counter
- krnl_sum8_rtl_control_s_axi.v — register map

New per-operation file (the only difference):
- krnl_vadd_rtl_adder.sv → computes C = A + B
- krnl_vsub_rtl_subber.sv → computes C = A - B
- krnl_vmult_rtl_multer.sv → computes C = A * B

### Data Path
```
AXI Read Master → Read FIFO → [add/sub/mult] → Write FIFO → AXI Write Master
   (2 channels: A & B)                                    (1 channel: C)
```

The read master reads both A and B buffers sequentially (A[256] then B[256]), the compute unit processes element pairs, and the write master writes C[256].

## Host Flow

```
1. Generate A[256], B[256] random data
2. Compute golden results for Add, Sub, Mult
3. For each operation:
   a. Load xclbin (DFX reprogramming)
   b. Allocate buffers
   c. Copy A, B to device
   d. Run kernel
   e. Read C back
   f. Verify vs golden
   g. Report timing
4. Print timing summary: xclbin load time + kernel exec time per op
```

## XRT DFX Mechanism

On DFX platforms (like U2), loading a new xclbin triggers partial reconfiguration of the kernel region. XRT APIs:
- `device.load_xclbin(xclbin_path)` — programs the RP with new kernel logic
- Buffers must be reallocated after each xclbin load (previous allocations invalidated)
- The static region (PCIe, DDR, shell) remains operational during reconfiguration

## Verification

- sw_emu: Verify host logic and C-model
- hw_emu: Verify RTL correctness for each kernel
- hw: Run on SmartSSD with DFX swapping

## Timing Metrics

Per-operation: xclbin load time, kernel execution time, data transfer time.
