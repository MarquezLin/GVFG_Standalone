#pragma once

/*
 * Customer-facing GVFG capture API.
 *
 * Include only this header in customer applications. Driver/backend headers
 * are implementation details behind gvfg.dll.
 *
 * IMPORTANT (since 4.0): every structure passed to the SDK must have its first
 * field, struct_size, set to sizeof(that structure) before the call.
 * Zero-initializing alone (`gvfg_frame_t frame = {0};`) leaves struct_size at
 * 0, and the call fails with GVFG_EINVAL. See "Versioned structures" below.
 *
 * Minimal capture flow (check every return value):
 *
 *   // 1. Confirm the header and gvfg.dll belong to the same major version.
 *   if (GVFG_API_VERSION_GET_MAJOR(gvfg_get_api_version()) != GVFG_API_VERSION_MAJOR)
 *       return;
 *
 *   // 2. Enumerate devices. Set struct_size in EVERY entry, not only [0].
 *   gvfg_device_info_t devices[GVFG_MAX_DEVICES] = {0};
 *   for (int i = 0; i < GVFG_MAX_DEVICES; ++i)
 *       devices[i].struct_size = sizeof(gvfg_device_info_t);
 *   const int count = gvfg_enumerate_devices(devices, GVFG_MAX_DEVICES);
 *   if (count <= 0)
 *       return; // 0: no device. GVFG_EINVAL: struct_size was not set.
 *
 *   // 3. Create a session and open device 0, channel 0.
 *   gvfg_handle h = NULL;
 *   if (gvfg_create(&h) != GVFG_OK)
 *       return;
 *   gvfg_status_t st = gvfg_open_channel(h, 0, GVFG_CHANNEL_0);
 *
 *   // 4. Optional settings go after open and before start, for example:
 *   //    gvfg_set_channel_audio_enabled(h, GVFG_CHANNEL_0, 1);
 *   //    gvfg_set_channel_video_format(h, GVFG_CHANNEL_0, GVFG_PIXFMT_YUY2);
 *
 *   // 5. Start capture.
 *   if (st == GVFG_OK)
 *       st = gvfg_start_channel(h, GVFG_CHANNEL_0);
 *   if (st != GVFG_OK) {
 *       char detail[512] = {0};
 *       gvfg_get_channel_last_sdk_error_detail(h, GVFG_CHANNEL_0, detail, sizeof(detail));
 *       printf("GVFG failed: %s | %s\n", gvfg_strerror(st), detail);
 *       gvfg_destroy(h);
 *       return;
 *   }
 *
 *   // 6. Read frames. Set struct_size again for every new frame variable.
 *   while (running) {
 *       gvfg_frame_t frame = { sizeof(gvfg_frame_t) };
 *       st = gvfg_read_channel_frame(h, GVFG_CHANNEL_0, &frame, 1000);
 *       if (st == GVFG_ETIMEOUT)
 *           continue;           // No frame yet; nothing to release.
 *       if (st != GVFG_OK)
 *           break;              // frame.data is NULL here; do not use it.
 *       // Use frame.data (frame.width x frame.height, frame.row_stride_bytes)
 *       // here, then release the frame exactly once.
 *       gvfg_release_channel_frame(h, GVFG_CHANNEL_0, &frame);
 *   }
 *
 *   // 7. Stop and destroy.
 *   gvfg_stop_channel(h, GVFG_CHANNEL_0);
 *   gvfg_destroy(h);
 *
 * Versioned structures (since 4.0):
 * - Every public structure starts with uint32_t struct_size. Set it to
 *   sizeof(type) before passing the structure to any GVFG API, for input and
 *   output alike: `gvfg_frame_t frame = { sizeof(gvfg_frame_t) };`.
 * - A struct_size smaller than the 4.0 size of that type returns GVFG_EINVAL.
 *   gvfg_get_channel_last_sdk_error_detail() then names the parameter and the
 *   struct_size it received, e.g. "out_frame->struct_size is 0".
 * - Upgrading from 3.x: search your code for every gvfg_*_t variable and
 *   initialize it as `T value = { sizeof(T) };`. A zero-initialized
 *   `T value = {0};` still compiles, so the compiler will not point these out.
 * - Output: the SDK writes at most the size it knows and sets struct_size to
 *   the number of bytes it wrote. A newer application running on an older
 *   DLL can compare struct_size with offsetof() to see which fields are valid.
 *   Bytes beyond the returned struct_size are left unchanged.
 * - New fields are only ever appended, so future minor versions keep the
 *   layout of every existing field.
 *
 * Threading notes:
 * - The frame API is pull-based: applications call gvfg_read_channel_frame() from
 *   the thread they choose.
 * - The frame data pointer remains valid until gvfg_release_channel_frame() is called.
 *   Copy the data if it must outlive that call.
 * - At most one frame may be held by each channel at a time.
 * - Audio uses the same read/release ownership model. Applications should use
 *   a separate worker thread when reading video and audio concurrently.
 */

#ifdef _WIN32
#ifdef GVFG_BUILD
#define GVFG_API __declspec(dllexport)
#else
#define GVFG_API __declspec(dllimport)
#endif
#else
#define GVFG_API
#endif

#ifndef GVFG_PARAM_IN
#define GVFG_PARAM_IN
#endif
#ifndef GVFG_PARAM_OUT
#define GVFG_PARAM_OUT
#endif
#ifndef GVFG_PARAM_INOUT
#define GVFG_PARAM_INOUT
#endif

#include <stdint.h>

/* Consistent timeout value for an indefinite wait. A timeout of 0 never waits. */
#define GVFG_TIMEOUT_INFINITE UINT32_MAX

/*
 * API version of this header. Compare the major version with
 * gvfg_get_api_version() at startup: a different major version means the
 * header, import library and DLL do not belong together.
 */
#define GVFG_API_VERSION_MAJOR 4
#define GVFG_API_VERSION_MINOR 1
#define GVFG_API_VERSION_PATCH 0
#define GVFG_MAKE_API_VERSION(major, minor, patch) \
    ((((uint32_t)(major)) << 22) | (((uint32_t)(minor)) << 12) | ((uint32_t)(patch)))
#define GVFG_API_VERSION_GET_MAJOR(version) (((uint32_t)(version)) >> 22)
#define GVFG_API_VERSION_GET_MINOR(version) ((((uint32_t)(version)) >> 12) & 0x3FFu)
#define GVFG_API_VERSION_GET_PATCH(version) (((uint32_t)(version)) & 0xFFFu)
#define GVFG_API_VERSION \
    GVFG_MAKE_API_VERSION(GVFG_API_VERSION_MAJOR, GVFG_API_VERSION_MINOR, GVFG_API_VERSION_PATCH)

#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        GVFG_MAX_DEVICES = 16, /* Maximum entries accepted by gvfg_enumerate_devices(). */
    };

    typedef int32_t gvfg_status_t;

    enum
    {
        GVFG_OK = 0,
        GVFG_EINVAL = -1,  /* Invalid argument, such as NULL handle/output pointer or struct_size. */
        GVFG_ENODEV = -2,  /* No GVFG capture device, or the device cannot be opened. */
        GVFG_ESTATE = -3,  /* API was called in the wrong state. */
        GVFG_EIO = -4,     /* SDK-owned I/O, GPU, or internal extension failure. */
        GVFG_ENOTSUP = -5, /* Requested feature or format is not supported. */
        GVFG_ETIMEOUT = -6, /* Timed out waiting for driver/backend work. */
        GVFG_EBUSY = -7    /* Device or capture resource is currently busy. */
    };

    /*
     * GVFG_PIXFMT_YUY2 and GVFG_PIXFMT_Y210 have the same values as
     * GVFG_PREVIEW_PIXFMT_YUY2 and GVFG_PREVIEW_PIXFMT_Y210 in gvfg_playback.h.
     * This is guaranteed, so a captured frame's pixel_format can be passed to
     * the playback API unchanged.
     */
    typedef enum
    {
        GVFG_PIXFMT_UNKNOWN = 0, /* Unknown format or no valid video signal. */
        GVFG_PIXFMT_YUY2 = 1,   /* Packed 8-bit YUV 4:2:2: Y0, U0, Y1, V0. */
        GVFG_PIXFMT_Y210 = 2    /* Packed 10-bit YUV 4:2:2 in 16-bit containers. */
    } gvfg_pixel_format_t;

    typedef enum
    {
        GVFG_CHANNEL_0 = 0, /* First video capture channel. */
        GVFG_CHANNEL_1 = 1  /* Second video capture channel, when available. */
    } gvfg_channel_t;

    typedef enum
    {
        GVFG_INPUT_INTERFACE_SDI = 0, /* Serial Digital Interface input. */
        GVFG_INPUT_INTERFACE_HDMI = 1 /* HDMI input. */
    } gvfg_video_interface_t;

    typedef enum
    {
        GVFG_SDI_INPUT_MODE_HD = 0, /* HD-SDI input. */
        GVFG_SDI_INPUT_MODE_SD = 1, /* SD-SDI input. */
        GVFG_SDI_INPUT_MODE_3G = 2  /* 3G-SDI input. */
    } gvfg_sdi_mode_t;

    typedef enum
    {
        GVFG_SDI_INPUT_RESOLUTION_SMPTE_ST_274_1920X1080 = 0x0, /* SMPTE ST 274, 1920 x 1080. */
        GVFG_SDI_INPUT_RESOLUTION_SMPTE_ST_296_1280X720 = 0x1,  /* SMPTE ST 296, 1280 x 720. */
        GVFG_SDI_INPUT_RESOLUTION_SMPTE_2048_2048X1080 = 0x2,   /* SMPTE 2048, 2048 x 1080. */
        GVFG_SDI_INPUT_RESOLUTION_SMPTE_295_1920X1080 = 0x3,    /* SMPTE 295, 1920 x 1080. */
        GVFG_SDI_INPUT_RESOLUTION_NTSC_720X486 = 0x8,            /* NTSC, 720 x 486. */
        GVFG_SDI_INPUT_RESOLUTION_PAL_720X576 = 0x9,             /* PAL, 720 x 576. */
        GVFG_SDI_INPUT_RESOLUTION_UNKNOWN = 0xF                  /* Unknown or unsupported resolution code. */
    } gvfg_sdi_resolution_t;

    typedef enum
    {
        GVFG_SDI_INPUT_FPS_NONE = 0x0,  /* Frame rate is unavailable. */
        GVFG_SDI_INPUT_FPS_23_98 = 0x2, /* 23.98 frames per second. */
        GVFG_SDI_INPUT_FPS_24 = 0x3,    /* 24 frames per second. */
        GVFG_SDI_INPUT_FPS_47_95 = 0x4, /* 47.95 frames per second. */
        GVFG_SDI_INPUT_FPS_25 = 0x5,    /* 25 frames per second. */
        GVFG_SDI_INPUT_FPS_29_97 = 0x6, /* 29.97 frames per second. */
        GVFG_SDI_INPUT_FPS_30 = 0x7,    /* 30 frames per second. */
        GVFG_SDI_INPUT_FPS_48 = 0x8,    /* 48 frames per second. */
        GVFG_SDI_INPUT_FPS_50 = 0x9,    /* 50 frames per second. */
        GVFG_SDI_INPUT_FPS_59_94 = 0xA, /* 59.94 frames per second. */
        GVFG_SDI_INPUT_FPS_60 = 0xB     /* 60 frames per second. */
    } gvfg_sdi_fps_t;

    /* Scan type of the input signal. */
    typedef enum
    {
        GVFG_SCAN_UNKNOWN = 0,     /* The input does not report its scan type. */
        GVFG_SCAN_PROGRESSIVE = 1, /* Progressive scan. */
        GVFG_SCAN_INTERLACED = 2   /* Interlaced scan; field order is not reported. */
    } gvfg_scan_t;

    /* Chroma layout of the input signal, before SDK delivery. */
    typedef enum
    {
        GVFG_INPUT_CHROMA_UNKNOWN = 0,
        GVFG_INPUT_CHROMA_RGB = 1,
        GVFG_INPUT_CHROMA_YUV_422 = 2,
        GVFG_INPUT_CHROMA_YUV_444 = 3,
        GVFG_INPUT_CHROMA_YUV_420 = 4
    } gvfg_input_chroma_t;

    /* YCbCr colorimetry of the input signal. */
    typedef enum
    {
        GVFG_COLORIMETRY_UNKNOWN = 0, /* Not reported, or an RGB/Adobe colorimetry. */
        GVFG_COLORIMETRY_BT601 = 1,
        GVFG_COLORIMETRY_BT709 = 2,
        GVFG_COLORIMETRY_BT2020 = 3
    } gvfg_colorimetry_t;

    /* Quantization range of the input signal. */
    typedef enum
    {
        GVFG_COLOR_RANGE_UNKNOWN = 0, /* Not reported, or the source default. */
        GVFG_COLOR_RANGE_LIMITED = 1, /* Limited (narrow/video) range. */
        GVFG_COLOR_RANGE_FULL = 2     /* Full (PC) range. */
    } gvfg_color_range_t;

    typedef struct
    {
        uint32_t struct_size;     /* Set to sizeof(gvfg_audio_format_t). */
        uint32_t sample_rate;     /* PCM samples per second; currently 48000. */
        uint32_t channels;        /* Interleaved PCM channel count; currently 2. */
        uint32_t bits_per_sample; /* Bits per signed PCM sample; currently 16. */
    } gvfg_audio_format_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_device_info_t) in every entry. */
        char name[128];       /* Display name for UI/logging. UTF-8, null-terminated. */
    } gvfg_device_info_t;

    typedef struct
    {
        uint32_t struct_size;                 /* Set to sizeof(gvfg_sdi_info_t). */
        int connected;                        /* Non-zero when the SDI input signal is locked. */
        gvfg_sdi_mode_t mode;                 /* Detected SDI link mode. */
        gvfg_sdi_resolution_t resolution;     /* Detected SDI resolution code. */
        gvfg_sdi_fps_t fps;                   /* Detected SDI frame-rate code. */
        int progressive;                      /* Non-zero for progressive scan; zero for interlaced. */
        int level_b;                          /* Non-zero for 3G-SDI Level B. */
        uint32_t st352_payload;               /* Raw SMPTE ST 352 payload identifier. */
        uint32_t error_count;                 /* Signal error count reported by the capture device. */
        char signal_lock_name[32];            /* Null-terminated signal-lock description. */
        char mode_name[16];                   /* Null-terminated SDI mode description. */
        char resolution_name[64];             /* Null-terminated resolution description. */
        char fps_name[24];                    /* Null-terminated frame-rate description. */
        char scan_name[16];                   /* Null-terminated scan-mode description. */
        char st352_format_name[64];           /* Null-terminated ST 352 format description. */
        char st352_fps_name[24];              /* Null-terminated ST 352 frame-rate description. */
        char st352_chroma_name[36];           /* Null-terminated ST 352 chroma description. */
        char st352_bit_depth_name[24];        /* Null-terminated ST 352 bit-depth description. */
    } gvfg_sdi_info_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_hdmi_info_t). */
        int connected;
        uint32_t width;
        uint32_t height;
        uint32_t fps; /* Integer HDMI frames per second reported by GigabyteLib. */
        uint32_t color_format; /* HDMI color format code. */
        uint32_t color_space; /* HDMI color space and range code. */
        uint32_t bit_depth; /* HDMI input bit depth. */
        char fps_name[24]; /* Decimal text for fps, without a unit suffix. */
        char color_format_name[24];
        char color_space_name[32];
    } gvfg_hdmi_info_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_hdmi_audio_info_t). */
        int connected; /* HDMI audio signal lock. */
        uint32_t sample_frequency; /* HDMI audio sample-frequency code. */
        uint32_t bits_per_sample;
        uint32_t channels;
        uint32_t format; /* HDMI audio format code. */
        char sample_frequency_name[24];
        char format_name[24];
    } gvfg_hdmi_audio_info_t;

    typedef struct
    {
        uint32_t struct_size;  /* Set to sizeof(gvfg_chip_info_t). */
        uint32_t version_date; /* Chip version date, interpreted in hexadecimal. */
        uint32_t version_time; /* Chip version time, interpreted in hexadecimal. */
        /* Added in 4.1. version_date and version_time decoded as
         * "YYYY-MM-DD HH:MM:SS"; empty when either is not a valid date or time.
         * Filled only when struct_size covers it. */
        char version_name[24];
    } gvfg_chip_info_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_signal_status_t). */
        int connected;    /* Non-zero while this channel has a valid input signal. */
        int channel;      /* gvfg_channel_t selected when the device was opened. */
        int width;        /* Signal width in pixels when connected. */
        int height;       /* Signal height in pixels when connected. */
        int pixel_format; /* gvfg_pixel_format_t value for the actual DMA payload. */
        int bit_depth;    /* Delivered bit depth derived from the payload format. */
        int video_interface; /* gvfg_video_interface_t reported by the capture backend. */
    } gvfg_signal_status_t;

    /*
     * Interface-independent description of the input video mode.
     *
     * The values describe the input signal as the capture backend reports it.
     * They do not describe how the board converts an RGB or 4:4:4 input into
     * the delivered YUY2/Y210 payload; the delivered format is pixel_format in
     * gvfg_signal_status_t and gvfg_frame_t.
     *
     * Field sources:
     * - SDI: frame rate and scan come from the SDI rate code and progressive
     *   flag. Colorimetry is the SMPTE default for the raster (BT.709 at
     *   720 lines and above, BT.601 below) and range is limited; ST 352
     *   colorimetry bits are not decoded. Input bit depth is 10.
     * - HDMI: the backend reports an integer frame rate, so 59.94 Hz cannot be
     *   told apart from 60 Hz and frame_rate_den is 1. Scan is not reported.
     *   Chroma, colorimetry, range and bit depth come from the HDMI color
     *   format and color space codes.
     */
    typedef struct
    {
        uint32_t struct_size;    /* Set to sizeof(gvfg_video_mode_t). */
        int32_t connected;       /* Non-zero while the input signal is locked. */
        int32_t video_interface; /* gvfg_video_interface_t. */
        uint32_t width;          /* Active width in pixels; 0 when unknown. */
        uint32_t height;         /* Active height in pixels; 0 when unknown. */
        uint32_t frame_rate_num; /* Frame rate numerator, e.g. 60000; 0 when unknown. */
        uint32_t frame_rate_den; /* Frame rate denominator, e.g. 1001; 0 when unknown. */
        int32_t scan;            /* gvfg_scan_t. */
        int32_t chroma;          /* gvfg_input_chroma_t. */
        int32_t colorimetry;     /* gvfg_colorimetry_t. */
        int32_t range;           /* gvfg_color_range_t. */
        uint32_t bit_depth;      /* Input bits per component; 0 when unknown. */
    } gvfg_video_mode_t;

    typedef struct
    {
        uint32_t struct_size;      /* Set to sizeof(gvfg_runtime_info_t). */
        /* Frames per second returned by gvfg_read_channel_frame(), timed on the steady
         * clock when each read returns. A window starts at a returned frame and closes at
         * the first frame at least 1 s later; the value is updated when a window closes,
         * so it is 0 until the first window closes. When no frame has been returned for
         * more than 1 s, it is 0, and the first frame after that starts a new window, so
         * it stays 0 until that window closes. Reset when
         * gvfg_start_channel() starts a stopped channel. */
        double capture_fps;
        uint64_t delivered_frames; /* Number of frames returned by gvfg_read_channel_frame(). */
        /* Added in 4.1; filled only when struct_size covers them. Both are reset
         * when gvfg_start_channel() starts a stopped channel and stay 0 while
         * audio is disabled. */
        uint64_t delivered_audio_frames;  /* Buffers returned by gvfg_read_channel_audio_frame(). */
        uint64_t delivered_audio_samples; /* PCM sample frames (one sample per channel) in those
                                           * buffers. Divide by sample_rate for the duration. */
    } gvfg_runtime_info_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_frame_t) before reading. */
        const void *data;     /* Native frame buffer. Valid until gvfg_release_channel_frame() is called. */
        uint64_t data_size;   /* Total bytes available from data. */
        int width;            /* Frame width in pixels. */
        int height;           /* Frame height in pixels. */
        int row_stride_bytes; /* Byte distance between the starts of adjacent rows. */
        int pixel_format;     /* gvfg_pixel_format_t value. */
        int bit_depth;        /* Bits per color channel of the native frame. */
        uint64_t frame_id;    /* SDK delivery sequence; starts at 1 for each channel start. */
        uint64_t timestamp_ns; /* SDK delivery time on the gvfg_get_clock_ns() clock. */
        uint32_t frame_rate_num; /* Input frame rate when this frame was captured; see gvfg_video_mode_t. */
        uint32_t frame_rate_den; /* 0 when the rate is unknown. */
        int32_t scan;            /* gvfg_scan_t of the input when this frame was captured. */
    } gvfg_frame_t;

    typedef struct
    {
        uint32_t struct_size;      /* Set to sizeof(gvfg_audio_frame_t) before reading. */
        const void *data;          /* PCM data. Valid until gvfg_release_channel_audio_frame(). */
        uint64_t data_size;        /* Valid PCM bytes available from data. */
        uint32_t sample_rate;      /* Samples per second. */
        uint32_t channels;         /* Interleaved PCM channel count. */
        uint32_t bits_per_sample;  /* Bits in each native PCM sample. */
        uint64_t frame_id;         /* SDK delivery sequence; starts at 1 for each channel start. */
        uint64_t timestamp_ns;     /* SDK delivery time on the gvfg_get_clock_ns() clock. */
    } gvfg_audio_frame_t;

    /* Formats produced by gvfg_gpu_convert_to_buffer(). */
    typedef enum
    {
        /* DXGI-compatible B8G8R8A8_UNORM byte layout, alpha is 255. */
        GVFG_GPU_OUTPUT_BGRA8 = 1,
        /* DXGI-compatible R10G10B10A2_UNORM packed uint32 layout, alpha is 3. */
        GVFG_GPU_OUTPUT_RGB10A2 = 2,
        /* 8-bit BT.709 limited-range 4:2:0: Y plane followed by interleaved UV. */
        GVFG_GPU_OUTPUT_NV12 = 3
    } gvfg_gpu_output_format_t;

    typedef struct
    {
        uint32_t struct_size; /* Set to sizeof(gvfg_gpu_output_buffer_t). */
        void *data;         /* Caller-owned destination memory. */
        uint64_t data_size; /* Bytes available from data. */
        int row_bytes;      /* Destination stride. For NV12, shared by Y and UV planes. */
        int pixel_format;   /* gvfg_gpu_output_format_t. */
    } gvfg_gpu_output_buffer_t;

    typedef enum
    {
        GVFG_EVENT_UNKNOWN = 0,              /* Unknown or unspecified event. */
        GVFG_EVENT_VIDEO_FORMAT_CHANGED = 1, /* Input video format changed. */
        GVFG_EVENT_VIDEO_INPUT_PLUGIN = 2,   /* Video input cable or signal was connected. */
        GVFG_EVENT_VIDEO_INPUT_UNPLUG = 3    /* Video input cable or signal was disconnected. */
    } gvfg_event_type_t;

    /*
     * One capture event. The mode is a snapshot taken after the SDK finished
     * handling the event, so it matches the frames delivered after
     * last_frame_id until the next event. For GVFG_EVENT_VIDEO_INPUT_UNPLUG
     * mode.connected is 0.
     */
    typedef struct
    {
        uint32_t struct_size;   /* Set to sizeof(gvfg_event_t) before polling. */
        int32_t type;           /* gvfg_event_type_t. */
        uint64_t timestamp_ns;  /* Time the event was queued, on the gvfg_get_clock_ns() clock. */
        uint64_t last_frame_id; /* Last video frame_id delivered before the event; 0 if none. */
        gvfg_video_mode_t mode; /* Input video mode after the event. Always the last member. */
    } gvfg_event_t;

    /* Opaque session handle created by gvfg_create() and released by gvfg_destroy(). */
    typedef struct gvfg_handle_t *gvfg_handle;

    /*
     * Return the API version of the loaded gvfg.dll, encoded with
     * GVFG_MAKE_API_VERSION(). Compare its major part with
     * GVFG_API_VERSION_MAJOR before calling any other function.
     */
    GVFG_API uint32_t gvfg_get_api_version(void);

    /*
     * Return the current time of the clock used by every timestamp_ns field.
     *
     * The clock is QueryPerformanceCounter() converted to nanoseconds:
     *   ns = (qpc / qpf) * 1000000000 + (qpc % qpf) * 1000000000 / qpf
     * where qpf is QueryPerformanceFrequency(). It is the same value as
     * std::chrono::steady_clock in MSVC builds, so applications can convert
     * their own QPC readings to compare against capture timestamps.
     */
    GVFG_API uint64_t gvfg_get_clock_ns(void);

    /*
     * Enumerate GVFG capture devices.
     *
     * Parameters:
     * - out_devices: Output array that receives device entries. Pass NULL to query
     *   the device count only. Set struct_size in every entry; the SDK steps
     *   through the array using out_devices[0].struct_size.
     * - max_devices: Number of entries available in out_devices. Values larger
     *   than GVFG_MAX_DEVICES are clamped. Pass 0 when out_devices is NULL.
     *
     * Returns:
     * - When out_devices is non-NULL, returns the number of entries written.
     * - When out_devices is NULL or max_devices is 0, returns the number of
     *   available devices.
     * - GVFG_EINVAL when out_devices[0].struct_size is invalid.
     * - Returns <= 0 when no device is available.
     */
    GVFG_API int gvfg_enumerate_devices(
        GVFG_PARAM_INOUT gvfg_device_info_t *out_devices,
        GVFG_PARAM_IN int max_devices);

    /*
     * Create a GVFG capture session.
     *
     * Parameters:
     * - out_handle: Receives the new session handle. Must not be NULL.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if out_handle is NULL.
     *
     * The returned handle starts in the closed state. Release it with
     * gvfg_destroy().
     */
    GVFG_API gvfg_status_t gvfg_create(
        GVFG_PARAM_OUT gvfg_handle *out_handle);

    /*
     * Destroy a GVFG capture session.
     *
     * Parameters:
     * - handle: Session handle returned by gvfg_create().
     *
     * Returns:
     * - GVFG_OK.
     *
     * If capture is still running, it is stopped first. After this call, the handle
     * must not be used again, and event wait handles from
     * gvfg_get_channel_event_wait_handle() are closed.
     */
    GVFG_API gvfg_status_t gvfg_destroy(
        GVFG_PARAM_IN gvfg_handle handle);

    /*
     * Open a device and select its capture channel.
     *
     * Parameters:
     * - handle: Session handle returned by gvfg_create().
     * - device_index: Zero-based position returned by gvfg_enumerate_devices().
     * - channel_index: GVFG_CHANNEL_0 or GVFG_CHANNEL_1.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle is NULL or channel_index is invalid.
     * - GVFG_ENODEV if the device cannot be opened.
     * - GVFG_EBUSY if the device or capture resource is already in use.
     * - GVFG_EIO for other capture backend failures.
     */
    GVFG_API gvfg_status_t gvfg_open_channel(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int device_index,
        GVFG_PARAM_IN int channel_index);

    /* A handle may open both channels of the same device. */

    /*
     * Select zero-copy frame acquisition.
     *
     * Call after gvfg_create() and before opening the selected channel. The
     * default is disabled independently for each channel. Once that channel is
     * open its mode cannot be changed. This setting controls how the SDK
     * acquires native frames from the capture backend. SDK processing such as
     * OSD may return an SDK-owned output buffer even when acquisition uses
     * zero-copy. Every successful read must still be paired with
     * gvfg_release_channel_frame().
     */
    GVFG_API gvfg_status_t gvfg_set_channel_zero_copy_enabled(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_IN int enabled);

    GVFG_API gvfg_status_t gvfg_get_channel_zero_copy_enabled(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_OUT int *out_enabled);

    /*
     * Select the capture output format before capture starts. Only one channel
     * on a handle may select Y210 at a time; a conflicting request returns
     * GVFG_EBUSY. Applications may request either channel first.
     * With a locked input, success means the hardware reports the selected
     * format. Without a locked input, success means the request was accepted
     * and its format will be verified when capture starts.
     */
    GVFG_API gvfg_status_t gvfg_set_channel_video_format(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_IN gvfg_pixel_format_t format);

    /*
     * Enable or disable audio for the next channel start. Video remains
     * enabled; applications do not need to construct stream flag masks.
     */
    GVFG_API gvfg_status_t gvfg_set_channel_audio_enabled(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_IN int enabled);

    GVFG_API gvfg_status_t gvfg_get_channel_audio_format(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_audio_format_t *out_format);

    /*
     * Configure and start capture on an opened device.
     *
     * Parameters:
     * - handle: Running session handle.
     *
     * Returns:
     * - GVFG_OK on success, including when capture is already running.
     * - GVFG_EINVAL if handle is NULL.
     * - GVFG_ESTATE if no device is open.
     * - GVFG_ETIMEOUT if a fresh signal query reports no connected input or
     *   the hardware output format differs from the explicitly selected format.
     * - GVFG_EIO or another status code if stream configuration/start fails.
     *
     * After success, call gvfg_read_channel_frame() to receive frames and
     * gvfg_poll_channel_event()
     * to receive capture events. Each explicit start performs one fresh signal
     * query; a no-signal result does not leave the channel running.
     */
    GVFG_API gvfg_status_t gvfg_start_channel(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index);

    /*
     * Read one captured frame.
     *
     * Parameters:
     * - handle: Running capture session.
     * - out_frame: Receives a frame descriptor. Must not be NULL, and its
     *   struct_size must be set.
     * - timeout_ms: Maximum time to wait. Use 0 for a non-blocking read or
     *   GVFG_TIMEOUT_INFINITE to wait indefinitely.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or out_frame is NULL, or struct_size is invalid.
     * - GVFG_ESTATE if capture is not running or a previous frame has not been
     *   released.
     * - GVFG_ETIMEOUT if no frame is ready before timeout_ms expires.
     * - GVFG_EBUSY if the device or capture resource is busy.
     * - GVFG_EIO for other capture backend failures.
     *
     * The returned data pointer is read-only and may refer to native capture
     * memory or an SDK-processed buffer. Applications must not free or modify
     * it. It remains valid until gvfg_release_channel_frame() is called, and
     * each channel may hold only one frame.
     */
    GVFG_API gvfg_status_t gvfg_read_channel_frame(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_frame_t *out_frame,
        GVFG_PARAM_IN uint32_t timeout_ms);

    /*
     * Release a frame returned by gvfg_read_channel_frame().
     *
     * Parameters:
     * - handle: Running capture session.
     * - frame: Frame previously returned by gvfg_read_channel_frame(). The SDK currently
     *   uses this as a lifetime token; pass the same descriptor back.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or frame is NULL, or struct_size is invalid.
     * - GVFG_ESTATE if no frame is currently held.
     */
    GVFG_API gvfg_status_t gvfg_release_channel_frame(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_IN const gvfg_frame_t *frame);

    /*
     * Acquire one PCM frame. The channel must have audio enabled before start.
     * The returned SDK-owned data remains valid until the matching release.
     * Each channel may hold only one audio frame at a time.
     */
    GVFG_API gvfg_status_t gvfg_read_channel_audio_frame(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_audio_frame_t *out_frame,
        GVFG_PARAM_IN uint32_t timeout_ms);

    /* Release the unchanged token returned by gvfg_read_channel_audio_frame(). */
    GVFG_API gvfg_status_t gvfg_release_channel_audio_frame(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_IN const gvfg_audio_frame_t *frame);

    /*
     * Convert a captured YUY2 or Y210 frame with the GPU and copy the result
     * into caller-owned memory.
     *
     * This call is synchronous. The source frame and destination buffer must
     * remain valid until it returns; the SDK retains neither pointer. A frame
     * returned by gvfg_read_channel_frame() must therefore be converted before
     * gvfg_release_channel_frame().
     *
     * Both source->struct_size and output->struct_size must be set.
     * BGRA8 and RGB10A2 require at least width * 4 bytes per row and
     * output->data_size >= output->row_bytes * height.
     * NV12 requires even width and height, row_bytes >= width, and
     * output->data_size >= output->row_bytes * (height + height / 2). Its
     * layout is height rows of Y followed by height / 2 rows of interleaved UV.
     */
    GVFG_API gvfg_status_t gvfg_gpu_convert_to_buffer(
        GVFG_PARAM_IN const gvfg_frame_t *source,
        GVFG_PARAM_IN const gvfg_gpu_output_buffer_t *output);

    /*
     * Convenience wrappers for the corresponding gvfg_gpu_output_format_t.
     * These calls have the same synchronous lifetime rules as
     * gvfg_gpu_convert_to_buffer().
     *
     * BGRA8 and RGB10A2 require row_bytes >= source->width * 4 and
     * destination_size >= row_bytes * source->height.
     */
    GVFG_API gvfg_status_t gvfg_gpu_convert_to_bgra8(
        GVFG_PARAM_IN const gvfg_frame_t *source,
        GVFG_PARAM_OUT void *destination,
        GVFG_PARAM_IN uint64_t destination_size,
        GVFG_PARAM_IN int row_bytes);

    GVFG_API gvfg_status_t gvfg_gpu_convert_to_rgb10a2(
        GVFG_PARAM_IN const gvfg_frame_t *source,
        GVFG_PARAM_OUT void *destination,
        GVFG_PARAM_IN uint64_t destination_size,
        GVFG_PARAM_IN int row_bytes);

    /*
     * Convert to BT.709 limited-range NV12. Width and height must be even.
     * row_bytes must be at least source->width and is shared by both planes.
     * destination_size must be at least row_bytes * (height + height / 2).
     */
    GVFG_API gvfg_status_t gvfg_gpu_convert_to_nv12(
        GVFG_PARAM_IN const gvfg_frame_t *source,
        GVFG_PARAM_OUT void *destination,
        GVFG_PARAM_IN uint64_t destination_size,
        GVFG_PARAM_IN int row_bytes);

    /*
     * Poll one capture event.
     *
     * Parameters:
     * - handle: Opened session handle.
     * - out_event: Receives the event. Must not be NULL, and its struct_size
     *   must be set.
     * - timeout_ms: Maximum time to wait. Use 0 to return immediately or
     *   GVFG_TIMEOUT_INFINITE to wait indefinitely.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or out_event is NULL, or struct_size is invalid.
     * - GVFG_ESTATE if no capture device is open or capture has been stopped.
     * - GVFG_ETIMEOUT if no event is available before timeout_ms expires.
     *
     * The queue keeps the newest 64 events per channel; older events are
     * discarded when it is full. Starting or stopping the channel clears it.
     */
    GVFG_API gvfg_status_t gvfg_poll_channel_event(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_event_t *out_event,
        GVFG_PARAM_IN uint32_t timeout_ms);

    /*
     * Get a Win32 event HANDLE that is signaled while the channel's event
     * queue holds at least one event.
     *
     * Use it with WaitForMultipleObjects() to wait on several channels or on
     * application events at once, then drain the queue with
     * gvfg_poll_channel_event(handle, channel, &event, 0) until it returns
     * GVFG_ETIMEOUT or GVFG_ESTATE. The handle is a manual-reset event owned
     * by the SDK: wait on it only. Do not close, set or reset it. It stays
     * valid until gvfg_destroy(), and it is not signaled while the queue is
     * empty, including after a stop.
     *
     * Parameters:
     * - out_wait_handle: Receives the HANDLE, typed as void *.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or out_wait_handle is NULL.
     * - GVFG_ESTATE if the channel is not open.
     */
    GVFG_API gvfg_status_t gvfg_get_channel_event_wait_handle(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_OUT void **out_wait_handle);

    /*
     * Stop capture.
     *
     * Parameters:
     * - handle: Session handle returned by gvfg_create().
     *
     * Returns:
     * - GVFG_OK on success, including when capture is already stopped.
     * - GVFG_EINVAL if handle is NULL.
     *
     * This stops DMA capture and signal/format event monitoring, invalidates
     * any unreleased frames, and wakes blocking gvfg_poll_channel_event() calls.
     */
    GVFG_API gvfg_status_t gvfg_stop(
        GVFG_PARAM_IN gvfg_handle handle);

    /* gvfg_stop() stops every opened channel; this function stops only one. */
    GVFG_API gvfg_status_t gvfg_stop_channel(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index);

    /*
     * Query current signal information and delivered buffer format.
     *
     * Parameters:
     * - handle: Opened session handle.
     * - out_status: Receives signal status. Must not be NULL, and its
     *   struct_size must be set.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or out_status is NULL, or struct_size is invalid.
     * - GVFG_ESTATE if no capture device is open.
     *
     * No input signal is a normal state: the function returns GVFG_OK with
     * out_status->connected set to 0. Before capture starts, this function
     * refreshes the status from the capture backend. While capture is running, it returns
     * the SDK cache; format-change, input-plug and input-unplug processing updates
     * that cache before the corresponding public event is queued. If the
     * current state cannot be confirmed after a change, returns an error
     * until the cache is valid again.
     */
    GVFG_API gvfg_status_t gvfg_get_channel_signal_status(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_signal_status_t *out_status);

    /*
     * Query the input video mode (frame rate, scan, chroma, colorimetry,
     * range and input bit depth). See gvfg_video_mode_t for where each field
     * comes from.
     *
     * Before capture starts, this function queries the capture backend.
     * While capture is running, it returns the SDK cache, which is refreshed
     * at start and while handling each format-change, plug-in or unplug event
     * before the event is queued. Returns GVFG_ETIMEOUT while the cache is
     * being refreshed after a change.
     */
    GVFG_API gvfg_status_t gvfg_get_channel_video_mode(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_video_mode_t *out_mode);

    GVFG_API gvfg_status_t gvfg_get_channel_sdi_info(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_sdi_info_t *out_info);

    GVFG_API gvfg_status_t gvfg_get_channel_hdmi_info(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_hdmi_info_t *out_info);

    GVFG_API gvfg_status_t gvfg_get_channel_hdmi_audio_info(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_hdmi_audio_info_t *out_info);

    GVFG_API gvfg_status_t gvfg_get_chip_info(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_INOUT gvfg_chip_info_t *out_info);

    /*
     * Query runtime frame-delivery diagnostics.
     *
     * Parameters:
     * - handle: Opened or running session handle.
     * - out_info: Receives runtime information. Must not be NULL, and its
     *   struct_size must be set.
     *
     * Returns:
     * - GVFG_OK on success.
     * - GVFG_EINVAL if handle or out_info is NULL, or struct_size is invalid.
     *
     * The result includes SDK-measured capture FPS and the number of frames
     * delivered by the SDK. Query current input signal metadata separately with
     * gvfg_get_channel_signal_status().
     */
    GVFG_API gvfg_status_t gvfg_get_channel_runtime_info(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_INOUT gvfg_runtime_info_t *out_info);

    /* Return the loaded GVFG runtime DLL version, for example "4.1.0". */
    GVFG_API const char *gvfg_get_version(void);

    /* Return the GigabyteLib version compiled into the loaded GVFG runtime DLL. */
    GVFG_API const char *gvfg_get_gigabyte_lib_version(void);

    /* Convert a gvfg_pixel_format_t value to a static English format name. */
    GVFG_API const char *gvfg_pixel_format_name(
        GVFG_PARAM_IN int pixel_format);

    /*
     * Added in 4.1. Convert an enum value to a static English display name for
     * UI and logging. The caller must not free the string. A value outside the
     * enum returns "Unknown". On a DLL that may be older, check
     * gvfg_get_api_version() for 4.1 or later before calling these.
     */
    GVFG_API const char *gvfg_event_type_name(
        GVFG_PARAM_IN int event_type); /* gvfg_event_type_t */
    GVFG_API const char *gvfg_video_interface_name(
        GVFG_PARAM_IN int video_interface); /* gvfg_video_interface_t: "SDI" or "HDMI" */
    GVFG_API const char *gvfg_scan_name(
        GVFG_PARAM_IN int scan); /* gvfg_scan_t */
    GVFG_API const char *gvfg_input_chroma_name(
        GVFG_PARAM_IN int chroma); /* gvfg_input_chroma_t */
    GVFG_API const char *gvfg_colorimetry_name(
        GVFG_PARAM_IN int colorimetry); /* gvfg_colorimetry_t */
    GVFG_API const char *gvfg_color_range_name(
        GVFG_PARAM_IN int range); /* gvfg_color_range_t */

    /*
     * Convert a GVFG status code to a static English error string.
     *
     * Parameters:
     * - status: Status code returned by a GVFG API.
     *
     * Returns:
     * - Static null-terminated English string. The caller must not free it.
     */
    GVFG_API const char *gvfg_strerror(
        GVFG_PARAM_IN gvfg_status_t status);

    /*
     * Copy the most recent SDK-owned detailed fault or rejected API call for
     * one channel. Backend implementation details and normal timeouts are not stored.
     * A successful gvfg_start_channel() begins a new diagnostic lifetime.
     */
    GVFG_API gvfg_status_t gvfg_get_channel_last_sdk_error_detail(
        GVFG_PARAM_IN gvfg_handle handle,
        GVFG_PARAM_IN int channel_index,
        GVFG_PARAM_OUT char *out_message,
        GVFG_PARAM_IN uint32_t out_message_size);

#ifdef __cplusplus
}
#endif
