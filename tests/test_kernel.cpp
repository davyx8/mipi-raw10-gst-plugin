#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "raw10.h"

static const uint16_t UNTOUCHED = 0xABCD;
static const int BENCHMARK_RUNS = 500;

static void require_cuda(cudaError_t status)
{
    if (status == cudaSuccess)
        return;
    fprintf(stderr, "cuda error: %s\n", cudaGetErrorString(status));
    exit(1);
}

static std::vector<uint8_t> random_bytes(size_t count)
{
    std::mt19937 generator(7);
    std::vector<uint8_t> bytes(count);
    for (uint8_t& byte : bytes)
        byte = generator();
    return bytes;
}

static bool gpu_matches_cpu(int width, int height, int src_padding, int dst_padding)
{
    int src_stride = raw10_row_bytes(width) + src_padding;
    int dst_stride = width + dst_padding;
    std::vector<uint8_t> packed = random_bytes((size_t)src_stride * height);
    std::vector<uint16_t> expected((size_t)dst_stride * height, UNTOUCHED);
    std::vector<uint16_t> actual(expected);
    size_t dst_bytes = actual.size() * sizeof(uint16_t);

    uint8_t* src = nullptr;
    uint16_t* dst = nullptr;
    require_cuda(cudaMalloc((void**)&src, packed.size()));
    require_cuda(cudaMalloc((void**)&dst, dst_bytes));
    require_cuda(cudaMemcpy(src, packed.data(), packed.size(), cudaMemcpyHostToDevice));
    require_cuda(cudaMemcpy(dst, actual.data(), dst_bytes, cudaMemcpyHostToDevice));
    require_cuda(raw10_unpack_gpu(src, src_stride, dst, dst_stride, width, height, nullptr));
    require_cuda(cudaMemcpy(actual.data(), dst, dst_bytes, cudaMemcpyDeviceToHost));
    cudaFree(src);
    cudaFree(dst);

    raw10_unpack_cpu(packed.data(), src_stride, expected.data(), dst_stride, width, height);
    bool same = actual == expected;
    printf("%s kernel %dx%d src_stride=%d dst_stride=%d\n", same ? "PASS" : "FAIL", width, height, src_stride,
           dst_stride);
    return same;
}

static bool known_group_unpacks()
{
    const uint8_t packed[5] = {0xB3, 0x00, 0xFF, 0x01, 0xB1};
    const uint16_t expected[4] = {717 << 6, 0 << 6, 1023 << 6, 6 << 6};
    uint16_t cpu[4];
    raw10_unpack_cpu(packed, 5, cpu, 4, 4, 1);
    uint8_t repacked[5];
    raw10_pack_cpu(expected, 4, repacked, 5, 4, 1);
    bool same = !memcmp(cpu, expected, sizeof(cpu)) && !memcmp(repacked, packed, sizeof(packed));
    printf("%s hand computed group\n", same ? "PASS" : "FAIL");
    return same;
}

template <typename Work> static double median_ms(Work work)
{
    std::vector<double> times;
    for (int run = 0; run < BENCHMARK_RUNS; run++) {
        auto start = std::chrono::steady_clock::now();
        work();
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::nth_element(times.begin(), times.begin() + times.size() / 2, times.end());
    return times[times.size() / 2];
}

static void benchmark(int width, int height)
{
    int src_stride = raw10_row_bytes(width);
    size_t src_bytes = (size_t)src_stride * height;
    size_t dst_bytes = (size_t)width * height * sizeof(uint16_t);
    std::vector<uint8_t> packed = random_bytes(src_bytes);

    uint8_t *pinned_src, *device_src;
    uint16_t *pinned_dst, *device_dst;
    require_cuda(cudaHostAlloc((void**)&pinned_src, src_bytes, cudaHostAllocMapped));
    require_cuda(cudaHostAlloc((void**)&pinned_dst, dst_bytes, cudaHostAllocMapped));
    require_cuda(cudaMalloc((void**)&device_src, src_bytes));
    require_cuda(cudaMalloc((void**)&device_dst, dst_bytes));
    memcpy(pinned_src, packed.data(), src_bytes);
    require_cuda(cudaMemcpy(device_src, pinned_src, src_bytes, cudaMemcpyHostToDevice));

    double kernel = median_ms([&] {
        require_cuda(raw10_unpack_gpu(device_src, src_stride, device_dst, width, width, height, nullptr));
        require_cuda(cudaStreamSynchronize(nullptr));
    });
    double copied = median_ms([&] {
        require_cuda(cudaMemcpyAsync(device_src, pinned_src, src_bytes, cudaMemcpyHostToDevice, nullptr));
        require_cuda(raw10_unpack_gpu(device_src, src_stride, device_dst, width, width, height, nullptr));
        require_cuda(cudaMemcpyAsync(pinned_dst, device_dst, dst_bytes, cudaMemcpyDeviceToHost, nullptr));
        require_cuda(cudaStreamSynchronize(nullptr));
    });
    double shared = median_ms([&] {
        require_cuda(raw10_unpack_gpu(pinned_src, src_stride, pinned_dst, width, width, height, nullptr));
        require_cuda(cudaStreamSynchronize(nullptr));
    });
    double cpu = median_ms(
        [&] { raw10_unpack_cpu(packed.data(), src_stride, pinned_dst, width, width, height); });
    printf("BENCH %dx%d median ms: kernel=%.3f upload+kernel+download=%.3f kernel_on_pinned=%.3f cpu_1_thread=%.3f\n",
           width, height, kernel, copied, shared, cpu);

    cudaFreeHost(pinned_src);
    cudaFreeHost(pinned_dst);
    cudaFree(device_src);
    cudaFree(device_dst);
}

int main()
{
    cudaDeviceProp properties;
    require_cuda(cudaGetDeviceProperties(&properties, 0));
    printf("GPU %s integrated=%d\n", properties.name, properties.integrated);

    const int sizes[][2] = {{4, 1}, {128, 8}, {132, 9}, {640, 480}, {1920, 1080}, {2000, 1125}, {3840, 2160}};
    bool passed = known_group_unpacks();
    for (const auto& size : sizes) {
        passed &= gpu_matches_cpu(size[0], size[1], 0, 0);
        passed &= gpu_matches_cpu(size[0], size[1], 27, 12);
    }
    benchmark(1920, 1080);
    benchmark(3840, 2160);
    return passed ? 0 : 1;
}
