#include "raw10.h"

void raw10_unpack_cpu(const uint8_t* src, int src_bytes_per_row, uint16_t* dst, int dst_pixels_per_row, int width,
                      int height)
{
    for (int row = 0; row < height; row++) {
        const uint8_t* in = src + (size_t)row * src_bytes_per_row;
        uint16_t* out = dst + (size_t)row * dst_pixels_per_row;
        for (int x = 0; x < width; x += 4, in += 5) {
            for (int pixel = 0; pixel < 4; pixel++)
                out[x + pixel] = (in[pixel] * 4 + in[4] / (1 << (2 * pixel)) % 4) * 64;
        }
    }
}

void raw10_pack_cpu(const uint16_t* src, int src_pixels_per_row, uint8_t* dst, int dst_bytes_per_row, int width,
                    int height)
{
    for (int row = 0; row < height; row++) {
        const uint16_t* in = src + (size_t)row * src_pixels_per_row;
        uint8_t* out = dst + (size_t)row * dst_bytes_per_row;
        for (int x = 0; x < width; x += 4, out += 5) {
            out[4] = 0;
            for (int pixel = 0; pixel < 4; pixel++) {
                int value_10_bit = in[x + pixel] >> 6;
                out[pixel] = value_10_bit >> 2;
                out[4] |= (value_10_bit & 3) << (2 * pixel);
            }
        }
    }
}
