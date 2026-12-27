#include <cstring>

#include <gst/base/gstbasetransform.h>
#include <gst/video/video.h>

#include "pinned_allocator.h"
#include "raw10.h"
#include "raw10_element.h"

struct Raw10Unpack {
    GstBaseTransform parent;
    gint stride;
    GstVideoInfo info;
    GstAllocator* allocator;
    cudaStream_t stream;
    gboolean shares_memory_with_cpu;
    guint8* staging;
    guint8* device_src;
    guint16* device_dst;
};

struct Raw10UnpackClass {
    GstBaseTransformClass parent_class;
};

enum { PROP_0, PROP_STRIDE };

G_DEFINE_TYPE(Raw10Unpack, raw10_unpack, GST_TYPE_BASE_TRANSFORM)
GST_ELEMENT_REGISTER_DEFINE(raw10unpack, "raw10unpack", GST_RANK_NONE, raw10_unpack_get_type())

static GstStaticPadTemplate sink_template =
    GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS, GST_STATIC_CAPS(RAW10_CAPS));
static GstStaticPadTemplate src_template =
    GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS, GST_STATIC_CAPS(RAW10_CAPS));

static Raw10Unpack* as_unpack(gpointer object)
{
    return reinterpret_cast<Raw10Unpack*>(object);
}

static gboolean cuda_ok(Raw10Unpack* self, cudaError_t status, const char* action)
{
    if (status == cudaSuccess)
        return TRUE;
    GST_ELEMENT_ERROR(self, LIBRARY, FAILED, ("%s failed", action), ("%s", cudaGetErrorString(status)));
    return FALSE;
}

static gint src_bytes_per_row(Raw10Unpack* self)
{
    return self->stride > 0 ? self->stride : raw10_row_bytes(GST_VIDEO_INFO_WIDTH(&self->info));
}

static gsize src_bytes(Raw10Unpack* self)
{
    gsize full_rows = GST_VIDEO_INFO_HEIGHT(&self->info) - 1;
    return full_rows * src_bytes_per_row(self) + raw10_row_bytes(GST_VIDEO_INFO_WIDTH(&self->info));
}

static void free_buffers(Raw10Unpack* self)
{
    cudaFreeHost(self->staging);
    cudaFree(self->device_src);
    cudaFree(self->device_dst);
    self->staging = nullptr;
    self->device_src = nullptr;
    self->device_dst = nullptr;
}

static gboolean raw10_unpack_start(GstBaseTransform* base)
{
    Raw10Unpack* self = as_unpack(base);
    int device = 0;
    cudaDeviceProp properties;
    if (!cuda_ok(self, cudaGetDevice(&device), "Selecting the GPU") ||
        !cuda_ok(self, cudaGetDeviceProperties(&properties, device), "Reading the GPU properties") ||
        !cuda_ok(self, cudaStreamCreate(&self->stream), "Creating the CUDA stream"))
        return FALSE;
    self->shares_memory_with_cpu = properties.integrated;
    self->allocator = pinned_allocator_new();
    return TRUE;
}

static gboolean raw10_unpack_stop(GstBaseTransform* base)
{
    Raw10Unpack* self = as_unpack(base);
    free_buffers(self);
    if (self->stream)
        cudaStreamDestroy(self->stream);
    self->stream = nullptr;
    gst_clear_object(&self->allocator);
    return TRUE;
}

static gboolean raw10_unpack_set_caps(GstBaseTransform* base, GstCaps* in_caps, GstCaps*)
{
    Raw10Unpack* self = as_unpack(base);
    if (!gst_video_info_from_caps(&self->info, in_caps))
        return FALSE;
    gint smallest_stride = raw10_row_bytes(GST_VIDEO_INFO_WIDTH(&self->info));
    if (src_bytes_per_row(self) < smallest_stride) {
        GST_ELEMENT_ERROR(self, STREAM, FORMAT, ("stride %d is too small", self->stride),
                          ("a row needs at least %d bytes", smallest_stride));
        return FALSE;
    }
    free_buffers(self);
    if (!cuda_ok(self, cudaHostAlloc((void**)&self->staging, src_bytes(self), cudaHostAllocMapped),
                 "Allocating the staging buffer"))
        return FALSE;
    if (self->shares_memory_with_cpu)
        return TRUE;
    return cuda_ok(self, cudaMalloc((void**)&self->device_src, src_bytes(self)), "Allocating the GPU input") &&
           cuda_ok(self, cudaMalloc((void**)&self->device_dst, GST_VIDEO_INFO_SIZE(&self->info)),
                   "Allocating the GPU output");
}

static gboolean raw10_unpack_transform_size(GstBaseTransform*, GstPadDirection, GstCaps*, gsize, GstCaps* other_caps,
                                            gsize* other_size)
{
    GstVideoInfo info;
    if (!gst_video_info_from_caps(&info, other_caps))
        return FALSE;
    *other_size = GST_VIDEO_INFO_SIZE(&info);
    return TRUE;
}

static gboolean raw10_unpack_propose_allocation(GstBaseTransform* base, GstQuery*, GstQuery* query)
{
    gst_query_add_allocation_param(query, as_unpack(base)->allocator, nullptr);
    return TRUE;
}

static gboolean raw10_unpack_decide_allocation(GstBaseTransform* base, GstQuery* query)
{
    Raw10Unpack* self = as_unpack(base);
    GstCaps* caps = nullptr;
    gst_query_parse_allocation(query, &caps, nullptr);
    guint size = GST_VIDEO_INFO_SIZE(&self->info);

    GstBufferPool* pool = gst_buffer_pool_new();
    GstStructure* config = gst_buffer_pool_get_config(pool);
    gst_buffer_pool_config_set_params(config, caps, size, 2, 0);
    gst_buffer_pool_config_set_allocator(config, self->allocator, nullptr);
    gboolean configured = gst_buffer_pool_set_config(pool, config);

    if (gst_query_get_n_allocation_pools(query) > 0)
        gst_query_set_nth_allocation_pool(query, 0, pool, size, 2, 0);
    else
        gst_query_add_allocation_pool(query, pool, size, 2, 0);
    if (gst_query_get_n_allocation_params(query) > 0)
        gst_query_set_nth_allocation_param(query, 0, self->allocator, nullptr);
    else
        gst_query_add_allocation_param(query, self->allocator, nullptr);
    gst_object_unref(pool);
    return configured;
}

static gboolean unpack_frame(Raw10Unpack* self, const guint8* src, guint16* dst)
{
    gint width = GST_VIDEO_INFO_WIDTH(&self->info);
    gint height = GST_VIDEO_INFO_HEIGHT(&self->info);
    gint src_stride = src_bytes_per_row(self);
    gint dst_stride = GST_VIDEO_INFO_PLANE_STRIDE(&self->info, 0) / sizeof(guint16);

    if (self->shares_memory_with_cpu)
        return cuda_ok(self, raw10_unpack_gpu(src, src_stride, dst, dst_stride, width, height, self->stream),
                       "Launching the kernel") &&
               cuda_ok(self, cudaStreamSynchronize(self->stream), "Running the kernel");

    return cuda_ok(self,
                   cudaMemcpyAsync(self->device_src, src, src_bytes(self), cudaMemcpyHostToDevice, self->stream),
                   "Uploading the frame") &&
           cuda_ok(self,
                   raw10_unpack_gpu(self->device_src, src_stride, self->device_dst, dst_stride, width, height,
                                    self->stream),
                   "Launching the kernel") &&
           cuda_ok(self,
                   cudaMemcpyAsync(dst, self->device_dst, GST_VIDEO_INFO_SIZE(&self->info), cudaMemcpyDeviceToHost,
                                   self->stream),
                   "Downloading the frame") &&
           cuda_ok(self, cudaStreamSynchronize(self->stream), "Running the kernel");
}

static GstFlowReturn raw10_unpack_transform(GstBaseTransform* base, GstBuffer* in_buffer, GstBuffer* out_buffer)
{
    Raw10Unpack* self = as_unpack(base);
    gboolean gpu_can_read_input =
        gst_buffer_n_memory(in_buffer) == 1 && is_pinned_memory(gst_buffer_peek_memory(in_buffer, 0));
    GstMapInfo in;
    GstMapInfo out;
    if (!gst_buffer_map(in_buffer, &in, GST_MAP_READ))
        return GST_FLOW_ERROR;
    if (in.size < src_bytes(self)) {
        GST_ELEMENT_ERROR(self, STREAM, FORMAT, ("The frame is too small"),
                          ("got %" G_GSIZE_FORMAT " bytes, need %" G_GSIZE_FORMAT, in.size, src_bytes(self)));
        gst_buffer_unmap(in_buffer, &in);
        return GST_FLOW_ERROR;
    }
    if (!gst_buffer_map(out_buffer, &out, GST_MAP_WRITE)) {
        gst_buffer_unmap(in_buffer, &in);
        return GST_FLOW_ERROR;
    }

    const guint8* src = in.data;
    if (!gpu_can_read_input) {
        memcpy(self->staging, in.data, src_bytes(self));
        src = self->staging;
    }
    gboolean unpacked = unpack_frame(self, src, reinterpret_cast<guint16*>(out.data));

    gst_buffer_unmap(out_buffer, &out);
    gst_buffer_unmap(in_buffer, &in);
    return unpacked ? GST_FLOW_OK : GST_FLOW_ERROR;
}

static void raw10_unpack_set_property(GObject* object, guint id, const GValue* value, GParamSpec* spec)
{
    if (id == PROP_STRIDE)
        as_unpack(object)->stride = g_value_get_int(value);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
}

static void raw10_unpack_get_property(GObject* object, guint id, GValue* value, GParamSpec* spec)
{
    if (id == PROP_STRIDE)
        g_value_set_int(value, as_unpack(object)->stride);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
}

static void raw10_unpack_class_init(Raw10UnpackClass* klass)
{
    GObjectClass* object_class = G_OBJECT_CLASS(klass);
    GstElementClass* element_class = GST_ELEMENT_CLASS(klass);
    GstBaseTransformClass* transform_class = GST_BASE_TRANSFORM_CLASS(klass);

    object_class->set_property = raw10_unpack_set_property;
    object_class->get_property = raw10_unpack_get_property;
    g_object_class_install_property(
        object_class, PROP_STRIDE,
        g_param_spec_int("stride", "Stride", "Bytes per packed input row, 0 means width * 5 / 4", 0, G_MAXINT, 0,
                         static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                                  GST_PARAM_MUTABLE_READY)));

    gst_element_class_set_static_metadata(element_class, "RAW10 unpacker", "Filter/Converter/Video",
                                          "Unpacks 10-bit packed gray labelled as GRAY16_LE with CUDA", "raw10");
    gst_element_class_add_static_pad_template(element_class, &sink_template);
    gst_element_class_add_static_pad_template(element_class, &src_template);

    transform_class->start = raw10_unpack_start;
    transform_class->stop = raw10_unpack_stop;
    transform_class->set_caps = raw10_unpack_set_caps;
    transform_class->transform_size = raw10_unpack_transform_size;
    transform_class->propose_allocation = raw10_unpack_propose_allocation;
    transform_class->decide_allocation = raw10_unpack_decide_allocation;
    transform_class->transform = raw10_unpack_transform;
}

static void raw10_unpack_init(Raw10Unpack* self)
{
    gst_video_info_init(&self->info);
}
