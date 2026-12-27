#pragma once

#include <gst/gst.h>

GstAllocator* pinned_allocator_new();
gboolean is_pinned_memory(GstMemory* memory);
