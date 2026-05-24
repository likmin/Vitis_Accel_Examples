#include "experimental/xrt_bo.h"
#include "experimental/xrt_device.h"
#include "experimental/xrt_kernel.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <vector>

#define DATA_SIZE 256

using Clock = std::chrono::high_resolution_clock;
using TimePoint = std::chrono::time_point<Clock>;

static TimePoint now() { return Clock::now(); }
static double elapsed_ms(TimePoint t0, TimePoint t1) {
    return std::chrono::duration<double, std::milli>(t0 - t1).count();
}

struct OpInfo {
    const char* name;
    const char* kernel_name;
};

static const OpInfo ops[] = {
    {"Vector Add",  "krnl_vadd_rtl"},
    {"Vector Sub",  "krnl_vsub_rtl"},
    {"Vector Mult", "krnl_vmult_rtl"},
};

static void compute_golden(const std::vector<int>& A, const std::vector<int>& B,
                           std::vector<int>& gold_add,
                           std::vector<int>& gold_sub,
                           std::vector<int>& gold_mult) {
    for (int i = 0; i < DATA_SIZE; i++) {
        gold_add[i]  = A[i] + B[i];
        gold_sub[i]  = A[i] - B[i];
        gold_mult[i] = A[i] * B[i];
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: " << argv[0]
                  << " <combined_xclbin>" << std::endl;
        std::cout << "\nThis host loads one combined xclbin containing all 3 RTL\n"
                  << "kernels (vadd/vsub/vmult). All kernels share a single static\n"
                  << "shell, so loading one xclbin enables all operations without\n"
                  << "additional reconfiguration." << std::endl;
        return EXIT_FAILURE;
    }

    std::string xclbin_path = argv[1];
    auto t_total_start = now();

    // Stage 1: Generate test data
    auto t1 = now();
    std::vector<int> A(DATA_SIZE), B(DATA_SIZE);
    std::vector<int> C(DATA_SIZE);
    std::vector<int> gold_add(DATA_SIZE), gold_sub(DATA_SIZE), gold_mult(DATA_SIZE);

    std::generate(A.begin(), A.end(), std::rand);
    std::generate(B.begin(), B.end(), std::rand);
    compute_golden(A, B, gold_add, gold_sub, gold_mult);
    auto t2 = now();
    std::cout << "[Stage 1] Data generation + golden: "
              << elapsed_ms(t2, t1) << " ms" << std::endl;

    // Stage 2: Open device
    auto device = xrt::device(0);
    auto t3 = now();
    std::cout << "[Stage 2] Device open: "
              << elapsed_ms(t3, t2) << " ms" << std::endl;

    // Stage 3: Load combined xclbin (static shell + all 3 kernels)
    std::cout << "\n--- Loading combined xclbin ---\n  " << xclbin_path << std::endl;
    auto t_load0 = now();
    auto uuid = device.load_xclbin(xclbin_path);
    auto t_load1 = now();
    double xclbin_load_ms = elapsed_ms(t_load1, t_load0);
    std::cout << "  Xclbin load: " << xclbin_load_ms << " ms" << std::endl;

    // Stage 4: Run each kernel, verify results
    std::vector<int>* goldens[] = {&gold_add, &gold_sub, &gold_mult};
    double kernel_setup_ms[3], exec_times[3];
    bool all_pass = true;

    for (int op = 0; op < 3; op++) {
        std::cout << "\n--- " << ops[op].name << " (" << ops[op].kernel_name << ") ---"
                  << std::endl;

        auto tk0 = now();
        auto krnl = xrt::kernel(device, uuid, ops[op].kernel_name);
        auto tk1 = now();
        kernel_setup_ms[op] = elapsed_ms(tk1, tk0);

        size_t size_bytes = sizeof(int) * DATA_SIZE;
        auto bo_a = xrt::bo(device, size_bytes, krnl.group_id(0));
        auto bo_b = xrt::bo(device, size_bytes, krnl.group_id(1));
        auto bo_c = xrt::bo(device, size_bytes, krnl.group_id(2));

        auto a_map = bo_a.map<int*>();
        auto b_map = bo_b.map<int*>();
        auto c_map = bo_c.map<int*>();

        std::memcpy(a_map, A.data(), size_bytes);
        std::memcpy(b_map, B.data(), size_bytes);
        std::fill(c_map, c_map + DATA_SIZE, 0);

        bo_a.sync(XCL_BO_SYNC_BO_TO_DEVICE);
        bo_b.sync(XCL_BO_SYNC_BO_TO_DEVICE);

        auto tex0 = now();
        auto run = krnl(bo_a, bo_b, bo_c, DATA_SIZE);
        run.wait();
        auto tex1 = now();
        exec_times[op] = elapsed_ms(tex1, tex0);

        bo_c.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
        std::memcpy(C.data(), c_map, size_bytes);

        std::cout << "  kernel setup: " << kernel_setup_ms[op] << " ms" << std::endl;
        std::cout << "  kernel exec:  " << exec_times[op] << " ms" << std::endl;

        // Verify
        bool match = true;
        for (int i = 0; i < DATA_SIZE; i++) {
            if (C[i] != (*goldens[op])[i]) {
                std::cout << "  MISMATCH at [" << i << "]: got " << C[i]
                          << " expected " << (*goldens[op])[i] << std::endl;
                match = false;
                break;
            }
        }
        std::cout << "  Result: " << (match ? "PASSED" : "FAILED") << std::endl;
        if (!match) all_pass = false;
    }

    // Timing Summary
    auto t_total_end = now();
    std::cout << "\n========== Timing Summary ==========" << std::endl;
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "  Single xclbin load: " << xclbin_load_ms << " ms" << std::endl;
    for (int op = 0; op < 3; op++) {
        std::cout << "  " << ops[op].name << ":" << std::endl;
        std::cout << "    kernel setup: " << kernel_setup_ms[op] << " ms" << std::endl;
        std::cout << "    kernel exec:  " << exec_times[op] << " ms" << std::endl;
    }
    std::cout << "  Overall elapsed: "
              << elapsed_ms(t_total_end, t_total_start) << " ms" << std::endl;

    // Comparison with old approach (3 separate xclbins)
    std::cout << "\n--- Comparison with old 3-xclbin approach ---" << std::endl;
    std::cout << "  Old: 3 xclbin loads at ~6s each = ~18s total loading" << std::endl;
    std::cout << "  New: 1 combined xclbin load = ~"
              << (xclbin_load_ms / 1000.0) << "s total loading" << std::endl;
    std::cout << "==========================================" << std::endl;

    std::cout << "\nTEST " << (all_pass ? "PASSED" : "FAILED") << std::endl;
    return all_pass ? EXIT_SUCCESS : EXIT_FAILURE;
}
