#include "pinned_allocator.h"

#include <cuda_runtime.h>

static const char* PINNED_MEMORY_TYPE = "CudaPinnedMemory";

struct PinnedMemory {
    GstMemory base;
    guint8* data;
};

struct PinnedAllocator {
    GstAllocator parent;
};

struct PinnedAllocatorClass {
    GstAllocatorClass parent_class;
};

G_DEFINE_TYPE(PinnedAllocator, pinned_allocator, GST_TYPE_ALLOCATOR)

static GstMemory* pinned_alloc(GstAllocator* allocator, gsize size, GstAllocationParams* params)
{
    gsize total = params->prefix + size + params->padding;
    void* data = nullptr;
    if (cudaHostAlloc(&data, total, cudaHostAllocMapped) != cudaSuccess)
        return nullptr;
    PinnedMemory* memory = g_new0(PinnedMemory, 1);
    memory->data = static_cast<guint8*>(data);
    GstMemoryFlags flags = static_cast<GstMemoryFlags>(params->flags | GST_MEMORY_FLAG_NO_SHARE);
    gst_memory_init(GST_MEMORY_CAST(memory), flags, allocator, nullptr, total, params->align, params->prefix, size);
    return GST_MEMORY_CAST(memory);
}

static void pinned_free(GstAllocator*, GstMemory* memory)
{
    PinnedMemory* pinned = reinterpret_cast<PinnedMemory*>(memory);
    cudaFreeHost(pinned->data);
    g_free(pinned);
}

static gpointer pinned_map(GstMemory* memory, gsize, GstMapFlags)
{
    return reinterpret_cast<PinnedMemory*>(memory)->data;
}

static void pinned_unmap(GstMemory*)
{
}

static void pinned_allocator_class_init(PinnedAllocatorClass* klass)
{
    GstAllocatorClass* allocator_class = GST_ALLOCATOR_CLASS(klass);
    allocator_class->alloc = pinned_alloc;
    allocator_class->free = pinned_free;
}

static void pinned_allocator_init(PinnedAllocator* self)
{
    GstAllocator* allocator = GST_ALLOCATOR_CAST(self);
    allocator->mem_type = PINNED_MEMORY_TYPE;
    allocator->mem_map = pinned_map;
    allocator->mem_unmap = pinned_unmap;
    GST_OBJECT_FLAG_SET(allocator, GST_ALLOCATOR_FLAG_CUSTOM_ALLOC);
}

GstAllocator* pinned_allocator_new()
{
    return GST_ALLOCATOR_CAST(gst_object_ref_sink(g_object_new(pinned_allocator_get_type(), nullptr)));
}

gboolean is_pinned_memory(GstMemory* memory)
{
    return gst_memory_is_type(memory, PINNED_MEMORY_TYPE);
}
