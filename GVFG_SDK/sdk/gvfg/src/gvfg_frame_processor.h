#pragma once

#include "gvfg_debug.h"

struct gvfg_frame_processor
{
    gvfg_status_t (*create)(void **);
    void (*destroy)(void *);
    gvfg_status_t (*process)(void *, const gvfg_frame_t &, gvfg_frame_t &,
                             bool &, gvfg_debug_osd_frame_timing_t *, uint8_t *,
                             bool *);
};

using gvfg_frame_processor_control = gvfg_status_t (*)(void *, const void *);

extern "C" GVFG_API gvfg_status_t gvfg_control_frame_processor(
    gvfg_handle handle, int channel, const gvfg_frame_processor *processor,
    bool create, gvfg_frame_processor_control control, const void *argument,
    const char *error);
