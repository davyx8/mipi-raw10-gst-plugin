#include "raw10_element.h"

#define PACKAGE "raw10"

static gboolean plugin_init(GstPlugin* plugin)
{
    return GST_ELEMENT_REGISTER(raw10unpack, plugin) && GST_ELEMENT_REGISTER(raw10pack, plugin);
}

GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, raw10, "Packed 10-bit gray video", plugin_init, "1.0",
                  "unknown", "raw10", "raw10")
