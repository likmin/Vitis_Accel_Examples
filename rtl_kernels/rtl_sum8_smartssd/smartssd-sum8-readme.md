# SmartSSD RTL sum8 运行指南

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
source /home/likai/settings.sh && sudo /opt/xilinx/xrt/bin/xbutil examine  # 查看设备详情
```

## 2. rtl_sum8 (RTL Kernel)

### 2.1 功能概述

对二维数组 A[128][8]（1024 个 int32）进行逐行求和，每 8 个输入元素累加产生 1 个输出，共计 128 个行累加结果 A_Sum[128]。

```
输入: A[128][8]  ──▶  Row Adder (8:1)  ──▶  输出: A_Sum[128]
```

### 2.2 kernel 类型

- **源文件**: `src/krnl_sum8/hdl/*.sv` `*.v` (SystemVerilog/Verilog)
- **编译方式**: Vivado 直接将 RTL 综合打包为 XO (无 HLS)
- **内核名**: `krnl_sum8_rtl`
- **数据量**: DATA_SIZE = 1024 (128 rows × 8 cols), OUT_SIZE = 128
- **模块结构**:
  - `krnl_sum8_rtl.v` — 顶层封装
  - `krnl_sum8_rtl_int.sv` — 核心集成模块 (读主端 → 读FIFO → 行累加器 → 写FIFO → 写主端)
  - `krnl_sum8_rtl_row_adder.sv` — 行累加器 (计数器驱动的 8:1 累加)
  - `krnl_sum8_rtl_control_s_axi.v` — AXI4-Lite 控制从端 (寄存器映射)
  - `krnl_vadd_rtl_axi_read_master.sv` — AXI4 读主端 (多通道)
  - `krnl_vadd_rtl_axi_write_master.sv` — AXI4 写主端
  - `krnl_vadd_rtl_counter.sv` — 计数器工具模块
  - `sum8_cmodel.cpp` — C-Model (用于 sw_emu 仿真)

### 2.3 FPGA 数据通路

```
DDR ──AXI4 MM──▶  Read Master ──▶  Read FIFO ──▶  Row Adder ──▶  Write FIFO ──▶  Write Master ──AXI4 MM──▶ DDR
                     (rd)            (FWFT)       (8:1压缩)       (FWFT)            (wr)
```

- **Read Master**: 单通道模式 (`C_NUM_CHANNELS=1`)，从 DDR 读取 1024 个 int32
- **Read FIFO**: XPM FWFT FIFO，深度 LP_AXI_BURST_LEN × 4，平滑读 burst 到流式传输
- **Row Adder**: 每 8 个输入累加产生 1 个输出，8:1 数据压缩
- **Write FIFO**: XPM FWFT FIFO，缓冲行累加结果
- **Write Master**: 将 128 个行累加结果写回 DDR

### 2.4 构建 (hw 模式)

```bash
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd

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

# Step 4: 编译 host (Makefile 自动完成)
g++ -o rtl_sum8 src/host.cpp ../../common/includes/xcl2/xcl2.cpp \
    -I../../common/includes/xcl2 -I$XILINX_XRT/include \
    -L$XILINX_XRT/lib -lOpenCL -pthread -lrt -lstdc++ \
    -Wall -O0 -g -std=c++1y
```

> **注意**: 链接时必须用 `-pthread` (不是 `-lpthread`)，否则 XRT 库的 `std::thread` 会受限。

### 2.5 运行

```bash
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd
source /home/likai/settings.sh
sudo -E env LD_LIBRARY_PATH=$XILINX_XRT/lib:$LD_LIBRARY_PATH \
    ./rtl_sum8 build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin
```

> **注意**: `/dev/xfpga/` 设备文件属主为 root，需要 `sudo -E` 保留环境变量。

### 2.6 构建与运行 (hw_emu 仿真模式)

```bash
# 构建
make all TARGET=hw_emu PLATFORM=$PLATFORM

# 运行仿真 (不需要 sudo)
XCL_EMULATION_MODE=hw_emu ./rtl_sum8 build_dir.hw_emu.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin

# 或
make run TARGET=hw_emu PLATFORM=$PLATFORM
```

hw_emu 不需要 sudo (不访问物理设备)。

### 2.7 构建与运行 (sw_emu 仿真模式)

sw_emu 使用 C-Model (`sum8_cmodel.cpp`) 模拟 RTL 行为，编译快速，适合验证 host 代码逻辑：

```bash
make all TARGET=sw_emu PLATFORM=$PLATFORM
XCL_EMULATION_MODE=sw_emu ./rtl_sum8 build_dir.sw_emu.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin
```

### 2.8 RTL XO 打包详解

`gen_xo.tcl` 调用 `package_xo` 完成以下工作：

| 步骤 | 说明 |
|------|------|
| `create_project` | 创建临时 Vivado 工程 |
| `add_files *.v *.sv` | 添加所有 RTL 源文件 |
| `ipx::package_project` | 打包为 IP |
| `set_property sdx_kernel true` | 标记为 Vitis kernel |
| `set_property sdx_kernel_type rtl` | 指定 kernel 类型为 RTL |
| 配置 AXI 寄存器 | CTRL, GIER, IER, ISR, a[63:0], c[63:0], length_r |
| `ipx::save_core` | 保存 IP 定义 |
| `package_xo -xo_path` | 生成最终 .xo 文件 |

同时通过 `-kernel_files sum8_cmodel.cpp` 支持 sw_emu (用 C-Model 模拟 RTL 行为)。

### 2.9 验证结果

程序自动验证：
1. 生成 1024 个随机 int32 数据 A[128][8]
2. CPU 逐行累加计算 128 个参考值
3. FPGA 硬件计算 128 个行累加结果
4. 打印前 10 行明细 (每个元素 + 累加和)
5. 逐行比对 128 个结果，全部匹配输出 `TEST PASSED`

输出示例：

```
Device[0]: program successful!

First 10 row sums:
Row 0: 1804289383 + 846930886 + 1681692777 + 1714636915 + 1957747793 + 424238335 + 719885386 + 1649760492 = -2085719921 (expected -2085719921)
Row 1: 596516649 + 1189641421 + 1025202362 + 1350490027 + 783368690 + 1102520059 + 2044897763 + 1967513926 = 1470216305 (expected 1470216305)
...

TEST PASSED
```

## 3. 命令速查

```bash
# === rtl_sum8 (RTL) ===
cd /home/likai/Vitis_Accel_Examples/rtl_kernels/rtl_sum8_smartssd
source /home/likai/settings.sh

# hw_emu 仿真 (推荐先跑，验证 RTL 正确性)
make all TARGET=hw_emu PLATFORM=$PLATFORM
make run TARGET=hw_emu PLATFORM=$PLATFORM

# hw 构建并运行 (~40 分钟构建)
make all TARGET=hw PLATFORM=$PLATFORM
sudo -E env LD_LIBRARY_PATH=$XILINX_XRT/lib:$LD_LIBRARY_PATH \
    ./rtl_sum8 build_dir.hw.xilinx_u2_gen3x4_xdma_gc_2_202110_1/sum8.xclbin

# 清理
make clean TARGET=hw PLATFORM=$PLATFORM
make cleanall TARGET=hw PLATFORM=$PLATFORM
```

## 4. 设备权限

`/dev/xfpga/` 设备文件属主为 root，需要 `sudo -E`。或配置 udev 规则放宽权限。
