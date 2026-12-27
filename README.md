# mipi-raw10-gst-plugin

A CUDA kernel and GStreamer plugin that unpack 10-bit packed gray video (MIPI RAW10, V4L2 `Y10P`) into normal
16-bit gray.

It is made for cameras whose driver says `GRAY16_LE` but really sends packed 10-bit data.

![Left: packed data shown as 16-bit gray. Right: the same frame after raw10unpack](docs/before-after.png)

Left: the packed bytes shown as 16-bit gray. Right: the same frame after `raw10unpack`. The camera is simulated with
`raw10pack`.

## Is this your problem?

| What you see | What the data is | Use this? |
|---|---|---|
| Striped, sheared or repeated picture, bottom part black | 10-bit packed, 4 pixels in 5 bytes | Yes |
| Right picture, but almost black | 10-bit values in 16-bit words | No, shift each pixel left by 6 |
| Right picture, slanted | Correct format, wrong row size | Set `stride` |

A quick check: a packed frame holds `width * 5 / 4 * height` bytes of data, plus any row padding. Real 16-bit gray
holds `width * 2 * height`.

## The format

```
byte 0     byte 1     byte 2     byte 3     byte 4
P0 top 8   P1 top 8   P2 top 8   P3 top 8   low 2 bits of P3 P2 P1 P0
```

P0 uses the lowest two bits of byte 4. The output is `10-bit value << 6`, so white stays white in 16 bits.

Not supported:

- 12-bit and 14-bit packing
- 10-bit data packed as one continuous bit stream, or GigE Vision `Packed` formats
- widths that are not a multiple of 4

Bayer RAW10 uses the same packing, so the kernel unpacks it too, but it does not turn it into color. The plugin only
accepts and outputs `GRAY16_LE`.

## Build

You need an NVIDIA GPU, the CUDA toolkit, `make`, `pkg-config` and the GStreamer development packages (1.20 or newer).

```
sudo apt install libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev
make
make test
```

It builds for the GPU in your machine. To build for another one, set the architecture, for example
`make clean && make CUDA_ARCH=sm_87` for Jetson Orin.

## Use it in GStreamer

```
export GST_PLUGIN_PATH=$PWD/build
gst-inspect-1.0 raw10unpack
```

Without a camera, `raw10pack` plays the part of the broken driver:

```
gst-launch-1.0 videotestsrc pattern=ball ! video/x-raw,format=GRAY16_LE,width=1920,height=1080 ! \
    raw10pack ! raw10unpack ! videoconvert ! autovideosink
```

Remove `raw10unpack` to see the broken picture.

With a camera (not tested on real hardware yet):

```
gst-launch-1.0 v4l2src device=/dev/video0 ! video/x-raw,format=GRAY16_LE,width=1920,height=1080 ! \
    raw10unpack ! videoconvert ! autovideosink
```

If the driver pads its rows, pass the real row size in bytes. `v4l2-ctl -d /dev/video0 --get-fmt-video` shows it as
`Bytes per Line`:

```
raw10unpack stride=2432
```

The default, `stride=0`, means no padding: `width * 5 / 4`.

## Use the kernel from C++

```cpp
#include "raw10.h"

raw10_unpack_gpu(src, src_bytes_per_row, dst, dst_pixels_per_row, width, height, stream);
cudaStreamSynchronize(stream);
```

- `src` and `dst` must be readable by the GPU: `cudaMalloc`, or `cudaHostAlloc` on Jetson.
- The input row size is in bytes, the output row size is in pixels.
- The call returns before the kernel is done, so synchronize the stream before you read `dst`.

Compile `src/raw10_kernel.cu` into your project.

## When the GPU is worth it

Median time for one 1920x1080 frame:

| | RTX 4060 | Jetson AGX Orin |
|---|---|---|
| Kernel only | 0.013 ms | 0.055 ms |
| Copy in, kernel, copy out | 0.538 ms | 0.255 ms |
| Kernel on pinned CPU memory, no copies | 30.5 ms | 0.062 ms |
| CPU, one thread | 0.499 ms | 1.201 ms |

- **Jetson:** use it. The CPU and GPU share memory, so the plugin runs the kernel without GPU copies.
- **Desktop GPU, frame stays on the GPU:** call the kernel from C++ and skip the download.
- **Desktop GPU, frame goes back to the CPU:** no gain over one CPU thread, because the copies cost more than the
  work.

The plugin picks the right memory path for the machine by itself. Frames that do not arrive in its own pinned memory
are first copied there by the CPU.

## Credits

The example frame is from [Big Buck Bunny](https://peach.blender.org), (c) 2008 Blender Foundation,
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). It was scaled down and converted to gray.
