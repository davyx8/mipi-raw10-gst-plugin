#pragma once

#include <cstdint>

#include <cuda_runtime.h>

inline int raw10_row_bytes(int width)
{
    return width / 4 * 5;
}

cudaError_t raw10_unpack_gpu(const uint8_t* src, int src_bytes_per_row, uint16_t* dst, int dst_pixels_per_row,
                             int width, int height, cudaStream_t stream);

void raw10_unpack_cpu(const uint8_t* src, int src_bytes_per_row, uint16_t* dst, int dst_pixels_per_row, int width,
                      int height);

void raw10_pack_cpu(const uint16_t* src, int src_pixels_per_row, uint8_t* dst, int dst_bytes_per_row, int width,
                    int height);
