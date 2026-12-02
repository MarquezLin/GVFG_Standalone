#pragma once

#include "gigabyte_device.h"
#include "gvfg_error_state.h"
#include "gvfgsdkapi.h"
#include "gvfg_capture.h"
#include "gvfg_debug.h"

#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gvfg::internal
{
    struct GigabyteAudioInfo
    {
        uint32_t sample_rate = 0;
        uint32_t channels = 0;
        uint32_t bits_per_sample = 0;
        uint32_t frame_bytes = 0;
    };

    using GigabyteEventCallback = void (*)(gvfg_event_type_t event, void *user);

    class GigabyteCaptureSession
    {
    public:
        explicit GigabyteCaptureSession(ChannelErrorState &errorState);
        GigabyteCaptureSession(const GigabyteCaptureSession &) = delete;
        GigabyteCaptureSession &operator=(const GigabyteCaptureSession &) = delete;
        ~GigabyteCaptureSession();

        gvfg_status_t open_device_index(size_t deviceIndex);
        gvfg_status_t open_device_path(const std::wstring &devicePath);
        const std::wstring &device_path() const { return device_path_; }
        gvfg_status_t close();
        gvfg_status_t set_channel(uint32_t channel);
        gvfg_status_t set_zero_copy_enabled(bool enabled);
        bool zero_copy_enabled() const { return zero_copy_enabled_; }
        gvfg_status_t set_audio_enabled(bool enabled);
        gvfg_status_t set_video_format(gvfg_pixel_format_t format);
        gvfg_status_t get_signal_status(gvfg_signal_status_t &out,
                                        bool verifyRequestedFormat);
        gvfg_status_t get_cached_signal_status(gvfg_signal_status_t &out) const;
        // Before start this queries the backend; while running it returns the
        // mode cached at start or by the last signal-event recovery.
        gvfg_status_t get_video_mode(gvfg_video_mode_t &out);
        // Never queries the backend; safe from the signal-event callback.
        gvfg_status_t get_cached_video_mode(gvfg_video_mode_t &out) const;
        gvfg_status_t get_device_capabilities(gvfg_debug_device_capabilities_t &out);
        gvfg_status_t get_sdi_info(gvfg_sdi_info_t &out);
        gvfg_status_t get_hdmi_audio_info(gvfg_hdmi_audio_info_t &out);
        gvfg_status_t get_hdmi_info(gvfg_hdmi_info_t &out);
        gvfg_status_t get_chip_info(gvfg_chip_info_t &out);
        gvfg_status_t set_user_led(bool on);
        gvfg_status_t get_audio_format(GigabyteAudioInfo &out);
        gvfg_status_t set_event_callback(GigabyteEventCallback callback, void *user);
        gvfg_status_t configure_stream();
        gvfg_status_t start_stream();
        gvfg_status_t stop_stream();
        gvfg_status_t wait_frame(uint32_t timeoutMs, gvfg_frame_t &out,
                                uint64_t *acquisitionBeginNs = nullptr);
        // Internal writable access only to the currently held SDK-owned copy.
        // Driver zero-copy buffers are never returned. Valid until release.
        uint8_t *writable_copy_frame_data(const gvfg_frame_t &frame);
        gvfg_status_t wait_audio(uint32_t timeoutMs, std::vector<uint8_t> &buffer,
                                 GigabyteAudioInfo &format);
        gvfg_status_t release_frame();
        void fill_debug_stats(gvfg_debug_backend_stats_t &out);
        gvfg_status_t debug_read_register(uint32_t offset, uint32_t &outValue);
        gvfg_status_t debug_write_register(uint32_t offset, uint32_t value);

    private:
        gvfg_status_t open_device(const GigabyteDevice &device);
        gvfg_status_t ensure_vendor_channel_open();
        void close_vendor_channel();
        void start_event_monitoring();
        void stop_event_monitoring();
        void event_thread_proc();
        void emit_event(gvfg_event_type_t type) const;
        void handle_signal_event(gvfg_event_type_t event);
        gvfg_status_t restart_stream_after_signal_change();
        gvfg_status_t reset_frame_events();
        gvfg_status_t wait_for_recovery(uint32_t timeoutMs);
        gvfg_status_t refresh_video_info();
        gvfg_status_t refresh_audio_info();
        // Rebuilds cached_mode_ from cached_signal_ plus the SDI or HDMI input
        // info. Call without holding state_mutex_ or capture_mutex_.
        void refresh_video_mode();
        gvfg_status_t from_vendor(GVFG_HRESULT result, const char *apiName);
        gvfg_status_t reject(gvfg_status_t status, const char *message) const;
        void record_get_frame_timing(double elapsedUs);

        ChannelErrorState &error_state_;
        std::wstring device_path_;
        HANDLE device_handle_ = INVALID_HANDLE_VALUE;
        PGVFG_CONTEXT context_ = nullptr;
        GVFG_VIDEO_CHN_EVENT events_{};
        HANDLE stop_event_ = nullptr;
        HANDLE recovery_event_ = nullptr;
        bool events_created_ = false;
        bool channel_open_ = false;
        bool video_info_valid_ = false;
        gvfg_status_t video_info_status_ = GVFG_ETIMEOUT;
        gvfg_status_t audio_info_status_ = GVFG_ETIMEOUT;
        uint64_t signal_generation_ = 0;
        bool format_change_pending_ = false;
        gvfg_pixel_format_t requested_video_format_ = GVFG_PIXFMT_UNKNOWN;
        bool audio_info_valid_ = false;
        gvfg_signal_status_t cached_signal_{};
        gvfg_video_mode_t cached_mode_{};
        GVFG_VIDEO_INFO video_info_{};
        GVFG_AUDIO_INFO audio_info_{};
        uint32_t channel_ = 0;
        bool configured_ = false;
        bool zero_copy_enabled_ = false;
        bool audio_enabled_ = false;
        bool driver_stream_running_ = false; // Protected by capture_mutex_ while open.
        std::atomic<bool> running_{false};
        std::atomic<bool> recovery_pending_{false};
        std::atomic<gvfg_status_t> recovery_status_{GVFG_OK};
        std::atomic<bool> monitoring_{false};
        std::thread event_thread_;
        mutable std::mutex callback_mutex_;
        GigabyteEventCallback event_callback_ = nullptr;
        void *event_callback_user_ = nullptr;
        mutable std::mutex state_mutex_;
        std::condition_variable recovery_cv_;
        std::mutex capture_mutex_;
        std::mutex input_info_mutex_;
        std::vector<uint8_t> copy_buffer_;
        bool frame_held_ = false;
        void *held_zero_copy_data_ = nullptr;
        uint64_t held_zero_copy_bytes_ = 0;
        uint64_t video_frames_from_lib_ = 0;
        uint64_t audio_frames_from_lib_ = 0;
        uint64_t video_dma_event_wakes_ = 0;
        uint64_t extra_video_event_wakes_ = 0;
        uint64_t audio_event_wakes_ = 0;
        uint64_t extra_audio_event_wakes_ = 0;
        uint64_t get_frame_timing_samples_ = 0;
        uint32_t get_frame_timing_window_samples_ = 0;
        double get_frame_timing_total_us_ = 0.0;
        double get_frame_timing_window_max_us_ = 0.0;
        double get_frame_timing_last_max300_us_ = 0.0;
        double get_frame_timing_lifetime_max_us_ = 0.0;
    };
}
