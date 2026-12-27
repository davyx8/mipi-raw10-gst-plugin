#pragma once

#include <gst/gst.h>

#define RAW10_CAPS                                                                                                     \
    "video/x-raw, format=(string)GRAY16_LE, width=(int)[4, 16384, 4], height=(int)[1, 16384], "                        \
    "framerate=(fraction)[0/1, max]"

GST_ELEMENT_REGISTER_DECLARE(raw10unpack);
GST_ELEMENT_REGISTER_DECLARE(raw10pack);
