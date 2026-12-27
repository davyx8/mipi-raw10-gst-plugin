#include "raw10.h"

static const int PIXELS_PER_GROUP = 4;
static const int BYTES_PER_GROUP = 5;
static const int BLOCK_WIDTH = 32;
static const int BLOCK_HEIGHT = 8;

__device__ uint16_t unpack_pixel(uint8_t top_8_bits, uint8_t packed_low_bits, int pixel)
{
    uint32_t low_2_bits = (packed_low_bits >> (2 * pixel)) & 3;
    uint32_t value_10_bit = (top_8_bits << 2) | low_2_bits;
    return value_10_bit << 6;
}

__global__ void unpack_raw10(const uint8_t* __restrict__ src, int src_bytes_per_row, uint16_t* __restrict__ dst,
                             int dst_pixels_per_row, int width, int height)
{
    int group = blockIdx.x * blockDim.x + threadIdx.x;
    int row = blockIdx.y * blockDim.y + threadIdx.y;
    if (group * PIXELS_PER_GROUP >= width || row >= height)
        return;

    const uint8_t* in = src + (size_t)row * src_bytes_per_row + group * BYTES_PER_GROUP;
    uint16_t* out = dst + (size_t)row * dst_pixels_per_row + group * PIXELS_PER_GROUP;

    uint8_t packed_low_bits = in[4];
    for (int pixel = 0; pixel < PIXELS_PER_GROUP; pixel++)
        out[pixel] = unpack_pixel(in[pixel], packed_low_bits, pixel);
}

static int blocks_to_cover(int threads, int block_size)
{
    return (threads + block_size - 1) / block_size;
}

cudaError_t raw10_unpack_gpu(const uint8_t* src, int src_bytes_per_row, uint16_t* dst, int dst_pixels_per_row,
                             int width, int height, cudaStream_t stream)
{
    dim3 block(BLOCK_WIDTH, BLOCK_HEIGHT);
    dim3 grid(blocks_to_cover(width / PIXELS_PER_GROUP, BLOCK_WIDTH), blocks_to_cover(height, BLOCK_HEIGHT));
    unpack_raw10<<<grid, block, 0, stream>>>(src, src_bytes_per_row, dst, dst_pixels_per_row, width, height);
    return cudaGetLastError();
}
