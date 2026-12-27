NVCC ?= $(or $(shell command -v nvcc),/usr/local/cuda/bin/nvcc)
CUDA_ARCH ?= native
BUILD := build
PLUGIN := $(BUILD)/libgstraw10.so
GST_PACKAGES := gstreamer-1.0 gstreamer-base-1.0 gstreamer-video-1.0

NVCCFLAGS := -O3 -std=c++17 -arch=$(CUDA_ARCH) -allow-unsupported-compiler -Xcompiler -fPIC,-Wall -Isrc
GST_CFLAGS := $(filter -I%,$(shell pkg-config --cflags $(GST_PACKAGES)))
GST_LIBS := $(filter -L% -l%,$(shell pkg-config --libs $(GST_PACKAGES)))

CORE := $(BUILD)/raw10_kernel.o $(BUILD)/raw10_cpu.o
ELEMENTS := $(BUILD)/plugin.o $(BUILD)/pinned_allocator.o $(BUILD)/gstraw10unpack.o $(BUILD)/gstraw10pack.o
HEADERS := $(wildcard src/*.h)

.PHONY: all test clean

all: $(PLUGIN) $(BUILD)/test_kernel $(BUILD)/test_pipeline

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: src/%.cu $(HEADERS) | $(BUILD)
	$(NVCC) $(NVCCFLAGS) -c $< -o $@

$(BUILD)/%.o: src/%.cpp $(HEADERS) | $(BUILD)
	$(NVCC) $(NVCCFLAGS) $(GST_CFLAGS) -c $< -o $@

$(BUILD)/%.o: tests/%.cpp $(HEADERS) | $(BUILD)
	$(NVCC) $(NVCCFLAGS) $(GST_CFLAGS) -c $< -o $@

$(PLUGIN): $(CORE) $(ELEMENTS)
	$(NVCC) -shared -arch=$(CUDA_ARCH) $^ -o $@ $(GST_LIBS)

$(BUILD)/test_kernel: $(BUILD)/test_kernel.o $(CORE)
	$(NVCC) -arch=$(CUDA_ARCH) $^ -o $@

$(BUILD)/test_pipeline: $(BUILD)/test_pipeline.o
	$(NVCC) $^ -o $@ $(GST_LIBS)

test: all
	$(BUILD)/test_kernel
	GST_PLUGIN_PATH=$(abspath $(BUILD)) $(BUILD)/test_pipeline

clean:
	rm -r $(BUILD)
