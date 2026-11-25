#pragma once

#include "gvfg_osd.h"
#include "gvfg_debug.h"

#include <memory>
#include <string>
#include <vector>

namespace gvfg::internal
{
class GpuOsdProcessor
{
public:
    GpuOsdProcessor();
    ~GpuOsdProcessor();

    gvfg_status_t configure(uint32_t index, const gvfg_channel_osd_config_t &config);
    gvfg_status_t clear(uint32_t index);
    gvfg_status_t setVisible(uint32_t index, int visible);
    // writableSource must equal source.data. Only the backend can grant this
    // writable SDK-owned storage, held until the caller releases the frame.
    // nullptr preserves the separate-output path used for driver zero-copy.
    gvfg_status_t process(const gvfg_frame_t &source,
                          std::vector<uint8_t> &destination,
                          int &destinationStride,
                          bool &applied,
                          gvfg_debug_osd_frame_timing_t *timing = nullptr,
                          uint8_t *writableSource = nullptr,
                          bool *inPlaceApplied = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
