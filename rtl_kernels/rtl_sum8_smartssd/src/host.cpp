#include "xcl2.hpp"
#include <algorithm>
#include <vector>
#include <iostream>

#define NUM_ROWS 128
#define ROW_SIZE 8
#define DATA_SIZE (NUM_ROWS * ROW_SIZE)   // 1024 input elements
#define OUT_SIZE  NUM_ROWS                 // 128 output elements

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cout << "Usage: " << argv[0] << " <XCLBIN File>" << std::endl;
        return EXIT_FAILURE;
    }

    std::string binaryFile = argv[1];
    size_t vector_size_bytes = sizeof(int) * DATA_SIZE;
    size_t out_size_bytes = sizeof(int) * OUT_SIZE;
    cl_int err;
    cl::Context context;
    cl::Kernel krnl_sum8;
    cl::CommandQueue q;

    std::vector<int, aligned_allocator<int> > source_in(DATA_SIZE);
    std::vector<int, aligned_allocator<int> > source_hw_results(OUT_SIZE);
    std::vector<int, aligned_allocator<int> > source_sw_results(OUT_SIZE);

    // Create test data: A[128][8]
    std::generate(source_in.begin(), source_in.end(), std::rand);
    for (int i = 0; i < OUT_SIZE; i++) {
        source_hw_results[i] = 0;
    }

    // Golden model: compute row sums on CPU
    for (int i = 0; i < NUM_ROWS; i++) {
        int sum = 0;
        for (int j = 0; j < ROW_SIZE; j++) {
            sum += source_in[i * ROW_SIZE + j];
        }
        source_sw_results[i] = sum;
    }

    // OPENCL HOST CODE
    auto devices = xcl::get_xil_devices();
    auto fileBuf = xcl::read_binary_file(binaryFile);
    cl::Program::Binaries bins{{fileBuf.data(), fileBuf.size()}};
    bool valid_device = false;
    for (unsigned int i = 0; i < devices.size(); i++) {
        auto device = devices[i];
        OCL_CHECK(err, context = cl::Context(device, nullptr, nullptr, nullptr, &err));
        OCL_CHECK(err, q = cl::CommandQueue(context, device, CL_QUEUE_PROFILING_ENABLE, &err));
        std::cout << "Trying to program device[" << i << "]: " << device.getInfo<CL_DEVICE_NAME>() << std::endl;
        cl::Program program(context, {device}, bins, nullptr, &err);
        if (err != CL_SUCCESS) {
            std::cout << "Failed to program device[" << i << "] with xclbin file!\n";
        } else {
            std::cout << "Device[" << i << "]: program successful!\n";
            OCL_CHECK(err, krnl_sum8 = cl::Kernel(program, "krnl_sum8_rtl", &err));
            valid_device = true;
            break;
        }
    }
    if (!valid_device) {
        std::cout << "Failed to program any device found, exit!\n";
        exit(EXIT_FAILURE);
    }

    OCL_CHECK(err, cl::Buffer buffer_in(context, CL_MEM_USE_HOST_PTR | CL_MEM_READ_ONLY, vector_size_bytes,
                                         source_in.data(), &err));
    OCL_CHECK(err, cl::Buffer buffer_out(context, CL_MEM_USE_HOST_PTR | CL_MEM_WRITE_ONLY, out_size_bytes,
                                          source_hw_results.data(), &err));

    int length = OUT_SIZE;
    OCL_CHECK(err, err = krnl_sum8.setArg(0, buffer_in));
    OCL_CHECK(err, err = krnl_sum8.setArg(1, buffer_out));
    OCL_CHECK(err, err = krnl_sum8.setArg(2, length));

    OCL_CHECK(err, err = q.enqueueMigrateMemObjects({buffer_in}, 0 /* from host */));
    OCL_CHECK(err, err = q.enqueueTask(krnl_sum8));
    OCL_CHECK(err, err = q.enqueueMigrateMemObjects({buffer_out}, CL_MIGRATE_MEM_OBJECT_HOST));
    q.finish();

    // Print first 10 results for manual verification
    std::cout << "\nFirst 10 row sums:" << std::endl;
    for (int i = 0; i < 10; i++) {
        std::cout << "Row " << i << ": ";
        for (int j = 0; j < ROW_SIZE; j++) {
            std::cout << source_in[i * ROW_SIZE + j] << (j < ROW_SIZE - 1 ? " + " : "");
        }
        std::cout << " = " << source_hw_results[i]
                  << " (expected " << source_sw_results[i] << ")" << std::endl;
    }

    // Compare results
    bool match = true;
    for (int i = 0; i < OUT_SIZE; i++) {
        if (source_hw_results[i] != source_sw_results[i]) {
            std::cout << "Error: Result mismatch" << std::endl;
            std::cout << "i = " << i << " CPU result = " << source_sw_results[i]
                      << " Device result = " << source_hw_results[i] << std::endl;
            match = false;
            break;
        }
    }

    std::cout << "\nTEST " << (match ? "PASSED" : "FAILED") << std::endl;
    return (match ? EXIT_SUCCESS : EXIT_FAILURE);
}
