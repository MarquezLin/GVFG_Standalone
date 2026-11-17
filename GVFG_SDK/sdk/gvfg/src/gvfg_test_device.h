#pragma once

#include "gvfg_capture.h"

// Private interface compiled only into the capture-test runtime.
struct gvfg_test_device_t
{
    wchar_t interface_path[1024];
    wchar_t name[256];
};

extern "C"
{
    GVFG_API int gvfg_test_enumerate_devices(gvfg_test_device_t *devices, int capacity);
    GVFG_API gvfg_status_t gvfg_test_open_channel(gvfg_handle handle,
                                               const wchar_t *interface_path, int channel);
}
