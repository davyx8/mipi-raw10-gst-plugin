#include <cstdio>
#include <string>

#include <gst/gst.h>

static const int TEN_BIT_MASK = 0xFFC0;

static GstSample* pull(GstElement* sink)
{
    GstSample* sample = nullptr;
    g_signal_emit_by_name(sink, "pull-sample", &sample);
    return sample;
}

static gint64 wrong_pixels(GstSample* expected_sample, GstSample* actual_sample)
{
    GstBuffer* expected_buffer = gst_sample_get_buffer(expected_sample);
    GstBuffer* actual_buffer = gst_sample_get_buffer(actual_sample);
    GstMapInfo expected, actual;
    gst_buffer_map(expected_buffer, &expected, GST_MAP_READ);
    gst_buffer_map(actual_buffer, &actual, GST_MAP_READ);
    gint64 wrong = 0;
    if (expected.size != actual.size || GST_BUFFER_PTS(expected_buffer) != GST_BUFFER_PTS(actual_buffer)) {
        wrong = expected.size / sizeof(guint16);
    } else {
        const guint16* expected_pixels = reinterpret_cast<const guint16*>(expected.data);
        const guint16* actual_pixels = reinterpret_cast<const guint16*>(actual.data);
        for (gsize i = 0; i < expected.size / sizeof(guint16); i++)
            wrong += (expected_pixels[i] & TEN_BIT_MASK) != actual_pixels[i];
    }
    gst_buffer_unmap(expected_buffer, &expected);
    gst_buffer_unmap(actual_buffer, &actual);
    return wrong;
}

static bool video_survives(const char* pattern, int width, int height, int stride, int frames)
{
    std::string size = "width=" + std::to_string(width) + ",height=" + std::to_string(height);
    std::string stride_property = " stride=" + std::to_string(stride);
    std::string description = "videotestsrc num-buffers=" + std::to_string(frames) + " pattern=" + pattern +
                              " ! video/x-raw,format=GRAY16_LE,framerate=30/1," + size +
                              " ! tee name=t"
                              " t. ! queue ! appsink name=expected sync=false"
                              " t. ! queue ! raw10pack" +
                              stride_property + " ! raw10unpack" + stride_property +
                              " ! appsink name=actual sync=false";
    GError* error = nullptr;
    GstElement* pipeline = gst_parse_launch(description.c_str(), &error);
    if (error) {
        printf("FAIL %s\n", error->message);
        g_clear_error(&error);
        gst_clear_object(&pipeline);
        return false;
    }
    GstElement* expected_sink = gst_bin_get_by_name(GST_BIN(pipeline), "expected");
    GstElement* actual_sink = gst_bin_get_by_name(GST_BIN(pipeline), "actual");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);

    int compared = 0;
    gint64 wrong = 0;
    while (GstSample* expected = pull(expected_sink)) {
        GstSample* actual = pull(actual_sink);
        if (!actual) {
            gst_sample_unref(expected);
            break;
        }
        wrong += wrong_pixels(expected, actual);
        compared++;
        gst_sample_unref(expected);
        gst_sample_unref(actual);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(expected_sink);
    gst_object_unref(actual_sink);
    gst_object_unref(pipeline);

    bool passed = compared == frames && wrong == 0;
    printf("%s video %s %dx%d stride=%d frames=%d/%d wrong_pixels=%" G_GINT64_FORMAT "\n", passed ? "PASS" : "FAIL",
           pattern, width, height, stride, compared, frames, wrong);
    return passed;
}

int main(int argc, char** argv)
{
    gst_init(&argc, &argv);
    bool passed = video_survives("ball", 1920, 1080, 0, 300);
    passed &= video_survives("snow", 1920, 1080, 2432, 300);
    passed &= video_survives("smpte", 640, 480, 832, 100);
    passed &= video_survives("snow", 2000, 1125, 0, 100);
    return passed ? 0 : 1;
}
