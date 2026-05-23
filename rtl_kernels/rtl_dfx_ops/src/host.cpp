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
    const char* xclbin;
    const char* kernel_name;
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

static bool run_kernel(xrt::device& device, const std::string& xclbin_path,
                       const std::string& kernel_name,
                       const std::vector<int>& A, const std::vector<int>& B,
                       std::vector<int>& C,
                       double& load_ms, double& exec_ms, double& total_ms) {
    auto t_start = now();

    // Load xclbin (DFX partial reconfiguration)
    auto t0 = now();
    auto uuid = device.load_xclbin(xclbin_path);
    auto krnl = xrt::kernel(device, uuid, kernel_name);
    auto t1 = now();
    load_ms = elapsed_ms(t1, t0);

    // Allocate buffers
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

    // Run kernel
    auto t2 = now();
    auto run = krnl(bo_a, bo_b, bo_c, DATA_SIZE);
    run.wait();
    auto t3 = now();
    exec_ms = elapsed_ms(t3, t2);

    // Read back results
    bo_c.sync(XCL_BO_SYNC_BO_FROM_DEVICE);
    std::memcpy(C.data(), c_map, size_bytes);

    auto t_end = now();
    total_ms = elapsed_ms(t_end, t_start);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cout << "Usage: " << argv[0]
                  << " <vadd.xclbin> <vsub.xclbin> <vmult.xclbin>" << std::endl;
        return EXIT_FAILURE;
    }

    OpInfo ops[] = {
        {"Vector Add",  argv[1], "krnl_vadd_rtl"},
        {"Vector Sub",  argv[2], "krnl_vsub_rtl"},
        {"Vector Mult", argv[3], "krnl_vmult_rtl"},
    };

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

    // Stage 3-5: Run each operation via DFX
    std::vector<int>* goldens[] = {&gold_add, &gold_sub, &gold_mult};
    double load_times[3], exec_times[3], total_times[3];
    bool all_pass = true;

    for (int op = 0; op < 3; op++) {
        std::cout << "\n--- " << ops[op].name << " (" << ops[op].kernel_name << ") ---"
                  << std::endl;

        run_kernel(device, ops[op].xclbin, ops[op].kernel_name,
                   A, B, C, load_times[op], exec_times[op], total_times[op]);

        std::cout << "  xclbin load: " << load_times[op] << " ms" << std::endl;
        std::cout << "  kernel exec: " << exec_times[op] << " ms" << std::endl;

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
    std::cout << "\n========== DFX Timing Summary ==========" << std::endl;
    std::cout << std::fixed << std::setprecision(4);
    for (int op = 0; op < 3; op++) {
        std::cout << "  " << ops[op].name << ":" << std::endl;
        std::cout << "    xclbin load: " << load_times[op] << " ms" << std::endl;
        std::cout << "    kernel exec: " << exec_times[op] << " ms" << std::endl;
        std::cout << "    total:       " << total_times[op] << " ms" << std::endl;
    }
    std::cout << "  Overall elapsed: "
              << elapsed_ms(t_total_end, t_total_start) << " ms" << std::endl;
    std::cout << "==========================================" << std::endl;

    std::cout << "\nTEST " << (all_pass ? "PASSED" : "FAILED") << std::endl;
    return all_pass ? EXIT_SUCCESS : EXIT_FAILURE;
}
