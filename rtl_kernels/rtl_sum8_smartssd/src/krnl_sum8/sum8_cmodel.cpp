#include "ap_int.h"

extern "C" {

void krnl_sum8_rtl(uint32_t* a, uint32_t* c, ap_uint<32> length_r) {
#pragma HLS INTERFACE m_axi port = a bundle = gmem
#pragma HLS INTERFACE m_axi port = c bundle = gmem
#pragma HLS INTERFACE ap_ctrl_hs port = return

    for (int i = 0; i < length_r; i++) {
        uint32_t sum = 0;
        for (int j = 0; j < 8; j++) {
            sum += a[i * 8 + j];
        }
        c[i] = sum;
    }
}
}
