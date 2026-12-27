#include <cstring>

#include <gst/base/gstbasetransform.h>
#include <gst/video/video.h>

#include "raw10.h"
#include "raw10_element.h"

struct Raw10Pack {
    GstBaseTransform parent;
    gint stride;
    GstVideoInfo info;
};

struct Raw10PackClass {
    GstBaseTransformClass parent_class;
};

enum { PROP_0, PROP_STRIDE };

G_DEFINE_TYPE(Raw10Pack, raw10_pack, GST_TYPE_BASE_TRANSFORM)
GST_ELEMENT_REGISTER_DEFINE(raw10pack, "raw10pack", GST_RANK_NONE, raw10_pack_get_type())

static GstStaticPadTemplate sink_template =
    GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS, GST_STATIC_CAPS(RAW10_CAPS));
static GstStaticPadTemplate src_template =
    GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS, GST_STATIC_CAPS(RAW10_CAPS));

static Raw10Pack* as_pack(gpointer object)
{
    return reinterpret_cast<Raw10Pack*>(object);
}

static gint dst_bytes_per_row(Raw10Pack* self, const GstVideoInfo* info)
{
    return self->stride > 0 ? self->stride : raw10_row_bytes(GST_VIDEO_INFO_WIDTH(info));
}

static gboolean raw10_pack_set_caps(GstBaseTransform* base, GstCaps* in_caps, GstCaps*)
{
    Raw10Pack* self = as_pack(base);
    return gst_video_info_from_caps(&self->info, in_caps) &&
           dst_bytes_per_row(self, &self->info) >= raw10_row_bytes(GST_VIDEO_INFO_WIDTH(&self->info));
}

static gboolean raw10_pack_transform_size(GstBaseTransform* base, GstPadDirection direction, GstCaps*, gsize,
                                          GstCaps* other_caps, gsize* other_size)
{
    GstVideoInfo info;
    if (!gst_video_info_from_caps(&info, other_caps))
        return FALSE;
    *other_size = GST_VIDEO_INFO_SIZE(&info);
    if (direction == GST_PAD_SINK) {
        gsize packed_size = (gsize)dst_bytes_per_row(as_pack(base), &info) * GST_VIDEO_INFO_HEIGHT(&info);
        *other_size = MAX(*other_size, packed_size);
    }
    return TRUE;
}

static GstFlowReturn raw10_pack_transform(GstBaseTransform* base, GstBuffer* in_buffer, GstBuffer* out_buffer)
{
    Raw10Pack* self = as_pack(base);
    GstVideoFrame in;
    GstMapInfo out;
    if (!gst_video_frame_map(&in, &self->info, in_buffer, GST_MAP_READ))
        return GST_FLOW_ERROR;
    if (!gst_buffer_map(out_buffer, &out, GST_MAP_WRITE)) {
        gst_video_frame_unmap(&in);
        return GST_FLOW_ERROR;
    }
    memset(out.data, 0, out.size);
    raw10_pack_cpu(static_cast<const guint16*>(GST_VIDEO_FRAME_PLANE_DATA(&in, 0)),
                   GST_VIDEO_FRAME_PLANE_STRIDE(&in, 0) / sizeof(guint16), out.data,
                   dst_bytes_per_row(self, &self->info), GST_VIDEO_INFO_WIDTH(&self->info),
                   GST_VIDEO_INFO_HEIGHT(&self->info));
    gst_buffer_unmap(out_buffer, &out);
    gst_video_frame_unmap(&in);
    return GST_FLOW_OK;
}

static void raw10_pack_set_property(GObject* object, guint id, const GValue* value, GParamSpec* spec)
{
    if (id == PROP_STRIDE)
        as_pack(object)->stride = g_value_get_int(value);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
}

static void raw10_pack_get_property(GObject* object, guint id, GValue* value, GParamSpec* spec)
{
    if (id == PROP_STRIDE)
        g_value_set_int(value, as_pack(object)->stride);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
}

static void raw10_pack_class_init(Raw10PackClass* klass)
{
    GObjectClass* object_class = G_OBJECT_CLASS(klass);
    GstElementClass* element_class = GST_ELEMENT_CLASS(klass);
    GstBaseTransformClass* transform_class = GST_BASE_TRANSFORM_CLASS(klass);

    object_class->set_property = raw10_pack_set_property;
    object_class->get_property = raw10_pack_get_property;
    g_object_class_install_property(
        object_class, PROP_STRIDE,
        g_param_spec_int("stride", "Stride", "Bytes per packed output row, 0 means width * 5 / 4", 0, G_MAXINT, 0,
                         static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                                  GST_PARAM_MUTABLE_READY)));

    gst_element_class_set_static_metadata(element_class, "RAW10 camera simulator", "Filter/Converter/Video",
                                          "Packs gray video to 10 bits but keeps the GRAY16_LE label", "raw10");
    gst_element_class_add_static_pad_template(element_class, &sink_template);
    gst_element_class_add_static_pad_template(element_class, &src_template);

    transform_class->set_caps = raw10_pack_set_caps;
    transform_class->transform_size = raw10_pack_transform_size;
    transform_class->transform = raw10_pack_transform;
}

static void raw10_pack_init(Raw10Pack* self)
{
    gst_video_info_init(&self->info);
}
