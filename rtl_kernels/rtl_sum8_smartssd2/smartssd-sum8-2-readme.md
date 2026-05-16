# SmartSSD RTL sum8 P2P 运行指南

## 1. 环境配置

```bash
source /home/likai/settings.sh
```

该脚本设置：
- Vitis/Vivado 2021.2 工具链
- XRT 运行时
- `PLATFORM_REPO_PATHS=/opt/xilinx/platforms`

SmartSSD 平台：

```bash
PLATFORM=/opt/xilinx/platforms/xilinx_u2_gen3x4_xdma_gc_2_202110_1/xilinx_u2_gen3x4_xdma_gc_2_202110_1.xpfm
```

SmartSSD 设备确认：

```bash
lspci | grep -i xilinx            # 应看到 0000:2a:00.0 (mgmt) 和 0000:2a:00.1 (user)
source /home/likai/settings.sh && sudo /opt/xilinx/xrt/bin/xbutil examine
```

## 2. 功能概述

rtl_sum8_smartssd2 在 rtl_sum8_smartssd 基础上增加了 **P2P (Peer-to-Peer)** 数据传输：数组 A 不通过主机内存，而是从 **NVMe SSD 直接 DMA 到 FPGA DDR**。

```
rtl_sum8_smartssd:   Host gen data ──host mem──▶ FPGA ──▶ Row Sum ──▶ Host
rtl_sum8_smartssd2:  Host gen data ──pwrite──▶ SSD ──pread (P2P DMA)──▶ FPGA ──▶ Row Sum ──▶ Host
```

核心区别：FPGA 通过 PCIe 直接从 NVMe SSD 读取数据，不经过主机内存。

## 3. 项目结构

```
rtl_sum8_smartssd2/
├── src/
│   ├── host.cpp                              # XRT Native API + P2P host code
│   └── krnl_sum8/
│       ├── gen_xo.tcl                         # XO 生成脚本
│       ├── package_kernel.tcl                 # Vivado IP 打包
│       ├── sum8_cmodel.cpp                    # sw_emu C-Model
│       └── hdl/
│           ├── krnl_sum8_rtl.v                # 顶层封装
│           ├── krnl_sum8_rtl_int.sv           # 核心集成模块
│           ├── krnl_sum8_rtl_row_adder.sv     # 行累加器 (8:1)
│           ├── krnl_sum8_rtl_control_s_axi.v  # AXI4-Lite 控制从端
│           ├── krnl_vadd_rtl_axi_read_master.sv
│           ├── krnl_vadd_rtl_axi_write_master.sv
│           └── krnl_vadd_rtl_counter.sv
├── Makefile
├── config.mk
└── utils.mk
```

## 4. kernel 类型

- **源文件**: `src/krnl_sum8/hdl/*.sv` `*.v` (SystemVerilog/Verilog)
- **编译方式**: Vivado 直接将 RTL 综合打包为 XO (无 HLS)
- **内核名**: `krnl_sum8_rtl`
- **数据量**: DATA_SIZE = 1024 (128 rows × 8 cols), OUT_SIZE = 128
- **Host API**: XRT Native API (`xrt::device`, `xrt::kernel`, `xrt::bo`)
- **P2P**: `xrt::bo::flags::p2p` + NVMe `pread`/`pwrite` with `O_DIRECT`

> **注意**: RTL kernel 与 rtl_sum8_smartssd 完全相同。P2P 对 kernel 透明 — kernel 始终通过 m_axi_gmem 读写 FPGA DDR，数据由谁写入（host memcpy 或 NVMe DMA）决定 P2P 与否。

## 5. FPGA P2P 数据通路

```
                          ┌────────────── FPGA ──────────────┐
                          │                                   │
NVMe SSD ──PCIe DMA──▶ P2P Buffer ──AXI──▶ Row Adder ──▶ Out Buffer ──XRT DMA──▶ Host
 (SSD)    (pread)    (FPGA DDR, in)        (8:1压缩)   (FPGA DDR, out)   (sync)
                          │                                   │
```

1. Host 生成 1024 个随机 int → 填写 P2P buffer (FPGA DDR, in)
2. `pwrite`: P2P buffer → NVMe SSD (将数据写入 SSD)
3. `pread`: NVMe SSD → P2P buffer (SSD 通过 PCIe DMA 直接将数据写入 FPGA DDR)
4. kernel 执行：P2P buffer (in) → AXI 读主端 → 读FIFO → Row Adder → 写FIFO → AXI 写主端 → Out buffer
5. `bo_out.sync(FROM_DEVICE)`: FPGA DDR → Host 内存
6. 验证 128 个行累加结果

## 6. 构建 (hw 模式)

```bash
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd2

# 方式一: 使用 Makefile (推荐)
make all TARGET=hw PLATFORM=$PLATFORM

# 方式二: 手动分布构建
# Step 1: Vivado 综合 RTL → XO
vivado -mode batch -source src/krnl_sum8/gen_xo.tcl \
    -tclargs _x.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xo \
    hw \
    /opt/xilinx/platforms/xilinx_u2_gen3x4_xdma_gc_2_202110_1/xilinx_u2_gen3x4_xdma_gc_2_202110_1.xpfm \
    xilinx_u2_gen3x4_xdma_gc_2_202110_1

# Step 2: v++ Link (综合+布局布线, ~40 分钟)
v++ -t hw --platform $PLATFORM --save-temps -g -l \
    --temp_dir _x.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1 \
    -o build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.link.xclbin \
    _x.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xo

# Step 3: v++ Package
v++ -p build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.link.xclbin \
    -t hw --platform $PLATFORM \
    --package.out_dir package.hw \
    -o build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin

# Step 4: 编译 host
g++ -o rtl_sum8 src/host.cpp \
    -I$XILINX_XRT/include -L$XILINX_XRT/lib \
    -lxrt_coreutil -luuid -lrt -lstdc++ \
    -Wall -O0 -g -std=c++1y
```

> **注意**: Host 使用 XRT Native API，链接 `-lxrt_coreutil -luuid`，不需要 OpenCL。

## 7. 运行

```bash
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd2
source /home/likai/settings.sh
sudo -E env LD_LIBRARY_PATH=$XILINX_XRT/lib:$LD_LIBRARY_PATH XILINX_XRT=$XILINX_XRT \
    ./rtl_sum8 build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin /dev/nvme0n1
```

> **注意**: `/dev/xfpga/` 和 `/dev/nvme0n1` 需要 root 权限，使用 `sudo -E` 保留环境变量。

## 8. 构建与运行 (hw_emu 仿真模式)

hw_emu 下无 NVMe SSD，自动回退为常规 XRT buffer sync：

```bash
make all TARGET=hw_emu PLATFORM=$PLATFORM
make run TARGET=hw_emu PLATFORM=$PLATFORM
```

## 9. 性能分析 (hw on SmartSSD)

以下为 1024 int32 输入 (4 KB)、128 int32 输出 (512 B) 在 SmartSSD 硬件上的实测耗时：

| Stage | 操作 | 耗时 (ms) | 说明 |
|-------|------|-----------|------|
| 1 | 数据生成 + Golden Model | 0.076 | CPU 生成 1024 随机数 + 128 行累加 |
| 2 | 设备加载 xclbin | 200.062 | `xrt::device` 打开 + FPGA 编程 |
| 3 | Buffer 分配 | 25.127 | P2P buffer + output buffer 分配映射 |
| 4 | NVMe open | 0.022 | `open(/dev/nvme0n1, O_RDWR \| O_DIRECT)` |
| 5 | **pwrite** (FPGA→SSD) | **0.572** | 4 KB P2P 写入 SSD |
| 6 | **pread** (SSD→FPGA) | **0.438** | 4 KB P2P 从 SSD 读取到 FPGA DDR |
| 7 | **Kernel 执行** | **0.666** | 1024 元素 → 128 行累加 (8:1) |
| 8 | bo_out sync | 17.523 | FPGA DDR → Host 内存 (512 B) |
| - | 验证 + 打印 | 0.072 | 结果比对 + 输出 |
| **Total** | | **244.702** | 端到端耗时 |

**关键观察**:
- P2P pread (SSD→FPGA) 仅 0.44 ms，pwrite (FPGA→SSD) 0.57 ms，带宽远超 kernel 处理能力
- Kernel 执行 0.67 ms 是计算瓶颈
- xclbin 加载 (200 ms) 是一次性开销，可分摊到持续数据流

## 10. 与 rtl_sum8_smartssd 的对比

| 特性 | rtl_sum8_smartssd | rtl_sum8_smartssd2 |
|------|-------------------|-------------------|
| Host API | OpenCL | XRT Native |
| 数据来源 | Host 内存 | NVMe SSD (P2P) |
| P2P 支持 | 无 | `xrt::bo::flags::p2p` |
| NVMe 访问 | - | `pread`/`pwrite` with `O_DIRECT` |
| RTL kernel | 相同 | 相同 (100% 复用) |
| 仿真流程 | sw_emu / hw_emu / hw | sw_emu / hw_emu / hw |

## 11. 验证结果

程序自动验证：
1. 生成 1024 个随机 int32 数据 A[128][8]
2. CPU 逐行累加计算 128 个参考值
3. 将数据通过 P2P 写入 SSD
4. 通过 P2P 从 SSD 读回 FPGA DDR
5. FPGA 硬件计算 128 个行累加结果
6. 打印前 10 行明细 (每个元素 + 累加和) + 各阶段耗时
7. 逐行比对 128 个结果，全部匹配输出 `TEST PASSED`

输出示例：

```
[Stage 1] Data generation + golden model: 0.075707 ms
[Stage 2] Device open + xclbin load + kernel get: 200.062 ms
[Stage 3] Buffer alloc + map + memcpy: 25.1273 ms
[Stage 4] NVMe open (/dev/nvme0n1): 0.022411 ms
[Stage 5] pwrite (P2P buf → SSD, 4096 bytes): 0.571802 ms
[Stage 6] pread (SSD → FPGA P2P, 4096 bytes): 0.437621 ms
[Stage 7] Kernel execution: 0.666461 ms
[Stage 8] bo_out sync (device → host): 17.5227 ms

First 10 row sums:
Row 0: 1804289383 + 846930886 + ... = -2085719921 (expected -2085719921)
Row 1: 596516649 + 1189641421 + ... = 1470216305 (expected 1470216305)
...

========== Timing Summary ==========
  Verification + print: 0.072393 ms
  Total elapsed:        244.702 ms
=====================================

TEST PASSED
```

## 12. P2P 关键 API 解读

```cpp
#include "experimental/xrt_bo.h"
#include "experimental/xrt_device.h"
#include "experimental/xrt_kernel.h"

// 1. 打开设备，加载 xclbin
auto device = xrt::device(0);
auto uuid = device.load_xclbin(binaryFile);
auto krnl = xrt::kernel(device, uuid, "krnl_sum8_rtl");

// 2. 分配 P2P buffer (FPGA DDR 可被 NVMe DMA 直接访问)
auto bo_in = xrt::bo(device, size, xrt::bo::flags::p2p, krnl.group_id(0));

// 3. Map 到 host 虚拟地址
auto bo_in_map = bo_in.map<int*>();

// 4. 打开 NVMe 设备 (必须 O_DIRECT)
int fd = open("/dev/nvme0n1", O_RDWR | O_DIRECT);

// 5. P2P 写入: FPGA DDR → NVMe SSD
pwrite(fd, (void*)bo_in_map, size, 0);

// 6. P2P 读取: NVMe SSD → FPGA DDR (DMA 直传，不经过 host 内存)
pread(fd, (void*)bo_in_map, size, 0);

// 7. 执行 kernel: P2P buffer → Row Adder → output buffer
auto run = krnl(bo_in, bo_out, length);
run.wait();

// 8. 读回结果
bo_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
```

## 13. 命令速查

```bash
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd2
source /home/likai/settings.sh

# hw_emu 仿真 (推荐先跑，验证 RTL + host 正确性)
make all TARGET=hw_emu PLATFORM=$PLATFORM
make run TARGET=hw_emu PLATFORM=$PLATFORM

# hw 构建并运行 (~40 分钟构建)
make all TARGET=hw PLATFORM=$PLATFORM
sudo -E env LD_LIBRARY_PATH=$XILINX_XRT/lib:$LD_LIBRARY_PATH XILINX_XRT=$XILINX_XRT \
    ./rtl_sum8 build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin /dev/nvme0n1

# 清理
make cleanall TARGET=hw PLATFORM=$PLATFORM
```

## 14. 设备权限

`/dev/xfpga/` 和 `/dev/nvme0n1` 设备文件属主为 root，需要 `sudo -E`。或配置 udev 规则放宽权限。
