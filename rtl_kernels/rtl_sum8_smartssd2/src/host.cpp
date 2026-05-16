#include "experimental/xrt_bo.h"
#include "experimental/xrt_device.h"
#include "experimental/xrt_kernel.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <unistd.h>
#include <vector>

#define NUM_ROWS 128
#define ROW_SIZE 8
#define DATA_SIZE (NUM_ROWS * ROW_SIZE)
#define OUT_SIZE  NUM_ROWS

using Clock = std::chrono::high_resolution_clock;
using TimePoint = std::chrono::time_point<Clock>;

static TimePoint now() { return Clock::now(); }
static double elapsed_ms(TimePoint t0, TimePoint t1) {
    return std::chrono::duration<double, std::milli>(t0 - t1).count();
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: " << argv[0] << " <XCLBIN File> [nvme_path]" << std::endl;
        return EXIT_FAILURE;
    }

    std::string binaryFile = argv[1];
    size_t vector_size_bytes = sizeof(int) * DATA_SIZE;
    size_t out_size_bytes = sizeof(int) * OUT_SIZE;

    auto t_total_start = now();

    // ---- Stage 1: Generate test data & golden model ----
    auto t1 = now();
    std::vector<int> source_in(DATA_SIZE);
    std::vector<int> source_sw_results(OUT_SIZE);

    std::generate(source_in.begin(), source_in.end(), std::rand);
    for (int i = 0; i < NUM_ROWS; i++) {
        int sum = 0;
        for (int j = 0; j < ROW_SIZE; j++)
            sum += source_in[i * ROW_SIZE + j];
        source_sw_results[i] = sum;
    }
    auto t2 = now();
    std::cout << "[Stage 1] Data generation + golden model: "
              << elapsed_ms(t2, t1) << " ms" << std::endl;

    // ---- Stage 2: Open device, load xclbin, get kernel ----
    auto device = xrt::device(0);
    auto uuid = device.load_xclbin(binaryFile);
    auto krnl = xrt::kernel(device, uuid, "krnl_sum8_rtl");
    auto t3 = now();
    std::cout << "[Stage 2] Device open + xclbin load + kernel get: "
              << elapsed_ms(t3, t2) << " ms" << std::endl;

    // ---- Stage 3: Allocate buffers, map, copy data ----
    auto bo_in = xrt::bo(device, vector_size_bytes, xrt::bo::flags::p2p, krnl.group_id(0));
    auto bo_out = xrt::bo(device, out_size_bytes, krnl.group_id(0));

    auto bo_in_map = bo_in.map<int*>();
    auto bo_out_map = bo_out.map<int*>();
    std::fill(bo_out_map, bo_out_map + OUT_SIZE, 0);
    std::memcpy(bo_in_map, source_in.data(), vector_size_bytes);
    auto t4 = now();
    std::cout << "[Stage 3] Buffer alloc + map + memcpy: "
              << elapsed_ms(t4, t3) << " ms" << std::endl;

    bool is_emulation = (getenv("XCL_EMULATION_MODE") != nullptr);

    if (is_emulation) {
        // ---- Emulation: regular XRT DMA ----
        std::cout << "Running in emulation mode - using regular buffer sync" << std::endl;

        auto te1 = now();
        bo_in.sync(XCL_BO_SYNC_BO_TO_DEVICE);
        auto te2 = now();
        std::cout << "[Stage 4a] bo_in sync (host → device): "
                  << elapsed_ms(te2, te1) << " ms" << std::endl;

        int length = OUT_SIZE;
        auto run = krnl(bo_in, bo_out, length);
        run.wait();
        auto te3 = now();
        std::cout << "[Stage 5a] Kernel execution: "
                  << elapsed_ms(te3, te2) << " ms" << std::endl;

        bo_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        auto te4 = now();
        std::cout << "[Stage 6a] bo_out sync (device → host): "
                  << elapsed_ms(te4, te3) << " ms" << std::endl;
    } else {
        // ---- Hardware: P2P via NVMe SSD ----
        std::string nvme_path = (argc >= 3) ? argv[2] : "/dev/nvme0n1";

        // Stage 4: Open NVMe
        auto th1 = now();
        int nvmeFd = open(nvme_path.c_str(), O_RDWR | O_DIRECT);
        if (nvmeFd < 0) {
            std::cerr << "ERROR: open " << nvme_path << " failed: "
                      << strerror(errno) << std::endl;
            return EXIT_FAILURE;
        }
        auto th2 = now();
        std::cout << "[Stage 4] NVMe open (" << nvme_path << "): "
                  << elapsed_ms(th2, th1) << " ms" << std::endl;

        // Stage 5: pwrite (host → SSD)
        ssize_t ret = pwrite(nvmeFd, (void*)bo_in_map, vector_size_bytes, 0);
        if (ret < 0) {
            std::cerr << "ERROR: pwrite failed: " << strerror(errno) << std::endl;
            close(nvmeFd);
            return EXIT_FAILURE;
        }
        auto th3 = now();
        std::cout << "[Stage 5] pwrite (P2P buf → SSD, "
                  << ret << " bytes): " << elapsed_ms(th3, th2) << " ms" << std::endl;

        // Stage 6: pread (SSD → FPGA P2P buffer via NVMe DMA)
        ret = pread(nvmeFd, (void*)bo_in_map, vector_size_bytes, 0);
        if (ret < 0) {
            std::cerr << "ERROR: pread failed: " << strerror(errno) << std::endl;
            close(nvmeFd);
            return EXIT_FAILURE;
        }
        auto th4 = now();
        std::cout << "[Stage 6] pread (SSD → FPGA P2P, "
                  << ret << " bytes): " << elapsed_ms(th4, th3) << " ms" << std::endl;
        close(nvmeFd);

        // Stage 7: Kernel execution
        int length = OUT_SIZE;
        auto run = krnl(bo_in, bo_out, length);
        run.wait();
        auto th5 = now();
        std::cout << "[Stage 7] Kernel execution: "
                  << elapsed_ms(th5, th4) << " ms" << std::endl;

        // Stage 8: bo_out sync (device → host)
        bo_out.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        auto th6 = now();
        std::cout << "[Stage 8] bo_out sync (device → host): "
                  << elapsed_ms(th6, th5) << " ms" << std::endl;
    }

    // ---- Verification ----
    auto tv1 = now();

    std::cout << "\nFirst 10 row sums:" << std::endl;
    for (int i = 0; i < 10; i++) {
        std::cout << "Row " << i << ": ";
        for (int j = 0; j < ROW_SIZE; j++)
            std::cout << source_in[i * ROW_SIZE + j] << (j < ROW_SIZE - 1 ? " + " : "");
        std::cout << " = " << bo_out_map[i]
                  << " (expected " << source_sw_results[i] << ")" << std::endl;
    }

    bool match = true;
    for (int i = 0; i < OUT_SIZE; i++) {
        if (bo_out_map[i] != source_sw_results[i]) {
            std::cout << "Error: Result mismatch" << std::endl;
            std::cout << "i = " << i << " CPU result = " << source_sw_results[i]
                      << " Device result = " << bo_out_map[i] << std::endl;
            match = false;
            break;
        }
    }

    auto tv2 = now();
    auto t_total_end = now();

    std::cout << "\n========== Timing Summary ==========" << std::endl;
    std::cout << "  Verification + print: " << elapsed_ms(tv2, tv1) << " ms" << std::endl;
    std::cout << "  Total elapsed:        " << elapsed_ms(t_total_end, t_total_start) << " ms" << std::endl;
    std::cout << "=====================================" << std::endl;
    std::cout << "\nTEST " << (match ? "PASSED" : "FAILED") << std::endl;
    return (match ? EXIT_SUCCESS : EXIT_FAILURE);
}
