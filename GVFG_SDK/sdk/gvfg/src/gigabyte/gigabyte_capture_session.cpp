#include "gigabyte_capture_session.h"
#include "gigabyte_driver_extensions.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>

namespace
{
    constexpr uint32_t kFourccYuy2 = GVFG_MAKEFOURCC('Y', 'U', 'Y', '2');
    constexpr uint32_t kFourccYuyv = GVFG_MAKEFOURCC('Y', 'U', 'Y', 'V');
    constexpr uint32_t kFourccUyvy = GVFG_MAKEFOURCC('U', 'Y', 'V', 'Y');
    constexpr uint32_t kFourccY210 = GVFG_MAKEFOURCC('Y', '2', '1', '0');
    constexpr DWORD kVideoFormatChangeTimeoutMs = 1000;
    constexpr DWORD kVideoFormatSettleMs = 500;

    const char *hdmi_color_format_name(uint32_t code)
    {
        switch (code)
        {
        case GVFG_HDMI_CF_RGB: return "RGB";
        case GVFG_HDMI_CF_YUV_422: return "YUV 4:2:2";
        case GVFG_HDMI_CF_YUV_444: return "YUV 4:4:4";
        case GVFG_HDMI_CF_YUV_420: return "YUV 4:2:0";
        default: return "Unknown";
        }
    }

    const char *hdmi_color_space_name(uint32_t code)
    {
        switch (code)
        {
        case GVFG_HDMI_CS_DEFAULT_RGB: return "Default RGB";
        case GVFG_HDMI_CS_RGB: return "RGB";
        case GVFG_HDMI_CS_YUV_601: return "YUV 601";
        case GVFG_HDMI_CS_YUV_709: return "YUV 709";
        case GVFG_HDMI_CS_YCC_601: return "YCC 601";
        case GVFG_HDMI_CS_YCC_709: return "YCC 709";
        case GVFG_HDMI_CS_SYCC_601: return "sYCC 601";
        case GVFG_HDMI_CS_ADOBE_YCC_601: return "Adobe YCC 601";
        case GVFG_HDMI_CS_ADOBE_RGB: return "Adobe RGB";
        case GVFG_HDMI_CS_BT2020_YCC: return "BT.2020 YCC";
        case GVFG_HDMI_CS_BT2020_RGB: return "BT.2020 RGB";
        case GVFG_HDMI_CS_AUTO: return "Auto";
        case GVFG_HDMI_CS_LIM_RGB: return "RGB (Limited)";
        case GVFG_HDMI_CS_LIM_YUV_601: return "YUV 601 (Limited)";
        case GVFG_HDMI_CS_LIM_YUV_709: return "YUV 709 (Limited)";
        case GVFG_HDMI_CS_LIM_YCC_601: return "YCC 601 (Limited)";
        case GVFG_HDMI_CS_LIM_YCC_709: return "YCC 709 (Limited)";
        case GVFG_HDMI_CS_LIM_SYCC_601: return "sYCC 601 (Limited)";
        case GVFG_HDMI_CS_LIM_ADOBE_YCC_601: return "Adobe YCC 601 (Limited)";
        case GVFG_HDMI_CS_LIM_ADOBE_RGB: return "Adobe RGB (Limited)";
        case GVFG_HDMI_CS_LIM_BT2020_YCC: return "BT.2020 YCC (Limited)";
        case GVFG_HDMI_CS_LIM_BT2020_RGB: return "BT.2020 RGB (Limited)";
        default: return "Unknown";
        }
    }

    uint64_t monotonic_ns()
    {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
    }

    gvfg_pixel_format_t decode_fourcc(uint32_t fourcc)
    {
        if (fourcc == kFourccY210)
            return GVFG_PIXFMT_Y210;
        if (fourcc == kFourccYuy2 || fourcc == kFourccYuyv || fourcc == kFourccUyvy)
            return GVFG_PIXFMT_YUY2;
        return GVFG_PIXFMT_UNKNOWN;
    }

    uint32_t bit_depth(int format)
    {
        return format == GVFG_PIXFMT_Y210 ? 10u : format == GVFG_PIXFMT_YUY2 ? 8u
                                                                             : 0u;
    }

    void sdi_frame_rate(gvfg_sdi_fps_t fps, uint32_t &num, uint32_t &den)
    {
        num = 0;
        den = 0;
        switch (fps)
        {
        case GVFG_SDI_INPUT_FPS_23_98: num = 24000; den = 1001; break;
        case GVFG_SDI_INPUT_FPS_24: num = 24; den = 1; break;
        case GVFG_SDI_INPUT_FPS_47_95: num = 48000; den = 1001; break;
        case GVFG_SDI_INPUT_FPS_25: num = 25; den = 1; break;
        case GVFG_SDI_INPUT_FPS_29_97: num = 30000; den = 1001; break;
        case GVFG_SDI_INPUT_FPS_30: num = 30; den = 1; break;
        case GVFG_SDI_INPUT_FPS_48: num = 48; den = 1; break;
        case GVFG_SDI_INPUT_FPS_50: num = 50; den = 1; break;
        case GVFG_SDI_INPUT_FPS_59_94: num = 60000; den = 1001; break;
        case GVFG_SDI_INPUT_FPS_60: num = 60; den = 1; break;
        default: break;
        }
    }

    // SDI carries no colorimetry the backend decodes, so use the SMPTE
    // defaults for the raster: BT.709 for HD and above, BT.601 for SD.
    void apply_sdi_mode(const gvfg_sdi_info_t &sdi, gvfg_video_mode_t &mode)
    {
        if (!sdi.connected)
            return;
        sdi_frame_rate(sdi.fps, mode.frame_rate_num, mode.frame_rate_den);
        mode.scan = sdi.progressive ? GVFG_SCAN_PROGRESSIVE : GVFG_SCAN_INTERLACED;
        mode.chroma = GVFG_INPUT_CHROMA_YUV_422;
        if (mode.height >= 720)
            mode.colorimetry = GVFG_COLORIMETRY_BT709;
        else if (mode.height > 0)
            mode.colorimetry = GVFG_COLORIMETRY_BT601;
        mode.range = GVFG_COLOR_RANGE_LIMITED;
        mode.bit_depth = 10;
    }

    // HDMI color space codes (GVFG_HDMI_VIDEO_CS): bits 0-1 select RGB,
    // BT.601, BT.709 or the extended table in bits 2-4; bits 6-7 carry the
    // quantization range, whose meaning differs between RGB and YCbCr.
    void apply_hdmi_mode(const gvfg_hdmi_info_t &hdmi, gvfg_video_mode_t &mode)
    {
        if (!hdmi.connected)
            return;
        if (hdmi.fps != 0)
        {
            mode.frame_rate_num = hdmi.fps;
            mode.frame_rate_den = 1;
        }
        switch (hdmi.color_format)
        {
        case GVFG_HDMI_CF_RGB: mode.chroma = GVFG_INPUT_CHROMA_RGB; break;
        case GVFG_HDMI_CF_YUV_422: mode.chroma = GVFG_INPUT_CHROMA_YUV_422; break;
        case GVFG_HDMI_CF_YUV_444: mode.chroma = GVFG_INPUT_CHROMA_YUV_444; break;
        case GVFG_HDMI_CF_YUV_420: mode.chroma = GVFG_INPUT_CHROMA_YUV_420; break;
        default: break;
        }
        mode.bit_depth = hdmi.bit_depth;

        const uint32_t code = hdmi.color_space;
        if (code == GVFG_HDMI_CS_AUTO || code > 0xFFu)
            return;
        const uint32_t matrix = code & 0x3u;
        const uint32_t extended = (code >> 2) & 0x7u;
        const uint32_t quantization = (code >> 6) & 0x3u;
        if (matrix == 0)
        {
            mode.range = quantization == 2 ? GVFG_COLOR_RANGE_FULL
                         : quantization == 1 ? GVFG_COLOR_RANGE_LIMITED
                                             : GVFG_COLOR_RANGE_UNKNOWN;
            return;
        }
        mode.range = quantization == 1 ? GVFG_COLOR_RANGE_FULL : GVFG_COLOR_RANGE_LIMITED;
        if (matrix == 1)
            mode.colorimetry = GVFG_COLORIMETRY_BT601;
        else if (matrix == 2)
            mode.colorimetry = GVFG_COLORIMETRY_BT709;
        else if (extended == 0 || extended == 2 || extended == 3)
            mode.colorimetry = GVFG_COLORIMETRY_BT601; // xvYCC601, sYCC601, AdobeYCC601
        else if (extended == 1)
            mode.colorimetry = GVFG_COLORIMETRY_BT709; // xvYCC709
        else if (extended == 5 || extended == 6)
            mode.colorimetry = GVFG_COLORIMETRY_BT2020;
    }

}

namespace gvfg::internal
{
    GigabyteCaptureSession::GigabyteCaptureSession(ChannelErrorState &errorState)
        : error_state_(errorState)
    {
    }

    GigabyteCaptureSession::~GigabyteCaptureSession()
    {
        close();
    }

    gvfg_status_t GigabyteCaptureSession::open_device_index(size_t deviceIndex)
    {
        const auto devices = enumerate_gigabyte_devices();
        if (deviceIndex >= devices.size())
            return reject(GVFG_ENODEV, "Capture backend open rejected: device index is unavailable");
        return open_device(devices[deviceIndex]);
    }

    gvfg_status_t GigabyteCaptureSession::open_device_path(const std::wstring &devicePath)
    {
        if (devicePath.empty())
            return reject(GVFG_EINVAL, "Capture backend open rejected: device selection is invalid");
        close();
        device_path_ = devicePath;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::open_device(const GigabyteDevice &device)
    {
        close();
        device_path_ = device.interface_path;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::ensure_vendor_channel_open()
    {
        if (channel_open_)
            return GVFG_OK;
        if (device_path_.empty())
            return reject(GVFG_ESTATE, "Capture backend channel open rejected: no device is selected");

        device_handle_ = CreateFileW(device_path_.c_str(),
                                     GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (device_handle_ == INVALID_HANDLE_VALUE)
            return reject(GVFG_ENODEV, "Capture device open failed");

        const ULONG memoryMode = zero_copy_enabled_
                                     ? GVFG_VIDEO_FRAME_ZERO_COPY | GVFG_AUDIO_FRAME_BUF_COPY
                                     : GVFG_VIDEO_FRAME_BUF_COPY | GVFG_AUDIO_FRAME_BUF_COPY;
        gvfg_status_t status = from_vendor(
            GvfgOpenDev(device_handle_, &context_, memoryMode), "GvfgOpenDev");
        if (status != GVFG_OK)
        {
            CloseHandle(device_handle_);
            device_handle_ = INVALID_HANDLE_VALUE;
            context_ = nullptr;
            return status;
        }

        status = from_vendor(GvfgCreateEvents(&events_, audio_enabled_ ? FALSE : TRUE),
                             "GvfgCreateEvents");
        if (status != GVFG_OK)
        {
            GvfgCloseDev(&context_);
            CloseHandle(device_handle_);
            device_handle_ = INVALID_HANDLE_VALUE;
            return status;
        }
        events_created_ = true;

        stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop_event_)
        {
            close_vendor_channel();
            return reject(GVFG_EIO, "Capture cancellation event creation failed");
        }
        recovery_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!recovery_event_)
        {
            close_vendor_channel();
            return reject(GVFG_EIO, "Capture recovery event creation failed");
        }

        status = from_vendor(GvfgOpenVideoChn(context_, channel_, &events_),
                             "GvfgOpenVideoChn");
        if (status != GVFG_OK)
        {
            close_vendor_channel();
            return status;
        }
        channel_open_ = true;
        return GVFG_OK;
    }

    void GigabyteCaptureSession::close_vendor_channel()
    {
        if (channel_open_ && context_)
            GvfgCloseVideoChn(context_, channel_);
        channel_open_ = false;
        driver_stream_running_ = false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            video_info_valid_ = false;
            format_change_pending_ = false;
            requested_video_format_ = GVFG_PIXFMT_UNKNOWN;
            audio_info_valid_ = false;
            cached_signal_ = {};
            cached_signal_.channel = channel_;
            cached_mode_ = {};
            video_info_ = {};
            audio_info_ = {};
        }
        if (context_)
            GvfgCloseDev(&context_);
        if (events_created_)
            GvfgDestroyEvents(&events_);
        events_created_ = false;
        events_ = {};
        if (stop_event_)
            CloseHandle(stop_event_);
        stop_event_ = nullptr;
        if (recovery_event_)
            CloseHandle(recovery_event_);
        recovery_event_ = nullptr;
        if (device_handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(device_handle_);
        device_handle_ = INVALID_HANDLE_VALUE;
    }

    gvfg_status_t GigabyteCaptureSession::close()
    {
        stop_stream();
        close_vendor_channel();
        device_path_.clear();
        configured_ = false;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::set_channel(uint32_t channel)
    {
        if (channel > 1)
            return reject(GVFG_EINVAL, "Capture backend channel index is invalid");
        if (channel_open_)
            return reject(GVFG_ESTATE, "Capture backend channel is already open");
        channel_ = channel;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::set_zero_copy_enabled(bool enabled)
    {
        if (channel_open_ || running_)
            return reject(GVFG_ESTATE, "Capture frame memory mode is already fixed");
        zero_copy_enabled_ = enabled;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::set_audio_enabled(bool enabled)
    {
        if (running_)
            return reject(GVFG_ESTATE, "Capture audio mode cannot change while running");
        if (audio_enabled_ != enabled)
        {
            if (channel_open_)
                close_vendor_channel();
            std::lock_guard<std::mutex> lock(state_mutex_);
            audio_info_valid_ = false;
        }
        audio_enabled_ = enabled;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::set_video_format(gvfg_pixel_format_t format)
    {
        if (format != GVFG_PIXFMT_YUY2 && format != GVFG_PIXFMT_Y210)
            return reject(GVFG_EINVAL, "video format is invalid");
        if (running_)
            return reject(GVFG_ESTATE, "video format cannot change while capture is running");
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;

        const gvfg_status_t readStatus = refresh_video_info();
        if (readStatus != GVFG_OK)
            return readStatus;

        gvfg_pixel_format_t previousFormat = GVFG_PIXFMT_UNKNOWN;
        bool signalConnected = false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            previousFormat = requested_video_format_;
            signalConnected = cached_signal_.connected != 0;
            if (signalConnected && cached_signal_.pixel_format == format)
            {
                requested_video_format_ = format;
                format_change_pending_ = false;
                return GVFG_OK;
            }
        }

        if (!events_.hVideoFormatChangedEvent)
            return reject(GVFG_EIO, "Capture backend did not provide a video-format event");
#ifndef NDEBUG
        if (WaitForSingleObject(events_.hVideoFormatChangedEvent, 0) == WAIT_OBJECT_0)
            OutputDebugStringA("[GVFG] Received VIDEO_FORMAT_CHANGED (before format reset)\n");
#endif
        if (!ResetEvent(events_.hVideoFormatChangedEvent))
            return reject(GVFG_EIO, "Capture video-format event reset failed");

        const ULONG colorDepth = format == GVFG_PIXFMT_Y210
                                     ? GVFG_VIDEO_COLOR_DEPTH_10_BITS
                                     : GVFG_VIDEO_COLOR_DEPTH_8_BITS;
        const gvfg_status_t status = from_vendor(
            GvfgSetVideoColorDepth(context_, channel_, colorDepth), "GvfgSetVideoColorDepth");
        if (status != GVFG_OK)
            return status;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            requested_video_format_ = format;
            format_change_pending_ = true;
            video_info_valid_ = false;
        }
        // Without a locked input, verify the accepted request at start.
        if (!signalConnected)
            return GVFG_OK;

        gvfg_signal_status_t signal{};
        const gvfg_status_t verifyStatus = get_signal_status(signal, true);
        if (verifyStatus == GVFG_OK && signal.connected)
            return GVFG_OK;

        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            requested_video_format_ = previousFormat;
            format_change_pending_ = false;
        }
        if (verifyStatus != GVFG_OK)
            return verifyStatus;
        return reject(GVFG_ETIMEOUT, "Input signal lost while verifying capture video format");
    }

    gvfg_status_t GigabyteCaptureSession::refresh_video_info()
    {
        if (!context_)
            return reject(GVFG_ESTATE, "Capture video info requested before open");
        GVFG_VIDEO_INFO info{};
        gvfg_status_t status = GVFG_OK;
        {
            std::lock_guard<std::mutex> captureLock(capture_mutex_);
            status = from_vendor(GvfgGetVideoInfo(context_, channel_, &info), "GvfgGetVideoInfo");
        }
        if (status != GVFG_OK)
            return status;
        gvfg_signal_status_t signal{};
        signal.connected = info.VideoSignalLock != 0 ? 1 : 0;
        signal.channel = channel_;
        signal.width = info.Width;
        signal.height = info.Height;
        signal.pixel_format = decode_fourcc(info.Fourcc);
        signal.bit_depth = bit_depth(signal.pixel_format);
        signal.video_interface = static_cast<int>(info.VideoInterface);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cached_signal_ = signal;
            video_info_ = info;
            video_info_valid_ = true;
        }
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_signal_status(gvfg_signal_status_t &out,
                                                           bool verifyRequestedFormat)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        bool formatChangePending = false;
        gvfg_pixel_format_t requestedFormat = GVFG_PIXFMT_UNKNOWN;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            formatChangePending = format_change_pending_;
            requestedFormat = requested_video_format_;
        }

        if (formatChangePending)
        {
            if (!events_.hVideoFormatChangedEvent)
                return reject(GVFG_EIO, "Capture backend did not provide a video-format event");
            const DWORD wait = WaitForSingleObject(events_.hVideoFormatChangedEvent,
                                                   kVideoFormatChangeTimeoutMs);
#ifndef NDEBUG
            if (wait == WAIT_OBJECT_0)
                OutputDebugStringA("[GVFG] Received VIDEO_FORMAT_CHANGED\n");
#endif
            if (wait != WAIT_OBJECT_0 && wait != WAIT_TIMEOUT)
                return reject(GVFG_EIO, "Capture video-format event wait failed");
            if (wait == WAIT_OBJECT_0)
                Sleep(kVideoFormatSettleMs);
        }

        // The already-active color depth may not emit an event. Read the
        // hardware status even when the event wait times out.
        const gvfg_status_t status = refresh_video_info();
        if (status != GVFG_OK)
            return status;

        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (formatChangePending && requested_video_format_ == requestedFormat)
                format_change_pending_ = false;
            out = cached_signal_;
        }
        if ((formatChangePending || verifyRequestedFormat) && out.connected &&
            requestedFormat != GVFG_PIXFMT_UNKNOWN && out.pixel_format != requestedFormat)
        {
            char message[128]{};
            std::snprintf(message, sizeof(message),
                          "Capture channel %d expected %s, hardware reports %s",
                          static_cast<int>(channel_), gvfg_pixel_format_name(requestedFormat),
                          gvfg_pixel_format_name(static_cast<gvfg_pixel_format_t>(out.pixel_format)));
            return reject(GVFG_ETIMEOUT, message);
        }
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_device_capabilities(
        gvfg_debug_device_capabilities_t &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        GVFG_DEV_INFO info{};
        const gvfg_status_t status = from_vendor(GvfgGetDevInfo(context_, &info), "GvfgGetDevInfo");
        if (status != GVFG_OK)
            return status;
        out = {};
        out.video_channel_count = info.NumVideoChn;
        out.has_audio = info.HasAudio ? 1 : 0;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_hdmi_info(gvfg_hdmi_info_t &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;

        GVFG_HDMI_VIDEO_INPUT_INFO info{};
        {
            std::lock_guard<std::mutex> inputInfoLock(input_info_mutex_);
            const gvfg_status_t status = from_vendor(
                GvfgGetHdmiVideoInputInfo(context_, channel_, &info), "GvfgGetHdmiVideoInputInfo");
            if (status != GVFG_OK)
                return status;
        }

        out.connected = info.VideoSignalLock != 0;
        out.width = info.Width;
        out.height = info.Height;
        out.fps = info.Fps;
        out.color_format = info.ColorFormat;
        out.color_space = info.ColorSpace;
        out.bit_depth = info.BitsPerPixel;
        std::snprintf(out.fps_name, sizeof(out.fps_name), "%" PRIu32, out.fps);
        strncpy_s(out.color_format_name, hdmi_color_format_name(out.color_format), _TRUNCATE);
        strncpy_s(out.color_space_name, hdmi_color_space_name(out.color_space), _TRUNCATE);
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_hdmi_audio_info(gvfg_hdmi_audio_info_t &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;

        GVFG_HDMI_AUDIO_INPUT_INFO info{};
        {
            std::lock_guard<std::mutex> inputInfoLock(input_info_mutex_);
            const gvfg_status_t status = from_vendor(
                GvfgGetHdmiAudioInputInfo(context_, channel_, &info), "GvfgGetHdmiAudioInputInfo");
            if (status != GVFG_OK)
                return status;
        }

        out.connected = info.AudioSignalLock != 0;
        out.sample_frequency = info.SamplesPerSec;
        out.bits_per_sample = info.BitsPerSample;
        out.channels = info.Channels;
        out.format = info.Format;
        if (!out.connected)
            return GVFG_OK;

        // Indexed by GVFG_HDMI_AUDIO_SAMPLE_FREQ and GVFG_HDMI_AUDIO_FORMAT.
        constexpr const char *frequencies[] = {
            "32 kHz", "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz", "176.4 kHz",
            "192 kHz", "HBR", "From stream"
        };
        constexpr const char *formats[] = {
            "Unknown", "Linear PCM", "AC-3", "MPEG-1", "MP3", "MPEG-2", "AAC", "DTS",
            "ATRAC", "One Bit Audio", "Dolby Digital", "DTS-HD", "MAT", "DST", "WMA Pro"
        };
        const char *frequency = out.sample_frequency < sizeof(frequencies) / sizeof(frequencies[0])
                                    ? frequencies[out.sample_frequency] : "Unknown";
        const char *format = out.format < sizeof(formats) / sizeof(formats[0])
                                 ? formats[out.format] : "Unknown";
        if (out.format == GVFG_HDMI_AUD_FMT_COMPRESSED_AUDIO)
            format = "Compressed Audio";
        strncpy_s(out.sample_frequency_name, frequency, _TRUNCATE);
        strncpy_s(out.format_name, format, _TRUNCATE);
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_chip_info(gvfg_chip_info_t &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;

        GVFG_CHIP_INFO info{};
        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        const gvfg_status_t status = from_vendor(GvfgGetChipInfo(context_, &info), "GvfgGetChipInfo");
        if (status == GVFG_OK)
        {
            out.version_date = info.VerDate;
            out.version_time = info.VerTime;
        }
        return status;
    }

    gvfg_status_t GigabyteCaptureSession::set_user_led(bool on)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        return from_vendor(GvfgSetLed(context_, on ? 1u : 0u), "GvfgSetLed");
    }

    gvfg_status_t GigabyteCaptureSession::get_sdi_info(gvfg_sdi_info_t &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        std::lock_guard<std::mutex> inputInfoLock(input_info_mutex_);
        GVFG_SDI_VIDEO_INFO info{};
        const GVFG_HRESULT result = GvfgGetSdiVideoInputInfo(context_, channel_, &info);
        char debugMessage[256];
        std::snprintf(debugMessage, sizeof(debugMessage),
                      "[GVFG] GvfgGetSdiVideoInputInfo CH%" PRIu32
                      " returned 0x%08" PRIX32 " | VideoSignalLock=%" PRIu32
                      " | ErrorCount=%" PRIu32 "\n",
                      static_cast<uint32_t>(channel_), static_cast<uint32_t>(result),
                      static_cast<uint32_t>(info.VideoSignalLock),
                      static_cast<uint32_t>(info.ErrorCount));
        OutputDebugStringA(debugMessage);

        gvfg_status_t status = from_vendor(result, "GvfgGetSdiVideoInputInfo");
        if (status != GVFG_OK)
            return status;
        GVFG_SDI_VIDEO_INFO_STR text{};
        status = from_vendor(GvfgStringifySdiVideoInputInfo(context_, &info, &text),
                             "GvfgStringifySdiVideoInputInfo");
        if (status != GVFG_OK)
            return status;
        out = {};
        out.connected = info.VideoSignalLock ? 1 : 0;
        out.mode = static_cast<gvfg_sdi_mode_t>(info.Mode);
        out.resolution = static_cast<gvfg_sdi_resolution_t>(info.Resol);
        out.fps = static_cast<gvfg_sdi_fps_t>(info.Fps);
        out.progressive = info.Progressive ? 1 : 0;
        out.level_b = info.LevelB ? 1 : 0;
        out.st352_payload = info.St352Payload;
        out.error_count = info.ErrorCount;
        strncpy_s(out.signal_lock_name, text.VideoSignalLock, _TRUNCATE);
        strncpy_s(out.mode_name, text.Mode, _TRUNCATE);
        strncpy_s(out.resolution_name, text.Resol, _TRUNCATE);
        strncpy_s(out.fps_name, text.Fps, _TRUNCATE);
        strncpy_s(out.scan_name, text.Progressive, _TRUNCATE);
        strncpy_s(out.st352_format_name, text.St352PayloadByte0Fmt, _TRUNCATE);
        strncpy_s(out.st352_fps_name, text.St352PayloadByte1Fps, _TRUNCATE);
        strncpy_s(out.st352_chroma_name, text.St352PayloadByte2Chroma, _TRUNCATE);
        strncpy_s(out.st352_bit_depth_name, text.St352PayloadByte3BitDepth, _TRUNCATE);
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_audio_format(GigabyteAudioInfo &out)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        if (!running_)
        {
            const gvfg_status_t status = refresh_audio_info();
            if (status != GVFG_OK)
                return status;
        }
        std::lock_guard<std::mutex> lock(state_mutex_);
        out = {};
        if (recovery_pending_)
            return GVFG_ETIMEOUT;
        if (!audio_info_valid_)
            return audio_info_status_;
        out.sample_rate = audio_info_.SamplesPerSec;
        out.channels = audio_info_.Channels;
        out.bits_per_sample = audio_info_.BitsPerSample;
        out.frame_bytes = audio_info_.cbBufSize;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::refresh_audio_info()
    {
        GVFG_AUDIO_INFO info{};
        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        const gvfg_status_t status = from_vendor(
            GvfgGetAudioInfo(context_, channel_, &info), "GvfgGetAudioInfo");
        std::lock_guard<std::mutex> lock(state_mutex_);
        audio_info_ = {};
        audio_info_status_ = status;
        audio_info_valid_ = status == GVFG_OK && info.cbBufSize && info.SamplesPerSec &&
                            info.Channels && info.BitsPerSample;
        if (audio_info_valid_)
            audio_info_ = info;
        else if (status == GVFG_OK)
            audio_info_status_ = reject(GVFG_ETIMEOUT, "Capture audio format is unavailable");
        return audio_info_status_;
    }

    gvfg_status_t GigabyteCaptureSession::set_event_callback(
        GigabyteEventCallback callback, void *user)
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        event_callback_ = callback;
        event_callback_user_ = user;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::configure_stream()
    {
        if (running_)
            return reject(GVFG_ESTATE, "Capture stream is already running");
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        const gvfg_status_t status = reset_frame_events();
        configured_ = status == GVFG_OK;
        if (configured_)
            refresh_video_mode();
        return status;
    }

    void GigabyteCaptureSession::refresh_video_mode()
    {
        gvfg_signal_status_t signal{};
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            signal = cached_signal_;
        }

        gvfg_video_mode_t mode{};
        mode.connected = signal.connected ? 1 : 0;
        mode.video_interface = signal.video_interface;
        if (signal.connected)
        {
            mode.width = signal.width > 0 ? static_cast<uint32_t>(signal.width) : 0u;
            mode.height = signal.height > 0 ? static_cast<uint32_t>(signal.height) : 0u;
            // A failed input-info query leaves the rate and color fields
            // unknown; it does not fail capture.
            if (signal.video_interface == GVFG_INPUT_INTERFACE_HDMI)
            {
                gvfg_hdmi_info_t hdmi{};
                if (get_hdmi_info(hdmi) == GVFG_OK)
                    apply_hdmi_mode(hdmi, mode);
            }
            else
            {
                gvfg_sdi_info_t sdi{};
                if (get_sdi_info(sdi) == GVFG_OK)
                    apply_sdi_mode(sdi, mode);
            }
        }

        std::lock_guard<std::mutex> lock(state_mutex_);
        cached_mode_ = mode;
    }

    gvfg_status_t GigabyteCaptureSession::get_video_mode(gvfg_video_mode_t &out)
    {
        out = {};
        if (!running_)
        {
            gvfg_signal_status_t signal{};
            const gvfg_status_t status = get_signal_status(signal, false);
            if (status != GVFG_OK)
                return status;
            refresh_video_mode();
        }
        return get_cached_video_mode(out);
    }

    gvfg_status_t GigabyteCaptureSession::get_cached_video_mode(gvfg_video_mode_t &out) const
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        out = {};
        if (recovery_pending_)
            return GVFG_ETIMEOUT;
        if (!video_info_valid_)
            return video_info_status_;
        out = cached_mode_;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::reset_frame_events()
    {
        // Preserve format and input events for the monitor.
        for (HANDLE frameEvent : {events_.hVideoFrameInEvent, events_.hVideoExtraFrame,
                                  events_.hAudioFrameInEvent, events_.hAudioExtraFrame})
        {
            if (frameEvent && !ResetEvent(frameEvent))
                return reject(GVFG_EIO, "Capture frame event reset failed");
        }
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::start_stream()
    {
        if (running_)
            return GVFG_OK;
        if (!configured_)
            return reject(GVFG_ESTATE, "Capture stream has not been configured");
        ResetEvent(stop_event_);
        ResetEvent(recovery_event_);
        recovery_pending_ = false;
        recovery_status_ = GVFG_OK;
        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        const gvfg_status_t status = from_vendor(GvfgStartCapture(context_, channel_),
                                                 "GvfgStartCapture");
        if (status != GVFG_OK)
            return status;
        driver_stream_running_ = true;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            frame_held_ = false;
            held_zero_copy_data_ = nullptr;
            held_zero_copy_bytes_ = 0;
        }
        running_ = true;
        start_event_monitoring();
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::stop_stream()
    {
        const bool wasRunning = running_.exchange(false);
        recovery_pending_ = false;
        recovery_status_ = GVFG_OK;
        if (stop_event_)
            SetEvent(stop_event_);
        if (recovery_event_)
            SetEvent(recovery_event_);

        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            frame_held_ = false;
            held_zero_copy_data_ = nullptr;
            held_zero_copy_bytes_ = 0;
        }
        recovery_cv_.notify_all();
        stop_event_monitoring();
        gvfg_status_t result = GVFG_OK;
        if (wasRunning && channel_open_ && context_)
        {
            std::lock_guard<std::mutex> captureLock(capture_mutex_);
            const gvfg_status_t stopStatus = driver_stream_running_
                ? from_vendor(GvfgStopCapture(context_, channel_), "GvfgStopCapture")
                : GVFG_OK;
            if (result == GVFG_OK)
                result = stopStatus;
            if (stopStatus == GVFG_OK)
            {
                driver_stream_running_ = false;
#ifndef NDEBUG
                if (events_.hVideoFormatChangedEvent &&
                    WaitForSingleObject(events_.hVideoFormatChangedEvent, 0) == WAIT_OBJECT_0)
                    OutputDebugStringA("[GVFG] Received VIDEO_FORMAT_CHANGED (before stop reset)\n");
#endif
                const gvfg_status_t resetStatus = from_vendor(GvfgResetEvents(&events_),
                                                              "GvfgResetEvents");
                if (result == GVFG_OK)
                    result = resetStatus;
            }
        }
        return result;
    }

    gvfg_status_t GigabyteCaptureSession::wait_frame(uint32_t timeoutMs, gvfg_frame_t &out,
                                                    uint64_t *acquisitionBeginNs)
    {
        out = {};
        if (acquisitionBeginNs)
            *acquisitionBeginNs = 0;
        if (!running_ || !context_)
            return reject(GVFG_ESTATE, "Capture frame read rejected: stream is not running");
        uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            generation = signal_generation_;
            if (frame_held_)
                return reject(GVFG_ESTATE, "Capture frame read rejected: previous frame is held");
            if (!recovery_pending_ && !video_info_valid_ && video_info_status_ != GVFG_ETIMEOUT)
                return video_info_status_;
        }

        std::array<HANDLE, 4> handles{stop_event_, recovery_event_,
                                      events_.hVideoFrameInEvent, events_.hVideoExtraFrame};
        const DWORD count = handles[3] ? 4u : 3u;
        if (!handles[2])
            return reject(GVFG_EIO, "Capture backend did not provide a video-frame event");
        const DWORD waitMs = timeoutMs == UINT32_MAX ? INFINITE : timeoutMs;
        const DWORD wait = WaitForMultipleObjects(count, handles.data(), FALSE, waitMs);
        if (wait == WAIT_TIMEOUT)
            return GVFG_ETIMEOUT;
        if (wait == WAIT_OBJECT_0)
            return GVFG_ESTATE;
        if (wait == WAIT_OBJECT_0 + 1)
            return wait_for_recovery(timeoutMs);
        if (wait != WAIT_OBJECT_0 + 2 && wait != WAIT_OBJECT_0 + 3)
            return reject(GVFG_EIO, "Capture video event wait failed");
        // The frame event is ready. Start before buffer preparation, vendor
        // retrieval/copy and their locks, but after waiting for a new frame.
        if (acquisitionBeginNs)
            *acquisitionBeginNs = monotonic_ns();
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (wait == WAIT_OBJECT_0 + 2)
                ++video_dma_event_wakes_;
            else
                ++extra_video_event_wakes_;
        }

        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        gvfg_signal_status_t signal{};
        gvfg_video_mode_t mode{};
        size_t bytes = 0;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (!running_)
                return GVFG_ESTATE;
            if (recovery_pending_ || generation != signal_generation_)
                return GVFG_ETIMEOUT;
            if (!video_info_valid_)
                return video_info_status_;
            // Snapshot under the generation check: a signal event during the
            // vendor read below must not change this frame's metadata.
            signal = cached_signal_;
            mode = cached_mode_;
            bytes = video_info_.cbBufSize;
        }
        if (!signal.connected || signal.width == 0 || signal.height == 0)
            return GVFG_ETIMEOUT;

        const void *data = nullptr;
        void *zeroCopyData = nullptr;
        gvfg_status_t status = GVFG_OK;
        if (zero_copy_enabled_)
        {
            void *buffer = nullptr;
            const auto begin = std::chrono::steady_clock::now();
            status = from_vendor(GvfgGetVideoFrameZeroCopy(context_, channel_, &buffer),
                                 "GvfgGetVideoFrameZeroCopy");
            const auto end = std::chrono::steady_clock::now();
            record_get_frame_timing(std::chrono::duration<double, std::micro>(end - begin).count());
            data = buffer;
            zeroCopyData = buffer;
        }
        else
        {
            if (copy_buffer_.size() != bytes)
                copy_buffer_.assign(bytes, 0);
            const auto begin = std::chrono::steady_clock::now();
            status = from_vendor(GvfgGetVideoFrame(context_, channel_, copy_buffer_.data(),
                                                   static_cast<ULONG>(copy_buffer_.size())),
                                 "GvfgGetVideoFrame");
            const auto end = std::chrono::steady_clock::now();
            record_get_frame_timing(std::chrono::duration<double, std::micro>(end - begin).count());
            data = copy_buffer_.data();
        }
        if (status != GVFG_OK)
            return status;
        if (!data || bytes == 0)
            return reject(GVFG_EIO, "Capture backend returned an invalid video frame");

        std::lock_guard<std::mutex> lock(state_mutex_);
        out.data = data;
        out.data_size = bytes;
        out.frame_id = 0;
        out.timestamp_ns = monotonic_ns();
        out.width = signal.width;
        out.height = signal.height;
        out.row_stride_bytes = static_cast<int>(bytes / signal.height);
        out.pixel_format = signal.pixel_format;
        out.bit_depth = signal.bit_depth;
        out.frame_rate_num = mode.frame_rate_num;
        out.frame_rate_den = mode.frame_rate_den;
        out.scan = mode.scan;
        ++video_frames_from_lib_;
        frame_held_ = true;
        held_zero_copy_data_ = zeroCopyData;
        held_zero_copy_bytes_ = zeroCopyData ? bytes : 0;
        return GVFG_OK;
    }

    uint8_t *GigabyteCaptureSession::writable_copy_frame_data(const gvfg_frame_t &frame)
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (zero_copy_enabled_ || !frame_held_ || copy_buffer_.empty() ||
            frame.data != copy_buffer_.data() || frame.data_size != copy_buffer_.size())
            return nullptr;
        return copy_buffer_.data();
    }

    gvfg_status_t GigabyteCaptureSession::release_frame()
    {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (!frame_held_)
                return reject(GVFG_ESTATE, "Capture frame release rejected: no frame is held");
            // Current GigabyteLib zero-copy contract requires no per-frame release call.
            frame_held_ = false;
            held_zero_copy_data_ = nullptr;
            held_zero_copy_bytes_ = 0;
        }
        recovery_cv_.notify_all();
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::get_cached_signal_status(gvfg_signal_status_t &out) const
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        out = {};
        if (recovery_pending_)
            return GVFG_ETIMEOUT;
        if (!video_info_valid_)
            return video_info_status_;
        out = cached_signal_;
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::wait_audio(
        uint32_t timeoutMs, std::vector<uint8_t> &buffer, GigabyteAudioInfo &format)
    {
        format = {};
        if (!running_ || !audio_enabled_)
            return reject(GVFG_ESTATE, "Capture audio read rejected");
        uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            generation = signal_generation_;
            if (!recovery_pending_ && !audio_info_valid_ && audio_info_status_ != GVFG_ETIMEOUT)
                return audio_info_status_;
        }
        if (!events_.hAudioFrameInEvent)
            return reject(GVFG_EIO, "Capture backend did not provide an audio-frame event");

        std::array<HANDLE, 4> handles{stop_event_, recovery_event_,
                                      events_.hAudioFrameInEvent, events_.hAudioExtraFrame};
        const DWORD count = handles[3] ? 4u : 3u;
        const DWORD waitMs = timeoutMs == UINT32_MAX ? INFINITE : timeoutMs;
        const DWORD wait = WaitForMultipleObjects(count, handles.data(), FALSE, waitMs);
        if (wait == WAIT_TIMEOUT)
            return GVFG_ETIMEOUT;
        if (wait == WAIT_OBJECT_0)
            return GVFG_ESTATE;
        if (wait == WAIT_OBJECT_0 + 1)
            return wait_for_recovery(timeoutMs);
        if (wait != WAIT_OBJECT_0 + 2 && wait != WAIT_OBJECT_0 + 3)
            return reject(GVFG_EIO, "Capture audio event wait failed");
        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (!running_)
                return GVFG_ESTATE;
            if (recovery_pending_ || generation != signal_generation_)
                return GVFG_ETIMEOUT;
            if (!audio_info_valid_)
                return audio_info_status_;
            format.sample_rate = audio_info_.SamplesPerSec;
            format.channels = audio_info_.Channels;
            format.bits_per_sample = audio_info_.BitsPerSample;
            format.frame_bytes = audio_info_.cbBufSize;
            if (wait == WAIT_OBJECT_0 + 2)
                ++audio_event_wakes_;
            else
                ++extra_audio_event_wakes_;
        }
        buffer.resize(format.frame_bytes);
        const gvfg_status_t status = from_vendor(
            GvfgGetAudioFrame(context_, channel_, buffer.data(), format.frame_bytes),
            "GvfgGetAudioFrame");
        if (status != GVFG_OK)
            return status;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            ++audio_frames_from_lib_;
        }
        return GVFG_OK;
    }

    void GigabyteCaptureSession::start_event_monitoring()
    {
        if (monitoring_)
            return;
        monitoring_ = true;
        event_thread_ = std::thread(&GigabyteCaptureSession::event_thread_proc, this);
    }

    void GigabyteCaptureSession::stop_event_monitoring()
    {
        monitoring_ = false;
        if (stop_event_)
            SetEvent(stop_event_);
        if (event_thread_.joinable())
            event_thread_.join();
    }

    void GigabyteCaptureSession::event_thread_proc()
    {
        const std::array<HANDLE, 4> handles{stop_event_, events_.hVideoFormatChangedEvent,
                                            events_.hVideoInputPluginEvent, events_.hVideoInputUnplugEvent};
        while (monitoring_)
        {
            std::array<HANDLE, 4> active{};
            std::array<int, 4> kinds{};
            DWORD count = 0;
            for (int i = 0; i < 4; ++i)
            {
                if (handles[static_cast<size_t>(i)])
                {
                    active[count] = handles[static_cast<size_t>(i)];
                    kinds[count] = i;
                    ++count;
                }
            }
            if (count == 0)
                return;
            const DWORD wait = WaitForMultipleObjects(count, active.data(), FALSE, INFINITE);
            if (wait < WAIT_OBJECT_0 || wait >= WAIT_OBJECT_0 + count)
                return;
            const int kind = kinds[wait - WAIT_OBJECT_0];
            if (kind == 0 || !monitoring_)
                return;
            constexpr std::array<gvfg_event_type_t, 3> signalEvents{
                GVFG_EVENT_VIDEO_FORMAT_CHANGED, GVFG_EVENT_VIDEO_INPUT_PLUGIN,
                GVFG_EVENT_VIDEO_INPUT_UNPLUG};
            handle_signal_event(signalEvents[static_cast<size_t>(kind - 1)]);
        }
    }

    void GigabyteCaptureSession::emit_event(gvfg_event_type_t type) const
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        if (event_callback_)
            event_callback_(type, event_callback_user_);
    }

    void GigabyteCaptureSession::fill_debug_stats(gvfg_debug_backend_stats_t &out)
    {
        out.audio_frame_event_valid = events_.hAudioFrameInEvent ? 1 : 0;
        out.audio_extra_event_valid = events_.hAudioExtraFrame ? 1 : 0;
        out.audio_enabled = audio_enabled_ ? 1 : 0;
        out.stream_running = running_ ? 1 : 0;
        out.audio_driver_frame_count = 0;
        out.audio_driver_frame_count_valid = 0;
        if (context_ && channel_open_)
        {
            GVFG_AUDIO_INFO liveAudioInfo{};
            std::lock_guard<std::mutex> captureLock(capture_mutex_);
            if (GvfgGetAudioInfo(context_, channel_, &liveAudioInfo) == GVFG_HRESULT_OK)
            {
                out.audio_driver_frame_count = liveAudioInfo.FrameCount;
                out.audio_driver_frame_count_valid = 1;
            }
        }

        std::lock_guard<std::mutex> lock(state_mutex_);
        out.video_dma_event_wakes = video_dma_event_wakes_;
        out.extra_video_event_wakes = extra_video_event_wakes_;
        out.video_frames_from_lib = video_frames_from_lib_;
        out.audio_dma_event_wakes = audio_event_wakes_;
        out.extra_audio_event_wakes = extra_audio_event_wakes_;
        out.audio_frames_from_lib = audio_frames_from_lib_;
        out.get_frame_timing_samples = get_frame_timing_samples_;
        out.get_frame_timing_average_us = get_frame_timing_samples_
                                              ? get_frame_timing_total_us_ / static_cast<double>(get_frame_timing_samples_)
                                              : 0.0;
        out.get_frame_timing_max300_us = get_frame_timing_last_max300_us_;
        out.get_frame_timing_max_us = get_frame_timing_lifetime_max_us_;
        const ChannelErrorState::VendorDetail vendorDetail = error_state_.vendor_detail();
        out.last_vendor_error_code = vendorDetail.code;
        strncpy_s(out.last_vendor_api, vendorDetail.api.c_str(), _TRUNCATE);
        strncpy_s(out.last_vendor_error_name, vendorDetail.name.c_str(), _TRUNCATE);
    }

    gvfg_status_t GigabyteCaptureSession::debug_read_register(uint32_t offset, uint32_t &outValue)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        if (!gigabyte_read_register(device_handle_, offset, outValue))
            return reject(GVFG_EIO,
                          "GigabyteLib gap: driver extension register read failed");
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::debug_write_register(uint32_t offset, uint32_t value)
    {
        const gvfg_status_t openStatus = ensure_vendor_channel_open();
        if (openStatus != GVFG_OK)
            return openStatus;
        if (!gigabyte_write_register(device_handle_, offset, value))
            return reject(GVFG_EIO,
                          "GigabyteLib gap: driver extension register write failed");
        return GVFG_OK;
    }

    gvfg_status_t GigabyteCaptureSession::from_vendor(GVFG_HRESULT result, const char *apiName)
    {
        if (result == GVFG_HRESULT_OK)
            return GVFG_OK;

        const char *name = "GVFG_HRESULT_UNKNOWN";
        gvfg_status_t status = GVFG_EIO;
        switch (result)
        {
        case GVFG_HRESULT_ERROR:
            name = "GVFG_HRESULT_ERROR";
            break;
        case GVFG_HRESULT_DEV_ERROR:
            name = "GVFG_HRESULT_DEV_ERROR";
            break;
        case GVFG_HRESULT_DEV_BUSY:
            name = "GVFG_HRESULT_DEV_BUSY";
            status = GVFG_EBUSY;
            break;
        case GVFG_HRESULT_VIDEO_CHN_ERROR:
            name = "GVFG_HRESULT_VIDEO_CHN_ERROR";
            break;
        case GVFG_HRESULT_CONTEXT_ERROR:
            name = "GVFG_HRESULT_CONTEXT_ERROR";
            status = GVFG_ESTATE;
            break;
        case GVFG_HRESULT_VIDEO_CHN_INVALID:
            name = "GVFG_HRESULT_VIDEO_CHN_INVALID";
            status = GVFG_EINVAL;
            break;
        case GVFG_HRESULT_API_ERROR:
            name = "GVFG_HRESULT_API_ERROR";
            break;
        default:
            break;
        }

        const char *message = "Capture backend operation failed";
        switch (status)
        {
        case GVFG_EBUSY:
            message = "Capture backend is busy";
            break;
        case GVFG_ESTATE:
            message = "Capture backend is in an invalid state";
            break;
        case GVFG_EINVAL:
            message = "Capture backend rejected the channel";
            break;
        default:
            break;
        }
        error_state_.set_vendor(message,
                                static_cast<int32_t>(result),
                                apiName ? apiName : "Unknown",
                                name);
        return status;
    }

    void GigabyteCaptureSession::handle_signal_event(gvfg_event_type_t event)
    {
        const bool unplugged = event == GVFG_EVENT_VIDEO_INPUT_UNPLUG;
        GVFG_VIDEO_INFO previousVideo{};
        GVFG_AUDIO_INFO previousAudio{};
        bool previousVideoValid = false;
        bool previousAudioValid = false;
        {
            std::lock_guard<std::mutex> captureLock(capture_mutex_);
            std::lock_guard<std::mutex> stateLock(state_mutex_);
            if (!running_)
                return;
            ++signal_generation_;
            previousVideo = video_info_;
            previousAudio = audio_info_;
            previousVideoValid = video_info_valid_;
            previousAudioValid = audio_info_valid_;
            cached_signal_ = {};
            cached_signal_.channel = channel_;
            cached_mode_ = {};
            video_info_ = {};
            audio_info_ = {};
            video_info_valid_ = unplugged;
            audio_info_valid_ = false;
            video_info_status_ = GVFG_ETIMEOUT;
            audio_info_status_ = GVFG_ETIMEOUT;
            recovery_status_ = GVFG_OK;
            recovery_pending_ = !unplugged;
            if (recovery_pending_)
                SetEvent(recovery_event_);
        }

        if (!unplugged)
        {
            gvfg_signal_status_t signal{};
            gvfg_status_t status = get_signal_status(signal, true);
            if (status == GVFG_OK && !signal.connected)
                status = reject(GVFG_ETIMEOUT, "Input signal is not locked during capture recovery");

            gvfg_status_t audioStatus = GVFG_OK;
            if (status == GVFG_OK && audio_enabled_)
                audioStatus = refresh_audio_info();

            bool restart = event == GVFG_EVENT_VIDEO_INPUT_PLUGIN || !previousVideoValid;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                restart = restart || previousVideo.Fourcc != video_info_.Fourcc ||
                          previousVideo.Width != video_info_.Width ||
                          previousVideo.Height != video_info_.Height ||
                          previousVideo.cbBufSize != video_info_.cbBufSize ||
                          previousVideo.VideoSignalLock != video_info_.VideoSignalLock ||
                          (audio_enabled_ && audio_info_valid_ &&
                           (!previousAudioValid ||
                            previousAudio.SamplesPerSec != audio_info_.SamplesPerSec ||
                            previousAudio.Channels != audio_info_.Channels ||
                            previousAudio.BitsPerSample != audio_info_.BitsPerSample ||
                            previousAudio.cbBufSize != audio_info_.cbBufSize));
            }

            if (status == GVFG_OK && restart)
            {
                status = restart_stream_after_signal_change();
                if (status == GVFG_OK)
                    status = get_signal_status(signal, true);
                if (status == GVFG_OK && !signal.connected)
                    status = reject(GVFG_ETIMEOUT, "Input signal lost after capture restarted");
                if (status == GVFG_OK && audio_enabled_)
                    audioStatus = refresh_audio_info();
            }

            // Frames read after recovery and the queued event both see this mode.
            if (status == GVFG_OK)
                refresh_video_mode();

            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                if (status != GVFG_OK)
                {
                    cached_mode_ = {};
                    video_info_valid_ = false;
                    audio_info_valid_ = false;
                    video_info_status_ = status;
                    audio_info_status_ = status;
                }
                else if (audioStatus != GVFG_OK)
                {
                    audio_info_valid_ = false;
                    audio_info_status_ = audioStatus;
                }
                recovery_status_ = status;
                recovery_pending_ = false;
                ResetEvent(recovery_event_);
            }
            recovery_cv_.notify_all();
        }
        if (running_)
            emit_event(event);
    }

    gvfg_status_t GigabyteCaptureSession::restart_stream_after_signal_change()
    {
        {
            std::unique_lock<std::mutex> stateLock(state_mutex_);
            recovery_cv_.wait(stateLock, [this]()
                              { return !frame_held_ || !running_; });
        }

        std::lock_guard<std::mutex> captureLock(capture_mutex_);
        if (!running_)
            return GVFG_ESTATE;
        if (driver_stream_running_)
        {
            const gvfg_status_t stopStatus =
                from_vendor(GvfgStopCapture(context_, channel_), "GvfgStopCapture");
            if (stopStatus != GVFG_OK)
                return stopStatus;
            driver_stream_running_ = false;
        }
        const gvfg_status_t resetStatus = reset_frame_events();
        if (resetStatus != GVFG_OK)
            return resetStatus;
        const gvfg_status_t status =
            from_vendor(GvfgStartCapture(context_, channel_), "GvfgStartCapture");
        driver_stream_running_ = status == GVFG_OK;
        return status;
    }

    gvfg_status_t GigabyteCaptureSession::wait_for_recovery(uint32_t timeoutMs)
    {
        std::unique_lock<std::mutex> lock(state_mutex_);
        const auto complete = [this]()
        { return !recovery_pending_ || !running_; };
        if (timeoutMs == UINT32_MAX)
            recovery_cv_.wait(lock, complete);
        else if (!recovery_cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), complete))
            return GVFG_ETIMEOUT;
        if (!running_)
            return GVFG_ESTATE;
        const gvfg_status_t status = recovery_status_.load();
        return status == GVFG_OK ? GVFG_ETIMEOUT : status;
    }

    gvfg_status_t GigabyteCaptureSession::reject(gvfg_status_t status, const char *message) const
    {
        error_state_.set(message ? message : "Capture backend operation rejected");
        return status;
    }

    void GigabyteCaptureSession::record_get_frame_timing(double elapsedUs)
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        ++get_frame_timing_samples_;
        get_frame_timing_total_us_ += elapsedUs;
        get_frame_timing_window_max_us_ = (std::max)(get_frame_timing_window_max_us_, elapsedUs);
        get_frame_timing_lifetime_max_us_ = (std::max)(get_frame_timing_lifetime_max_us_, elapsedUs);
        if (++get_frame_timing_window_samples_ == 300)
        {
            get_frame_timing_last_max300_us_ = get_frame_timing_window_max_us_;
            get_frame_timing_window_samples_ = 0;
            get_frame_timing_window_max_us_ = 0.0;
        }
    }
}
