#include "gvfg_osd.h"
#include "gvfg_osd_core.h"
#include "gvfg_gpu_osd.h"
#include "gvfg_frame_processor.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <vector>

namespace
{
struct OsdFrameProcessor
{
    gvfg::internal::GpuOsdProcessor gpu;
    std::vector<uint8_t> pixels;
};

const gvfg_frame_processor processor{
    [](void **context) -> gvfg_status_t {
        try
        {
            *context = new OsdFrameProcessor;
            return GVFG_OK;
        }
        catch (const std::bad_alloc &)
        {
            return GVFG_EIO;
        }
    },
    [](void *context) { delete static_cast<OsdFrameProcessor *>(context); },
    [](void *context, const gvfg_frame_t &source, gvfg_frame_t &output,
       bool &applied, gvfg_debug_osd_frame_timing_t *timing, uint8_t *writable,
       bool *inPlace) {
        auto &state = *static_cast<OsdFrameProcessor *>(context);
        int stride = 0;
        const auto status = state.gpu.process(source, state.pixels, stride, applied, timing,
                                               writable, inPlace);
        if (status == GVFG_OK && applied && !*inPlace)
        {
            output.data = state.pixels.data();
            output.data_size = state.pixels.size();
            output.row_stride_bytes = stride;
        }
        return status;
    }
};

struct SlotCommand
{
    uint32_t index;
    const gvfg_channel_osd_config_t *config;
    int visible;
};
}

extern "C"
{
    gvfg_status_t gvfg_get_osd_fonts(gvfg_osd_font_list_t *out_list)
    {
        if (!out_list)
            return GVFG_EINVAL;
        *out_list = {};
        const auto status = gvfg_osd_get_fonts(&out_list->count, &out_list->names);
        return status == GVFG_OSD_OK ? GVFG_OK : GVFG_EIO;
    }

    gvfg_status_t gvfg_measure_osd_text(const gvfg_channel_osd_config_t *config,
                                       uint32_t *out_width, uint32_t *out_height)
    {
        if (out_width) *out_width = 0;
        if (out_height) *out_height = 0;
        if (!config || !config->text || !out_width || !out_height)
            return GVFG_EINVAL;
        const size_t length = strnlen_s(config->text, GVFG_OSD_MAX_TEXT_CHARACTERS + 1u);
        if (length == 0 || length > GVFG_OSD_MAX_TEXT_CHARACTERS)
            return GVFG_EINVAL;
        try
        {
            gvfg_osd_handle rawHandle = nullptr;
            if (gvfg_osd_create(&rawHandle) != GVFG_OSD_OK)
                return GVFG_EIO;
            const std::unique_ptr<void, decltype(&gvfg_osd_destroy)> helper(rawHandle, &gvfg_osd_destroy);
            const auto status = gvfg_osd_measure(helper.get(), config->text,
                static_cast<uint32_t>(length), config->font_size_px, config->font_family,
                out_width, out_height);
            return status == GVFG_OSD_OK ? GVFG_OK :
                   status == GVFG_OSD_EINVAL ? GVFG_EINVAL : GVFG_EIO;
        }
        catch (...) { return GVFG_EIO; }
    }

    static gvfg_status_t renderOsdBgraTile(const gvfg_channel_osd_config_t *config,
                                          gvfg_osd_bitmap_t *out_bitmap,
                                          std::vector<uint8_t> &pixels)
    {
        if (!config || !config->text)
            return GVFG_EINVAL;
        const size_t length = strnlen_s(config->text, GVFG_OSD_MAX_TEXT_CHARACTERS + 1u);
        if (length == 0 || length > GVFG_OSD_MAX_TEXT_CHARACTERS)
            return GVFG_EINVAL;
        try
        {
            gvfg_osd_handle rawHandle = nullptr;
            if (gvfg_osd_create(&rawHandle) != GVFG_OSD_OK)
                return GVFG_EIO;
            const std::unique_ptr<void, decltype(&gvfg_osd_destroy)> helper(rawHandle, &gvfg_osd_destroy);
            uint32_t width = 0, height = 0;
            auto status = gvfg_osd_measure(helper.get(), config->text,
                static_cast<uint32_t>(length), config->font_size_px, config->font_family,
                &width, &height);
            if (status != GVFG_OSD_OK)
                return status == GVFG_OSD_EINVAL ? GVFG_EINVAL : GVFG_EIO;
            const uint64_t stride = static_cast<uint64_t>(width) * 4u;
            // WIC GetDataPointer reports its byte count as UINT.
            if (width > INT_MAX || height > INT_MAX || stride > UINT_MAX ||
                stride * height > UINT_MAX ||
                stride * height > (std::numeric_limits<size_t>::max)())
                return GVFG_EINVAL;
            pixels.resize(static_cast<size_t>(stride * height));
            gvfg_osd_config_t render{};
            render.struct_size = sizeof(render);
            render.width = width;
            render.height = height;
            render.text = config->text;
            render.font_family = config->font_family;
            render.text_length = static_cast<uint32_t>(length);
            render.font_size_px = config->font_size_px;
            render.color_rgb = config->color_rgb;
            status = gvfg_osd_render_bgra(helper.get(), &render, pixels.data(), pixels.size(),
                                          static_cast<uint32_t>(stride));
            if (status != GVFG_OSD_OK)
                return status == GVFG_OSD_EINVAL ? GVFG_EINVAL : GVFG_EIO;
            out_bitmap->data = pixels.data();
            out_bitmap->data_size = pixels.size();
            out_bitmap->width = width;
            out_bitmap->height = height;
            out_bitmap->stride = static_cast<uint32_t>(stride);
            return GVFG_OK;
        }
        catch (...) { return GVFG_EIO; }
    }

    gvfg_status_t gvfg_render_osd_frame_bgra(uint32_t video_width, uint32_t video_height,
                                            const gvfg_channel_osd_config_t *slot0,
                                            const gvfg_channel_osd_config_t *slot1,
                                            gvfg_osd_bitmap_t *out_bitmap)
    {
        thread_local std::vector<uint8_t> frame;
        frame.clear();
        if (!out_bitmap)
            return GVFG_EINVAL;
        *out_bitmap = {};
        const uint64_t stride = static_cast<uint64_t>(video_width) * 4u;
        if (!video_width || !video_height || stride > UINT32_MAX ||
            stride * video_height > UINT32_MAX ||
            stride * video_height > (std::numeric_limits<size_t>::max)())
            return GVFG_EINVAL;

        try
        {
            frame.assign(static_cast<size_t>(stride * video_height), 0);
            std::vector<uint8_t> tilePixels;
            for (const auto *slot : {slot0, slot1})
            {
                if (!slot)
                    continue;
                gvfg_osd_bitmap_t tile{};
                const auto status = renderOsdBgraTile(slot, &tile, tilePixels);
                if (status != GVFG_OK)
                    return status;
                if (tile.width > video_width || tile.height > video_height)
                    continue;

                const size_t x = std::clamp<int64_t>(slot->x, 0, video_width - tile.width);
                const size_t y = std::clamp<int64_t>(slot->y, 0, video_height - tile.height);
                for (uint32_t row = 0; row < tile.height; ++row)
                {
                    const auto *src = tile.data + static_cast<size_t>(row) * tile.stride;
                    auto *dst = frame.data() + (y + row) * static_cast<size_t>(stride) + x * 4u;
                    for (uint32_t col = 0; col < tile.width; ++col, src += 4, dst += 4)
                    {
                        if (!src[3])
                            continue;
                        // Both layers are premultiplied, including at glyph edges.
                        const unsigned remaining = 255u - src[3];
                        for (unsigned c = 0; c < 4; ++c)
                            dst[c] = static_cast<uint8_t>(src[c] + (dst[c] * remaining + 127u) / 255u);
                    }
                }
            }
            *out_bitmap = {frame.data(), frame.size(), video_width, video_height,
                           static_cast<uint32_t>(stride)};
            return GVFG_OK;
        }
        catch (...) { return GVFG_EIO; }
    }

    gvfg_status_t gvfg_set_channel_osd(gvfg_handle handle, int channel_index,
                                       uint32_t index, const gvfg_channel_osd_config_t *config)
    {
        if (!config || index >= GVFG_OSD_SLOT_COUNT)
            return gvfg_control_frame_processor(handle, channel_index, &processor, false,
                                                nullptr, nullptr, "OSD config or index is invalid");
        const SlotCommand command{index, config, 0};
        return gvfg_control_frame_processor(handle, channel_index, &processor, true,
            [](void *context, const void *argument) {
                const auto &slot = *static_cast<const SlotCommand *>(argument);
                return static_cast<OsdFrameProcessor *>(context)->gpu.configure(slot.index, *slot.config);
            }, &command, "Could not configure OSD slot");
    }

    gvfg_status_t gvfg_set_channel_osd_visible(gvfg_handle handle, int channel_index,
                                               uint32_t index, int visible)
    {
        if (index >= GVFG_OSD_SLOT_COUNT || (visible != 0 && visible != 1))
            return gvfg_control_frame_processor(handle, channel_index, &processor, false,
                                                nullptr, nullptr, "OSD index or visibility is invalid");
        const SlotCommand command{index, nullptr, visible};
        return gvfg_control_frame_processor(handle, channel_index, &processor, true,
            [](void *context, const void *argument) {
                const auto &slot = *static_cast<const SlotCommand *>(argument);
                return static_cast<OsdFrameProcessor *>(context)->gpu.setVisible(slot.index, slot.visible);
            }, &command, "Could not change OSD visibility");
    }

    gvfg_status_t gvfg_clear_channel_osd(gvfg_handle handle, int channel_index, uint32_t index)
    {
        if (index >= GVFG_OSD_SLOT_COUNT)
            return gvfg_control_frame_processor(handle, channel_index, &processor, false,
                                                nullptr, nullptr, "OSD index is invalid");
        return gvfg_control_frame_processor(handle, channel_index, &processor, false,
            [](void *context, const void *argument) {
                return static_cast<OsdFrameProcessor *>(context)->gpu.clear(*static_cast<const uint32_t *>(argument));
            }, &index, "Could not clear OSD slot");
    }
}
