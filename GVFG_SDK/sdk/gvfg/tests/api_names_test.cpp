// Unit test for the 4.1 name helpers and the chip version decoding behind
// gvfg_chip_info_t::version_name. Needs no capture hardware.

#include "gvfg_api_names.h"
#include "gvfg_playback.h"

#include <cstdio>
#include <cstring>

using namespace gvfg::internal;

// The capture and playback headers promise that these values match, so a
// captured frame's pixel_format can be passed to playback unchanged.
static_assert(GVFG_PIXFMT_YUY2 == GVFG_PREVIEW_PIXFMT_YUY2, "YUY2 must match between capture and playback");
static_assert(GVFG_PIXFMT_Y210 == GVFG_PREVIEW_PIXFMT_Y210, "Y210 must match between capture and playback");

static int g_fail = 0;

static void expect_str(const char *actual, const char *expected, const char *what)
{
    if (!actual || std::strcmp(actual, expected) != 0)
    {
        ++g_fail;
        std::printf("FAIL %s: got \"%s\", expected \"%s\"\n", what, actual ? actual : "(null)", expected);
    }
}

static void names()
{
    expect_str(event_type_name(GVFG_EVENT_VIDEO_FORMAT_CHANGED), "Video format changed", "event format");
    expect_str(event_type_name(GVFG_EVENT_VIDEO_INPUT_PLUGIN), "Video input plugged in", "event plugin");
    expect_str(event_type_name(GVFG_EVENT_VIDEO_INPUT_UNPLUG), "Video input unplugged", "event unplug");
    expect_str(event_type_name(GVFG_EVENT_UNKNOWN), "Unknown", "event unknown");
    expect_str(event_type_name(99), "Unknown", "event out of range");

    expect_str(video_interface_name(GVFG_INPUT_INTERFACE_SDI), "SDI", "interface SDI");
    expect_str(video_interface_name(GVFG_INPUT_INTERFACE_HDMI), "HDMI", "interface HDMI");
    expect_str(video_interface_name(-1), "Unknown", "interface out of range");

    expect_str(scan_name(GVFG_SCAN_PROGRESSIVE), "Progressive", "scan p");
    expect_str(scan_name(GVFG_SCAN_INTERLACED), "Interlaced", "scan i");
    expect_str(scan_name(GVFG_SCAN_UNKNOWN), "Unknown", "scan unknown");

    expect_str(input_chroma_name(GVFG_INPUT_CHROMA_RGB), "RGB", "chroma rgb");
    expect_str(input_chroma_name(GVFG_INPUT_CHROMA_YUV_422), "YUV 4:2:2", "chroma 422");
    expect_str(input_chroma_name(GVFG_INPUT_CHROMA_YUV_444), "YUV 4:4:4", "chroma 444");
    expect_str(input_chroma_name(GVFG_INPUT_CHROMA_YUV_420), "YUV 4:2:0", "chroma 420");
    expect_str(input_chroma_name(GVFG_INPUT_CHROMA_UNKNOWN), "Unknown", "chroma unknown");

    expect_str(colorimetry_name(GVFG_COLORIMETRY_BT601), "BT.601", "colorimetry 601");
    expect_str(colorimetry_name(GVFG_COLORIMETRY_BT709), "BT.709", "colorimetry 709");
    expect_str(colorimetry_name(GVFG_COLORIMETRY_BT2020), "BT.2020", "colorimetry 2020");
    expect_str(colorimetry_name(GVFG_COLORIMETRY_UNKNOWN), "Unknown", "colorimetry unknown");

    expect_str(color_range_name(GVFG_COLOR_RANGE_LIMITED), "Limited", "range limited");
    expect_str(color_range_name(GVFG_COLOR_RANGE_FULL), "Full", "range full");
    expect_str(color_range_name(GVFG_COLOR_RANGE_UNKNOWN), "Unknown", "range unknown");
}

static void chip_version(uint32_t date, uint32_t time, const char *expected)
{
    char out[sizeof(gvfg_chip_info_t{}.version_name)];
    std::memset(out, 'x', sizeof(out));
    format_chip_version(date, time, out, sizeof(out));
    char what[64];
    std::snprintf(what, sizeof(what), "chip %08X %06X", date, time);
    expect_str(out, expected, what);
}

static void chip_versions()
{
    chip_version(0x20251203, 0x143005, "2025-12-03 14:30:05");
    chip_version(0x20161115, 0x000000, "2016-11-15 00:00:00");
    chip_version(0x20240229, 0x235959, "2024-02-29 23:59:59");
    // Not a valid date or time: hex digits, out-of-range fields, zeros, extra digits.
    chip_version(0x2025120A, 0x143005, "");
    chip_version(0x20251303, 0x143005, "");
    chip_version(0x20251200, 0x143005, "");
    chip_version(0x20251203, 0x243005, "");
    chip_version(0x20251203, 0x146005, "");
    chip_version(0x20251203, 0x01143005, "");
    chip_version(0, 0, "");

    // A short buffer is truncated and stays terminated.
    char small[8];
    format_chip_version(0x20251203, 0x143005, small, sizeof(small));
    expect_str(small, "2025-12", "chip truncated");
}

int main()
{
    names();
    chip_versions();
    if (g_fail)
    {
        std::printf("%d check(s) failed\n", g_fail);
        return 1;
    }
    std::printf("api_names_test: all checks passed\n");
    return 0;
}
