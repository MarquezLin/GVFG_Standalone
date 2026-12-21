#pragma once

#include "gvfg_capture.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace gvfg::internal
{
    // Display names behind the gvfg_*_name() exports. Each returns a static
    // English string and "Unknown" for any value outside its enum.

    inline const char *event_type_name(int type)
    {
        switch (type)
        {
        case GVFG_EVENT_VIDEO_FORMAT_CHANGED:
            return "Video format changed";
        case GVFG_EVENT_VIDEO_INPUT_PLUGIN:
            return "Video input plugged in";
        case GVFG_EVENT_VIDEO_INPUT_UNPLUG:
            return "Video input unplugged";
        default:
            return "Unknown";
        }
    }

    inline const char *video_interface_name(int videoInterface)
    {
        switch (videoInterface)
        {
        case GVFG_INPUT_INTERFACE_SDI:
            return "SDI";
        case GVFG_INPUT_INTERFACE_HDMI:
            return "HDMI";
        default:
            return "Unknown";
        }
    }

    inline const char *scan_name(int scan)
    {
        switch (scan)
        {
        case GVFG_SCAN_PROGRESSIVE:
            return "Progressive";
        case GVFG_SCAN_INTERLACED:
            return "Interlaced";
        default:
            return "Unknown";
        }
    }

    inline const char *input_chroma_name(int chroma)
    {
        switch (chroma)
        {
        case GVFG_INPUT_CHROMA_RGB:
            return "RGB";
        case GVFG_INPUT_CHROMA_YUV_422:
            return "YUV 4:2:2";
        case GVFG_INPUT_CHROMA_YUV_444:
            return "YUV 4:4:4";
        case GVFG_INPUT_CHROMA_YUV_420:
            return "YUV 4:2:0";
        default:
            return "Unknown";
        }
    }

    inline const char *colorimetry_name(int colorimetry)
    {
        switch (colorimetry)
        {
        case GVFG_COLORIMETRY_BT601:
            return "BT.601";
        case GVFG_COLORIMETRY_BT709:
            return "BT.709";
        case GVFG_COLORIMETRY_BT2020:
            return "BT.2020";
        default:
            return "Unknown";
        }
    }

    inline const char *color_range_name(int range)
    {
        switch (range)
        {
        case GVFG_COLOR_RANGE_LIMITED:
            return "Limited";
        case GVFG_COLOR_RANGE_FULL:
            return "Full";
        default:
            return "Unknown";
        }
    }

    // Reads the low `digits` hexadecimal digits of `value` as a decimal number,
    // as the chip stores its version (0x20251203 is 2025-12-03). Returns false
    // if any of those digits is A-F or the higher digits are not zero.
    inline bool decode_hex_digits(uint32_t value, int digits, uint32_t &out)
    {
        if (digits < 8 && (value >> (4 * digits)) != 0)
            return false;
        uint32_t result = 0;
        for (int i = digits - 1; i >= 0; --i)
        {
            const uint32_t digit = (value >> (4 * i)) & 0xFu;
            if (digit > 9)
                return false;
            result = result * 10 + digit;
        }
        out = result;
        return true;
    }

    // Formats the chip version as "YYYY-MM-DD HH:MM:SS" into out[outSize].
    // Writes an empty string when either value is not a valid date or time.
    inline void format_chip_version(uint32_t versionDate, uint32_t versionTime,
                                    char *out, size_t outSize)
    {
        if (!out || outSize == 0)
            return;
        out[0] = '\0';

        uint32_t date = 0;
        uint32_t time = 0;
        if (!decode_hex_digits(versionDate, 8, date) || !decode_hex_digits(versionTime, 6, time))
            return;

        const uint32_t year = date / 10000;
        const uint32_t month = date / 100 % 100;
        const uint32_t day = date % 100;
        const uint32_t hour = time / 10000;
        const uint32_t minute = time / 100 % 100;
        const uint32_t second = time % 100;
        if (year == 0 || month < 1 || month > 12 || day < 1 || day > 31 ||
            hour > 23 || minute > 59 || second > 59)
            return;

        std::snprintf(out, outSize, "%04u-%02u-%02u %02u:%02u:%02u",
                      year, month, day, hour, minute, second);
    }
}
